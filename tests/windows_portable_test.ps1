# SPDX-License-Identifier: MIT
# Extract candidate ZIP, validate payload, start actual EXE directly without Qt kit.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Package,
    [Parameter(Mandatory=$true)][string]$Scratch
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
. (Join-Path $repo 'scripts/windows-portable-common.ps1')
if (![Environment]::Is64BitProcess -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64' -or
    [Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
    throw 'Portable runtime test requires native Windows x64.'
}
$Package = (Resolve-Path -LiteralPath $Package).Path.TrimEnd('\','/')
Assert-PortableContents $Package
if (Test-Path -LiteralPath $Scratch) { throw 'Runtime test scratch directory already exists.' }
$null = New-Item -Path $Scratch -ItemType Directory
$Scratch = (Resolve-Path -LiteralPath $Scratch).Path
$archive = Join-Path $Scratch 'portable-test.zip'
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($Package, $archive, [IO.Compression.CompressionLevel]::Fastest, $false)
$extracted = Join-Path $Scratch 'fresh extracted package'
[IO.Compression.ZipFile]::ExtractToDirectory($archive, $extracted)
Assert-PortableContents $extracted
if ((Get-PortableHash (Join-Path $Package 'SHA256SUMS.txt')) -cne
    (Get-PortableHash (Join-Path $extracted 'SHA256SUMS.txt'))) { throw 'ZIP round-trip manifest changed.' }
$exe = Join-Path $extracted 'RadarDesk.exe'
if ((Get-PortableHash $exe) -cne (Get-PortableHash (Join-Path $repo 'build-msvc/bin/Release/RadarDesk.exe'))) {
    throw 'Extracted EXE is not the tested build.'
}
Write-Host 'PASS: complete portable ZIP round trip and exact tested executable'

function New-PortableProbe([string]$Arguments, [string]$Profile) {
    # Empty temporary profile and unrelated cwd. This is environment isolation,
    # not a sandbox of HKCU. Smoke test mode avoids saved app preferences.
    $null = New-Item -Path $Profile -ItemType Directory
    foreach ($part in @('AppData/Roaming','AppData/Local','Temp','cwd')) {
        $null = New-Item -Path (Join-Path $Profile $part) -ItemType Directory -Force
    }
    $info = [Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $exe
    $info.Arguments = $Arguments
    $info.WorkingDirectory = Join-Path $Profile 'cwd'
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    foreach ($key in @($info.EnvironmentVariables.Keys)) {
        if ($key -match '^(QT|QML|RADARDESK_)') { $info.EnvironmentVariables.Remove($key) }
    }
    $info.EnvironmentVariables['PATH'] = @([Environment]::SystemDirectory,
        [Environment]::GetFolderPath([Environment+SpecialFolder]::Windows)) -join ';'
    $info.EnvironmentVariables['USERPROFILE'] = $Profile
    $info.EnvironmentVariables['APPDATA'] = Join-Path $Profile 'AppData/Roaming'
    $info.EnvironmentVariables['LOCALAPPDATA'] = Join-Path $Profile 'AppData/Local'
    $info.EnvironmentVariables['TEMP'] = Join-Path $Profile 'Temp'
    $info.EnvironmentVariables['TMP'] = Join-Path $Profile 'Temp'
    $info.EnvironmentVariables['QT_QPA_PLATFORM'] = 'windows'
    $info.EnvironmentVariables['QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES'] = '1'
    $info.EnvironmentVariables['QT_FORCE_STDERR_LOGGING'] = '1'
    if ($info.EnvironmentVariables.ContainsKey('QT_PLUGIN_PATH') -or
        $info.EnvironmentVariables.ContainsKey('QT_QPA_PLATFORM_PLUGIN_PATH')) { throw 'Inherited Qt plugin paths were not cleared.' }
    return $info
}
function Invoke-PortableProbe([Diagnostics.ProcessStartInfo]$Info, [int]$Timeout) {
    $process = [Diagnostics.Process]::Start($Info)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (!$process.WaitForExit($Timeout)) { throw "Direct portable process timed out: $($Info.Arguments)" }
        $out = $stdout.GetAwaiter().GetResult().Trim()
        $err = $stderr.GetAwaiter().GetResult().Trim()
        if ($process.ExitCode -ne 0) { throw "Portable process exited $($process.ExitCode): $out `n$err" }
        return @{ Out=$out; Err=$err }
    } finally {
        if (!$process.HasExited) { $process.Kill(); $null = $process.WaitForExit(5000) }
        $process.Dispose()
    }
}
$cmake = Get-Content -LiteralPath (Join-Path $repo 'CMakeLists.txt') -Raw
$versionMatch = [regex]::Match($cmake, '(?m)^project\(RadarDesk VERSION (\d+\.\d+\.\d+) LANGUAGES CXX\)')
$productMatch = [regex]::Match($cmake, '(?m)^set\(RADARDESK_PRODUCT_VERSION "([^"]+)"\)')
if (!$versionMatch.Success -or !$productMatch.Success) { throw 'Cannot determine expected product version.' }
$expectedVersion = 'RadarDesk ' + $productMatch.Groups[1].Value.Replace('${PROJECT_VERSION}', $versionMatch.Groups[1].Value)
$versionResult = Invoke-PortableProbe (New-PortableProbe '--version' (Join-Path $Scratch 'version-profile')) 30000
if ($versionResult.Out -cne $expectedVersion) { throw "Unexpected portable version: $($versionResult.Out); $($versionResult.Err)" }
Write-Host "PASS: direct portable version via native qwindows: $($versionResult.Out)"
$zlg = Invoke-PortableProbe (New-PortableProbe '--zlg-package-check' (Join-Path $Scratch 'zlg-profile')) 30000
if (($zlg.Out + ' ' + $zlg.Err) -notmatch 'RADARDESK ZLG PACKAGE PASS') { throw 'App-local 200U probe failed.' }
Write-Host ('PASS: exact 200U files from the extracted portable package, no hardware; ' + $zlg.Err)
$tlsInfo = New-PortableProbe '--update-tls-check' (Join-Path $Scratch 'tls-profile')
$tlsInfo.EnvironmentVariables['QT_DEBUG_PLUGINS'] = '1'
$tls = Invoke-PortableProbe $tlsInfo 30000
Assert-PortableTlsEvidence ($tls.Out + "`n" + $tls.Err) $extracted

# Genuine ordinary GUI startup. Verify actual loaded module filenames while
# the window is alive, not just disk layout.
$ordinary = New-PortableProbe '--theme light' (Join-Path $Scratch 'gui-profile')
$process = [Diagnostics.Process]::Start($ordinary)
try {
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $deadline = [DateTime]::UtcNow.AddSeconds(30)
    $verified = $false
    $lastMissing = @()
    while ([DateTime]::UtcNow -lt $deadline -and !$process.HasExited) {
        Start-Sleep -Milliseconds 150
        $process.Refresh()
        if ($process.MainWindowHandle -eq [IntPtr]::Zero) { continue }
        # Transient module-enumeration startup races may retry, not pass.
        try { $modules = @($process.Modules) } catch { continue }
        $loaded = @{}
        foreach ($module in $modules) {
            if ($module.ModuleName -in @('zlgcan.dll','USBCANFD.dll')) { throw "Startup must not load vendor driver: $($module.ModuleName)" }
            if ($module.ModuleName -match '^(Qt6.*\.dll|qwindows\.dll|qschannelbackend\.dll|msvcp140.*\.dll|vcruntime140.*\.dll|concrt140\.dll)$') {
                $name = $module.ModuleName
                $relative = if ($name -ieq 'qwindows.dll') { 'platforms/qwindows.dll' } elseif ($name -ieq 'qschannelbackend.dll') { 'tls/qschannelbackend.dll' } else { $name }
                $path = [IO.Path]::GetFullPath((Join-Path $extracted $relative))
                if ($module.FileName -ine $path -or !(Test-Path -LiteralPath $path -PathType Leaf)) {
                    throw "Runtime dependency escaped portable folder: $name -> $($module.FileName)"
                }
                $loaded[$name] = $true
            }
        }
        $expectedModules = @('Qt6Core.dll','Qt6Gui.dll','Qt6Widgets.dll','Qt6SerialPort.dll','Qt6Network.dll',
            'qwindows.dll','msvcp140.dll','vcruntime140.dll')
        $lastMissing = @($expectedModules | Where-Object { !$loaded.ContainsKey($_) })
        if (!$lastMissing.Count) {
            Write-Host "PASS: actual default GUI window and app-local modules: $(($loaded.Keys | Sort-Object) -join ', ')"
            $verified = $true
            break
        }
    }
    if (!$verified -or $process.HasExited) {
        throw "Ordinary portable GUI failed to remain open with all expected local modules; missing: $($lastMissing -join ', ')"
    }
    Start-Sleep -Milliseconds 1000
    if ($process.HasExited) { throw 'Portable GUI unexpectedly exited after startup.' }
} finally {
    if (!$process.HasExited) { $process.Kill(); $null = $process.WaitForExit(5000) }
    if ($process.HasExited) {
        $errorText = $stderr.GetAwaiter().GetResult().Trim()
        if ($errorText) { Write-Host "Ordinary portable GUI diagnostics: $errorText" }
    }
    $process.Dispose()
}
# Existing software-only regression with the actual native platform.
$smoke = Invoke-PortableProbe (New-PortableProbe '--workspace-smoke --window-size 1366x768 --theme light' (Join-Path $Scratch 'smoke-profile')) 120000
$smokeText = $smoke.Out + "`n" + $smoke.Err
Write-Host $smokeText
if ($smokeText -notmatch 'DEVICE WORKSPACE checks 63 ALL PASS' -or
    $smokeText -notmatch 'apply safe UART draft offline' -or
    $smokeText -notmatch 'clean normal workspace, zero configured devices and widgets') {
    throw 'Missing complete native offline workbench/SerialPort result.'
}
Assert-PortableContents $Package
Write-Host 'PASS: portable native qwindows offline workspace 63 checks, original distribution unchanged.'
