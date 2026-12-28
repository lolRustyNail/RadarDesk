# SPDX-License-Identifier: MIT
# Portable CI stage. Only the audited 200U subset, allowlisted Qt/CRT files,
# corresponding Qt sources, and original notices; never a system driver or VC120 CRT.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Output,
    [Parameter(Mandatory=$true)][string]$QtPrefix
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
. (Join-Path $repo 'Run-RadarDesk.ps1') -QtPrefix $QtPrefix
. (Join-Path $repo 'scripts/windows-portable-common.ps1')
if (![Environment]::Is64BitProcess -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64' -or
    [Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
    throw 'Portable staging requires native x64 Windows.'
}
$prefix = Resolve-LocalPath $QtPrefix $true
Assert-MatchingKit $prefix $true $false
$destination = Resolve-DeployTarget $Output $repo $prefix
$buildDir = Join-Path $repo 'build-msvc'
$cache = Get-Content -LiteralPath (Join-Path $buildDir 'CMakeCache.txt') -Raw
if ($cache -notmatch '(?m)^CMAKE_GENERATOR:INTERNAL=Visual Studio 17 2022\r?$' -or
    $cache -notmatch '(?m)^CMAKE_GENERATOR_PLATFORM:INTERNAL=x64\r?$' -or
    $cache -notmatch '(?m)^RADARDESK_ENABLE_ZLG_RX:BOOL=ON\r?$' -or
    $cache -notmatch '(?m)^RADARDESK_ENABLE_SERIALPORT:BOOL=ON\r?$') {
    throw 'Portable stage requires the tested x64 VS 2022 build, SerialPort ON and ZLG ON.'
}
$instanceMatch = [regex]::Match($cache, '(?m)^CMAKE_GENERATOR_INSTANCE:INTERNAL=([^\r\n,]+)(?:,[^\r\n]*)?\r?$')
if (!$instanceMatch.Success) { throw 'No Visual Studio build instance in CMake cache.' }
$vsInstance = Resolve-LocalPath $instanceMatch.Groups[1].Value $true
$redistRoot = Resolve-LocalPath (Join-Path $vsInstance 'VC/Redist/MSVC') $true
$redistVersions = @(Get-ChildItem -LiteralPath $redistRoot -Directory | Where-Object {
    $_.Name -match '^14\.\d+\.\d+(\.\d+)?$'
} | Sort-Object { [version]$_.Name } -Descending)
$crtDir = $null
foreach ($versionDir in $redistVersions) {
    $candidate = Join-Path $versionDir.FullName 'x64/Microsoft.VC143.CRT'
    if (Test-Path -LiteralPath $candidate -PathType Container) {
        $crtDir = Resolve-LocalPath $candidate $true
        $crtVersion = $versionDir.Name
        break
    }
}
if (!$crtDir) { throw 'No release x64 Microsoft.VC143.CRT licensed redist directory in the build instance.' }
# Required runtime and signed release files, selected only from the actual
# Visual Studio build instance's officially redistributable directory.
$crtFiles = @($PortableCrtAllowed | Where-Object { Test-Path -LiteralPath (Join-Path $crtDir $_) -PathType Leaf })
$crtErrors = @()
foreach ($name in $PortableCrtRequired) {
    if ($name -notin $crtFiles) { $crtErrors += "Missing CRT release redistributable $name" }
}
foreach ($name in $crtFiles) {
    try {
        $file = Resolve-LocalPath (Join-Path $crtDir $name) $false
        $signature = Get-AuthenticodeSignature -LiteralPath $file
        $subject = if ($signature.SignerCertificate) { $signature.SignerCertificate.Subject } else { '<none>' }
        $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($file)
        $digest = Get-PortableHash $file
        # The hosted runner actually reported Valid, exact Microsoft Windows
        # Software Compatibility Publisher for msvcp140.dll. Accept only these
        # precise Microsoft publisher names and organization, never a prefix,
        # unsigned file or uncertain trust status.
        Write-Host "CRT candidate: $name redist=$crtVersion version=$($info.FileVersion) SHA256=$digest type=$($signature.SignatureType) status=$($signature.Status) signer=$subject"
        Assert-X64Pe $file
        if ($signature.Status -ne [System.Management.Automation.SignatureStatus]::Valid -or
            !$signature.SignerCertificate -or
            $subject -notmatch '(?i)(^|,\s*)CN=(Microsoft Corporation|Microsoft Windows|Microsoft Windows Software Compatibility Publisher)(,|$)' -or
            $subject -notmatch '(?i)(^|,\s*)O=Microsoft Corporation(,|$)') {
            $crtErrors += "CRT redistributable must have a valid Microsoft signature: $name (status=$($signature.Status), type=$($signature.SignatureType), signer=$subject)"
        }
    } catch {
        $crtErrors += "CRT candidate $name failed validation: $($_.Exception.Message)"
    }
}
# Collect all public candidate diagnostics before failing. No deployment or
# output folder is created unless every required/selected runtime passed.
if ($crtErrors.Count) { throw ("CRT validation failed:`n" + ($crtErrors -join "`n")) }
$exe = Resolve-LocalPath (Join-Path $buildDir 'bin/Release/RadarDesk.exe') $false
Assert-X64Pe $exe
$null = New-Item -Path $destination -ItemType Directory
$stagedExe = Join-Path $destination 'RadarDesk.exe'
[IO.File]::Copy($exe, $stagedExe, $false)
# RadarDesk uses Qt Widgets/Fusion and the Qt Base built-in image support.
# Limit plugin types to native Windows platform and Schannel TLS (Qt Base).
# Exclude alternate TLS implementations and platform plugins. Unexpected
# binary modules are a hard failure for review; no OpenSSL redistribution.
$plugins = Resolve-LocalPath (Join-Path $prefix 'plugins') $true
$skipTypes = @(Get-ChildItem -LiteralPath $plugins -Directory | Where-Object { $_.Name -notin @('platforms','tls') } | Select-Object -ExpandProperty Name)
$excludePlugins = @(Get-ChildItem -LiteralPath (Join-Path $plugins 'platforms') -File -Filter '*.dll' |
    Where-Object Name -ne 'qwindows.dll' | Select-Object -ExpandProperty BaseName)
$excludePlugins += @(Get-ChildItem -LiteralPath (Join-Path $plugins 'tls') -File -Filter '*.dll' |
    Where-Object Name -ne 'qschannelbackend.dll' | Select-Object -ExpandProperty BaseName)
$argsDeploy = @('--release','--no-patchqt','--no-compiler-runtime','--no-translations',
    '--no-opengl-sw','--no-system-d3d-compiler','--no-system-dxc-compiler','--no-quick-import',
    '--include-plugins','qwindows,qschannelbackend')
if ($skipTypes.Count) { $argsDeploy += @('--skip-plugin-types', ($skipTypes -join ',')) }
if ($excludePlugins.Count) { $argsDeploy += @('--exclude-plugins', ($excludePlugins -join ',')) }
$oldPath = $env:PATH
try {
    $env:Path = (Join-Path $prefix 'bin') + ';' + [Environment]::SystemDirectory + ';' +
        [Environment]::GetFolderPath([Environment+SpecialFolder]::Windows)
    & (Join-Path $prefix 'bin/windeployqt.exe') @argsDeploy $stagedExe
    if ($LASTEXITCODE -ne 0) { throw 'windeployqt failed; package must not be published.' }
} finally { $env:PATH = $oldPath }
Assert-PortableFileSet $destination (@('RadarDesk.exe') + @($PortableQtOriginals.Keys))
if ((Get-PortableHash $stagedExe) -cne (Get-PortableHash $exe)) { throw 'Tested EXE was changed.' }
foreach ($name in $PortableQtOriginals.Keys) {
    $file = Join-Path $destination $name
    $original = Resolve-LocalPath (Join-Path $prefix $PortableQtOriginals[$name]) $false
    Assert-X64Pe $file
    if ((Get-PortableHash $file) -cne (Get-PortableHash $original)) { throw "Modified Qt binary: $name" }
}
# Keep the original Qt binary bytes (no binary path patch); the application
# finds the adjacent plugins from any working directory via qt.conf.
[IO.File]::WriteAllText((Join-Path $destination 'qt.conf'), "[Paths]`nPrefix=.`nPlugins=.`n", [Text.UTF8Encoding]::new($false))
foreach ($name in $crtFiles) {
    $source = Join-Path $crtDir $name
    $file = Join-Path $destination $name
    [IO.File]::Copy($source, $file, $false)
    if ((Get-PortableHash $file) -cne (Get-PortableHash $source)) { throw "Modified CRT redistributable: $name" }
}
foreach ($name in @('LICENSE','README.md','README_zh.md','THIRD_PARTY_NOTICES.md','WINDOWS-PORTABLE.md','PORTABLE-THIRD-PARTY-NOTICES.md')) {
    [IO.File]::Copy((Join-Path $repo $name), (Join-Path $destination $name), $false)
}
# Supply exact corresponding source with the binary, not just a URL.
# Python is a trusted hosted build tool, never shipped in the archive.
& python (Join-Path $repo 'scripts/prepare-qt-portable-source.py') (Join-Path $destination 'licenses')
if ($LASTEXITCODE -ne 0) { throw 'Qt corresponding source/notice preparation failed.' }
# The Qt helper owns the fresh licenses tree; append reviewed vendor files only after it succeeds.
$vendor = Join-Path $repo 'third_party/zlg/200u-x64'
foreach ($name in $PortableZlgHashes.Keys) {
    # A previous device session may have persisted channel values in the working XML.
    # Distribute only the original bytes, subject to the same pinned hashes below.
    $source = if ($name -ceq 'licenses/zlg/zlgcan License.txt') { Join-Path $vendor 'zlgcan License.txt' }
              elseif ($name -ceq 'kerneldlls/devices_property/usbcanfd-200u.xml') { Join-Path $vendor $name }
              else { Join-Path (Split-Path $exe -Parent) $name }
    $file = Join-Path $destination $name
    $null = New-Item -ItemType Directory -Force -Path (Split-Path $file -Parent)
    if ((Get-PortableHash $source) -cne $PortableZlgHashes[$name]) { throw "Incorrect tested 200U component: $name" }
    [IO.File]::Copy($source, $file, $false)
    if ($name.EndsWith('.dll',[StringComparison]::OrdinalIgnoreCase)) { Assert-X64Pe $file }
}
[IO.File]::Copy((Join-Path $vendor 'README.md'), (Join-Path $destination 'licenses/zlg/README.md'), $false)
$commit = & git -C $repo rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $commit -notmatch '^[0-9a-f]{40}$') { throw 'Cannot identify source commit.' }
$details = @(
    'RadarDesk Windows x64 - portable CI artifact',
    "Source commit: $commit",
    "Source: https://github.com/lolRustyNail/RadarDesk/tree/$commit",
    "Build run: $env:GITHUB_RUN_ID / attempt $env:GITHUB_RUN_ATTEMPT",
    "Qt kit: $PortableQtVersion MSVC 2022 x64 with Qt Serial Port, Qt Network and Schannel; no Qt binary patching.",
    "Microsoft VS 2022 x64 Microsoft.VC143.CRT release redistribution, version directory: $crtVersion",
    'ZLG 200U Win64: pinned runtime + original license. Hardware not certified; USB driver and Microsoft VC++ 2013 x64 are external prerequisites.',
    'SHA256SUMS.txt identifies every payload file, not a publisher signature.',
    'Read PORTABLE-THIRD-PARTY-NOTICES.md for component licenses and corresponding source.'
)
foreach ($name in $crtFiles) {
    $info = [Diagnostics.FileVersionInfo]::GetVersionInfo((Join-Path $destination $name))
    $details += "$name version: $($info.FileVersion); $($info.LegalCopyright)"
}
[IO.File]::WriteAllLines((Join-Path $destination 'BUILD-INFO.txt'), [string[]]$details, [Text.UTF8Encoding]::new($false))
Write-PortableManifest $destination
Assert-PortableContents $destination
Write-Host "Staged verified portable artifact: $destination"
