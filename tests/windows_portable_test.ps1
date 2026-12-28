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
function Invoke-PortableProbe([Diagnostics.ProcessStartInfo]$Info, [int]$Timeout, [int]$ExpectedExit = 0) {
    $process = [Diagnostics.Process]::Start($Info)
    try {
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (!$process.WaitForExit($Timeout)) { throw "Direct portable process timed out: $($Info.Arguments)" }
        $out = $stdout.GetAwaiter().GetResult().Trim()
        $err = $stderr.GetAwaiter().GetResult().Trim()
        if ($process.ExitCode -ne $ExpectedExit) { throw "Portable process exited $($process.ExitCode) (expected $ExpectedExit): $out `n$err" }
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
# Regression through the actual extracted, native executable. Every invocation
# is a separate process from an unrelated cwd. Only the disposable extraction
# is changed; no vendor library or physical device is opened.
$runtimeIni = Join-Path $extracted 'kerneldlls/devices_property/candtu.ini'
if (Test-Path -LiteralPath $runtimeIni) { throw 'Runtime state must not ship in the portable artifact.' }
$iniBytes = [Text.Encoding]::ASCII.GetBytes("[CAN0]`r`nFltCNT=0`r`n[CAN1]`r`nFltCNT=0`r`n")
function Test-PortableZlgRuntime([string]$Label, [string]$ExpectedError = '') {
    $expected = if ($ExpectedError) { 1 } else { 0 }
    $result = Invoke-PortableProbe (New-PortableProbe '--zlg-package-check' (Join-Path $Scratch ($Label + '-profile'))) 30000 $expected
    $combined = $result.Out + "`n" + $result.Err
    if ($ExpectedError) {
        if ($combined -notmatch 'RADARDESK ZLG PACKAGE FAIL' -or !$combined.Contains($ExpectedError)) {
            throw "Expected runtime rejection at $Label ($ExpectedError): $combined"
        }
    } elseif ($combined -notmatch 'RADARDESK ZLG PACKAGE PASS') {
        throw "Expected runtime preflight success at $Label : $combined"
    }
    Write-Host "PASS: actual portable file-only runtime fixture $Label (exit $expected)"
}
[IO.File]::WriteAllBytes($runtimeIni,[byte[]]@())
Test-PortableZlgRuntime 'candtu-empty'
[IO.File]::WriteAllBytes($runtimeIni,$iniBytes)
$iniHash = Get-PortableHash $runtimeIni
Test-PortableZlgRuntime 'candtu-existing'
Test-PortableZlgRuntime 'candtu-existing-relaunch'
if ((Get-PortableHash $runtimeIni) -cne $iniHash) { throw 'Repeated portable probes changed the existing runtime INI.' }
$utf16 = [byte[]]([Text.Encoding]::Unicode.GetPreamble() + [Text.Encoding]::Unicode.GetBytes("[CAN0]`r`nFltCNT=0`r`n"))
[IO.File]::WriteAllBytes($runtimeIni,$utf16)
$unicodeHash = Get-PortableHash $runtimeIni
Test-PortableZlgRuntime 'candtu-utf16'
if ((Get-PortableHash $runtimeIni) -cne $unicodeHash) { throw 'UTF-16 runtime state modified during inspection.' }
[IO.File]::WriteAllBytes($runtimeIni,[byte[]]@(1,2,127))
Test-PortableZlgRuntime 'candtu-control-bytes' 'Invalid 200U runtime file: kerneldlls/devices_property/candtu.ini'
[IO.File]::WriteAllBytes($runtimeIni,[byte[]]@(77,90,65,66))
Test-PortableZlgRuntime 'candtu-mz' 'Invalid 200U runtime file: kerneldlls/devices_property/candtu.ini'
[IO.File]::WriteAllBytes($runtimeIni,[byte[]]::new(65537))
Test-PortableZlgRuntime 'candtu-oversize' 'Invalid 200U runtime file: kerneldlls/devices_property/candtu.ini'
[IO.File]::Delete($runtimeIni)
$null = New-Item -Path $runtimeIni -ItemType Directory
try {
    Test-PortableZlgRuntime 'candtu-directory' 'Invalid 200U runtime file: kerneldlls/devices_property/candtu.ini'
} finally { [IO.Directory]::Delete($runtimeIni,$false) }

# Exercise actual Windows file reparse-point rejection with a valid target.
$externalIni = Join-Path $Scratch 'outside-valid-candtu.ini'
[IO.File]::WriteAllBytes($externalIni,$iniBytes)
$externalHash = Get-PortableHash $externalIni
$null = New-Item -Path $runtimeIni -ItemType SymbolicLink -Target $externalIni
try {
    if (!((Get-Item -LiteralPath $runtimeIni -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Expected a real runtime-file reparse point, not an ordinary file.'
    }
    Test-PortableZlgRuntime 'candtu-reparse' 'Invalid 200U runtime file: kerneldlls/devices_property/candtu.ini'
    if ((Get-PortableHash $externalIni) -cne $externalHash) { throw 'Inspection modified the external link target.' }
} finally { [IO.File]::Delete($runtimeIni) }

[IO.File]::WriteAllBytes($runtimeIni,$iniBytes)
foreach ($relative in @('kerneldlls/candtu.ini','kerneldlls/devices_property/default/candtu.ini',
                         'kerneldlls/devices_property/candtu.ini.dll','kerneldlls/unreviewed.dll')) {
    $wrong = Join-Path $extracted $relative
    if (Test-Path -LiteralPath $wrong) { throw "Unexpected existing fixture $relative" }
    [IO.File]::WriteAllBytes($wrong,$iniBytes)
    try {
        Test-PortableZlgRuntime ('reject-' + $relative.Replace('/','-')) ("Unexpected file or directory in 200U deployment: " + $relative)
    } finally { [IO.File]::Delete($wrong) }
}
$selector = Join-Path $extracted 'kerneldlls/dll_cfg.ini'
$originalSelector = [IO.File]::ReadAllBytes($selector)
try {
    [IO.File]::WriteAllBytes($selector,$iniBytes)
    Test-PortableZlgRuntime 'reject-mutated-selector' 'SDK fingerprint mismatch: dll_cfg.ini'
} finally { [IO.File]::WriteAllBytes($selector,$originalSelector) }
Test-PortableZlgRuntime 'candtu-restored'
if ((Get-PortableHash $runtimeIni) -cne $iniHash) { throw 'Runtime INI changed during rejected attempts.' }
Write-Host 'PASS: actual Windows runtime state survives repeated process starts; unknown files, reparse points, binary/oversize and pinned selector mutation remain blocked.'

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
if ((Get-PortableHash $runtimeIni) -cne $iniHash) { throw 'Actual GUI startup or software smoke altered the existing runtime INI.' }
[IO.File]::Delete($runtimeIni) # remove only our disposable synthetic file
Assert-PortableContents $extracted
Assert-PortableContents $Package
Write-Host 'PASS: portable native qwindows offline workspace 63 checks, existing runtime state preserved, original distribution unchanged.'
