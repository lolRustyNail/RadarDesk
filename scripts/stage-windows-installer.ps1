# SPDX-License-Identifier: MIT
# Build a separately tested installer from the exact verified portable payload.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Package,
    [Parameter(Mandatory=$true)][string]$Output,
    [Parameter(Mandatory=$true)][string]$Scratch
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
. (Join-Path $repo 'scripts/windows-portable-common.ps1')
if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT -or ![Environment]::Is64BitProcess -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
    throw 'Installer staging requires Windows x64.'
}
$Package = (Resolve-Path -LiteralPath $Package).Path.TrimEnd('\','/')
Assert-PortableContents $Package
if (Test-Path -LiteralPath $Scratch) { throw 'Installer scratch already exists.' }
if (Test-Path -LiteralPath $Output) { throw 'Installer output already exists.' }
$null = New-Item -Path $Scratch -ItemType Directory
$null = New-Item -Path $Output -ItemType Directory
$Scratch = (Resolve-Path -LiteralPath $Scratch).Path
$Output = (Resolve-Path -LiteralPath $Output).Path
$cmake = Get-Content -LiteralPath (Join-Path $repo 'CMakeLists.txt') -Raw
$num = [regex]::Match($cmake, '(?m)^project\(RadarDesk VERSION (\d+\.\d+\.\d+) LANGUAGES CXX\)')
$product = [regex]::Match($cmake, '(?m)^set\(RADARDESK_PRODUCT_VERSION "([^"]+)"\)')
if (!$num.Success -or !$product.Success) { throw 'Cannot identify source version.' }
$numericVersion = $num.Groups[1].Value
$version = $product.Groups[1].Value.Replace('${PROJECT_VERSION}', $numericVersion)
if ($version -cnotmatch '^\d+\.\d+\.\d+-preview$') { throw "Unexpected installer product version: $version" }
# Use only the official runner's installed NSIS tool; no downloads, generic
# PATH executable search, extra plugins or use of a user-supplied compiler.
$compiler = Join-Path ${env:ProgramFiles(x86)} 'NSIS/makensis.exe'
if (!(Test-Path -LiteralPath $compiler -PathType Leaf)) { throw 'Official runner NSIS installation not found.' }
$toolVersion = (& $compiler /VERSION | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $toolVersion -notmatch '^v?3\.10(?:\b|$)') {
    throw "Expected audited NSIS 3.10, found $toolVersion"
}
# The official Windows NSIS installer includes its original COPYING file
# in its core files. Preserve the complete upstream notice byte-for-byte;
# /LICENSE output is not reliable when captured from the Windows wrapper.
$licensePath = Join-Path (Split-Path -Parent $compiler) 'COPYING'
if (!(Test-Path -LiteralPath $licensePath -PathType Leaf)) {
    throw "Official installed NSIS COPYING file missing: $licensePath"
}
$licenseFile = Get-Item -LiteralPath $licensePath
$license = Get-Content -LiteralPath $licensePath -Raw
if (($licenseFile.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0 -or
    $licenseFile.Length -lt 4000 -or $licenseFile.Length -gt 100000 -or
    $license -notmatch '(?i)zlib/libpng' -or $license -notmatch '(?i)bzip2' -or
    $license -notmatch '(?i)Common Public License' -or $license -notmatch '(?i)Version 1\.0') {
    throw 'Official installed NSIS COPYING file failed complete license-notice validation.'
}
$nsisLicense = Join-Path $Scratch 'NSIS-LICENSE.txt'
[IO.File]::Copy($licensePath, $nsisLicense, $false)
if ((Get-PortableHash $licensePath) -cne (Get-PortableHash $nsisLicense)) {
    throw 'NSIS license copy does not match installed notice.'
}
# Generate exact owned paths from the validated portable folder. No recursive
# delete/wildcard install, no path from records/config/hardware. Quote literal
# NSIS paths (Windows quote/control characters were rejected in staging).
function Escape-NsisLiteral([string]$Text) {
    if ($Text -match '["\r\n]') { throw 'Unsafe installer path.' }
    return $Text.Replace('$','$$')
}
$files = @(Get-PortableTreeFiles $Package | Sort-Object)
$owned = @($files) + @('NSIS-LICENSE.txt')
$installLines = [Collections.Generic.List[string]]::new()
$removeLines = [Collections.Generic.List[string]]::new()
$checkLines = [Collections.Generic.List[string]]::new()
$dirs = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$bytes = [long]0
foreach ($relative in $owned) {
    $source = if ($relative -eq 'NSIS-LICENSE.txt') { $nsisLicense } else { Join-Path $Package $relative }
    $bytes += (Get-Item -LiteralPath $source).Length
    $parent = [IO.Path]::GetDirectoryName($relative.Replace('/','\'))
    $destination = '$INSTDIR'
    if ($parent) { $destination += '\' + (Escape-NsisLiteral $parent) }
    $filePath = '$INSTDIR\' + (Escape-NsisLiteral $relative.Replace('/','\'))
    $installLines.Add('  Push "' + $destination + '"')
    $installLines.Add('  Call CheckOrdinaryParent')
    $installLines.Add('  ClearErrors')
    $installLines.Add('  SetOutPath "' + $destination + '"')
    $installLines.Add('  IfErrors payload_failed')
    $installLines.Add('  IfFileExists "' + $filePath + '" payload_failed')
    $installLines.Add('  File "' + (Escape-NsisLiteral $source) + '"')
    $installLines.Add('  IfErrors payload_failed')
    $removeLines.Add('  ClearErrors')
    $removeLines.Add('  Delete "' + $filePath + '"')
    $removeLines.Add('  IfErrors uninstall_failed')
    while ($parent) {
        $null = $dirs.Add($parent)
        $parent = [IO.Path]::GetDirectoryName($parent)
    }
}
foreach ($dir in @($dirs | Sort-Object { $_.Length } -Descending)) {
    $path = '$INSTDIR\' + (Escape-NsisLiteral $dir)
    $removeLines.Add('  RMDir "' + $path + '"')
}
foreach ($dir in @($dirs | Sort-Object { $_.Length })) {
    $checkLines.Add('  Push "$INSTDIR\' + (Escape-NsisLiteral $dir) + '"')
    $checkLines.Add('  Call un.CheckOrdinaryParent')
}
$utf8 = [Text.UTF8Encoding]::new($true)
$installInclude = Join-Path $Scratch 'install-files.nsh'
$removeInclude = Join-Path $Scratch 'uninstall-files.nsh'
$checkInclude = Join-Path $Scratch 'uninstall-check-paths.nsh'
[IO.File]::WriteAllLines($installInclude, $installLines, $utf8)
[IO.File]::WriteAllLines($removeInclude, $removeLines, $utf8)
[IO.File]::WriteAllLines($checkInclude, $checkLines, $utf8)
$asset = "RadarDesk-$version-windows-x64-setup.exe"
$setup = Join-Path $Output $asset
$manifestName = "RadarDesk-$version-windows-x64-update.json"
$estimated = [math]::Ceiling($bytes / 1024)
# Keep even the longest approved payload filename below legacy Win32 limits.
$longest = (($owned + @('installed.marker','Uninstall.exe')) | ForEach-Object { $_.Length } | Measure-Object -Maximum).Maximum
$maxBaseChars = 240 - ("\RadarDesk\$version\").Length - $longest
if ($maxBaseChars -lt 32) { throw 'Installer payload leaves insufficient space for a per-user base path.' }
& $compiler /V3 /WX /INPUTCHARSET UTF8 "/DMAX_BASE_CHARS=$maxBaseChars" "/DPRODUCT_VERSION=$version" "/DPRODUCT_VERSION_NUM=$numericVersion" "/DSETUP_FILE=$setup" "/DESTIMATED_KIB=$estimated" "/DINSTALL_INCLUDE=$installInclude" "/DUNINSTALL_INCLUDE=$removeInclude" "/DUNINSTALL_CHECK_INCLUDE=$checkInclude" "/DPORTABLE_NOTICE=$(Join-Path $Package 'PORTABLE-THIRD-PARTY-NOTICES.md')" (Join-Path $repo 'installer/RadarDesk.nsi')
if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $setup -PathType Leaf)) { throw 'NSIS compilation failed.' }
# Stable strict update schema shared with the application. It binds this
# exact setup filename, byte count, hash, platform, architecture and tag.
$data = [ordered]@{
    schema = 1
    productVersion = $version
    tag = "v$version"
    platform = 'windows'
    architecture = 'x64'
    asset = $asset
    size = (Get-Item -LiteralPath $setup).Length
    sha256 = Get-PortableHash $setup
}
[IO.File]::WriteAllText((Join-Path $Output $manifestName), (($data | ConvertTo-Json -Compress) + "`n"), [Text.UTF8Encoding]::new($false))
Assert-PortableFileSet $Output @($asset, $manifestName)
Assert-PortableContents $Package
Write-Host "Staged installer $asset (NSIS $toolVersion) and exact SHA-256 update manifest."
