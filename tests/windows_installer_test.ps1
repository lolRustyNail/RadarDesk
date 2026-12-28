# SPDX-License-Identifier: MIT
# Real installer/uninstaller regression on disposable hosted Windows only.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Package,
    [Parameter(Mandatory=$true)][string]$Installer,
    [Parameter(Mandatory=$true)][string]$Scratch
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
. (Join-Path $repo 'scripts/windows-portable-common.ps1')
if ($env:GITHUB_ACTIONS -ne 'true' -or [Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT -or ![Environment]::Is64BitProcess) {
    throw 'This installation regression is reserved for disposable hosted Windows CI.'
}
$Package = (Resolve-Path -LiteralPath $Package).Path.TrimEnd('\','/')
$Installer = (Resolve-Path -LiteralPath $Installer).Path.TrimEnd('\','/')
Assert-PortableContents $Package
$jsonNames = @(Get-ChildItem -LiteralPath $Installer -File -Filter '*-windows-x64-update.json')
if ($jsonNames.Count -ne 1) { throw 'Exactly one update manifest required.' }
$data = Get-Content -LiteralPath $jsonNames[0].FullName -Raw | ConvertFrom-Json
$expectedFields = @('architecture','asset','platform','productVersion','schema','sha256','size','tag')
if (@(Compare-Object ($data.PSObject.Properties.Name | Sort-Object) $expectedFields -CaseSensitive).Count -or
    $data.schema -ne 1 -or $data.productVersion -cnotmatch '^\d+\.\d+\.\d+-preview$' -or
    $data.tag -cne "v$($data.productVersion)" -or $data.platform -cne 'windows' -or $data.architecture -cne 'x64' -or
    $data.asset -cne "RadarDesk-$($data.productVersion)-windows-x64-setup.exe" -or
    $jsonNames[0].Name -cne "RadarDesk-$($data.productVersion)-windows-x64-update.json" -or
    $data.sha256 -cnotmatch '^[a-f0-9]{64}$') { throw 'Unexpected manifest schema, tag or asset.' }
$setup = Join-Path $Installer $data.asset
Assert-PortableFileSet $Installer @($data.asset, $jsonNames[0].Name)
if ((Get-Item -LiteralPath $setup).Length -ne $data.size -or (Get-PortableHash $setup) -cne $data.sha256) {
    throw 'Setup does not match its update manifest.'
}
$version = $data.productVersion
$base = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::LocalApplicationData)) 'Programs/RadarDesk'
$installed = Join-Path $base $version
$reg = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\RadarDesk-$version"
$shortcut = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::Programs)) "RadarDesk/RadarDesk $version.lnk"
if ((Test-Path -LiteralPath $installed) -or (Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $shortcut) -or
    (Test-Path -LiteralPath $Scratch)) { throw 'Installer test requires fresh version and probe paths.' }
$null = New-Item -Path $Scratch -ItemType Directory
$Scratch = (Resolve-Path -LiteralPath $Scratch).Path

function Start-Probe([string]$Exe,[string]$Arguments,[string]$Label,[bool]$Redirect) {
    $profile = Join-Path $Scratch $Label
    $null = New-Item -Path $profile -ItemType Directory
    foreach ($part in @('AppData/Roaming','AppData/Local','Temp','cwd')) {
        $null = New-Item -Path (Join-Path $profile $part) -ItemType Directory -Force
    }
    $info = [Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $Exe
    $info.Arguments = $Arguments
    $info.WorkingDirectory = Join-Path $profile 'cwd'
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $Redirect
    $info.RedirectStandardError = $Redirect
    foreach ($key in @($info.EnvironmentVariables.Keys)) {
        if ($key -match '^(QT|QML|RADARDESK_)') { $info.EnvironmentVariables.Remove($key) }
    }
    $info.EnvironmentVariables['PATH'] = @([Environment]::SystemDirectory,[Environment]::GetFolderPath([Environment+SpecialFolder]::Windows)) -join ';'
    # App probes can use a temporary profile. The installer itself deliberately
    # uses the real disposable runner's per-user Shell folders/registry.
    if ($Redirect) {
        $info.EnvironmentVariables['USERPROFILE'] = $profile
        $info.EnvironmentVariables['APPDATA'] = Join-Path $profile 'AppData/Roaming'
        $info.EnvironmentVariables['LOCALAPPDATA'] = Join-Path $profile 'AppData/Local'
        $info.EnvironmentVariables['TEMP'] = Join-Path $profile 'Temp'
        $info.EnvironmentVariables['TMP'] = Join-Path $profile 'Temp'
        $info.EnvironmentVariables['QT_QPA_PLATFORM'] = 'windows'
        $info.EnvironmentVariables['QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES'] = '1'
        $info.EnvironmentVariables['QT_FORCE_STDERR_LOGGING'] = '1'
        if ($Arguments -eq '--update-tls-check') { $info.EnvironmentVariables['QT_DEBUG_PLUGINS'] = '1' }
    }
    return [Diagnostics.Process]::Start($info)
}
function Run-Setup([string]$Exe,[string]$Label,[int]$ExpectedExit) {
    # Explicit silent switch ONLY for hosted automation; interactive default
    # installer continues to require the user to initiate installation.
    $proc = Start-Probe $Exe '/S' $Label $false
    try {
        if (!$proc.WaitForExit(120000)) { throw "Installer probe timed out: $Label" }
        if ($proc.ExitCode -ne $ExpectedExit) { throw "Installer probe $Label exit $($proc.ExitCode), expected $ExpectedExit" }
    } finally {
        if (!$proc.HasExited) { $proc.Kill(); $null = $proc.WaitForExit(5000) }
        $proc.Dispose()
    }
}
function Run-App([string]$Arguments,[string]$Label,[int]$Timeout) {
    # $Args is PowerShell's automatic unbound-argument array. A parameter with
    # that name can lose the intended CLI switch and leave the GUI running.
    # Keep the exact version/TLS/workspace checks; diagnose the real invocation.
    if ([string]::IsNullOrWhiteSpace($Arguments) -or !$Arguments.StartsWith('--')) {
        throw "Missing intended installed application probe arguments: $Label"
    }
    Write-Host "Starting installed EXE probe $Label with arguments: $Arguments"
    $proc = Start-Probe (Join-Path $installed 'RadarDesk.exe') $Arguments $Label $true
    try {
        $outTask=$proc.StandardOutput.ReadToEndAsync()
        $errTask=$proc.StandardError.ReadToEndAsync()
        if (!$proc.WaitForExit($Timeout)) {
            $proc.Refresh()
            Write-Host "Installed probe timeout: arguments=$Arguments; mainWindow=$($proc.MainWindowTitle); pid=$($proc.Id)"
            $proc.Kill(); $null = $proc.WaitForExit(5000)
            if ($proc.HasExited) {
                Write-Host "Probe stdout: $($outTask.GetAwaiter().GetResult())"
                Write-Host "Probe stderr: $($errTask.GetAwaiter().GetResult())"
            }
            throw "Installed EXE probe timed out: $Label"
        }
        $out=$outTask.GetAwaiter().GetResult().Trim()
        $err=$errTask.GetAwaiter().GetResult().Trim()
        if ($proc.ExitCode -ne 0) { throw "Installed EXE $Label exited $($proc.ExitCode): $out `n$err" }
        return @{ Out=$out; Err=$err }
    } finally {
        if (!$proc.HasExited) { $proc.Kill(); $null = $proc.WaitForExit(5000) }
        $proc.Dispose()
    }
}

# Installation must not forcibly close an existing actual RadarDesk process.
$running = Start-Probe (Join-Path $Package 'RadarDesk.exe') '--theme light' 'running-app' $true
try {
    $outTask=$running.StandardOutput.ReadToEndAsync()
    $errTask=$running.StandardError.ReadToEndAsync()
    $ready=$false
    for ($i=0; $i -lt 100 -and !$running.HasExited; $i++) {
        Start-Sleep -Milliseconds 150
        $running.Refresh()
        if ($running.MainWindowHandle -ne [IntPtr]::Zero) { $ready=$true; break }
    }
    if (!$ready) { throw 'Existing RadarDesk window did not start.' }
    Run-Setup $setup 'running-rejection' 2
    if ($running.HasExited -or (Test-Path -LiteralPath $installed) -or (Test-Path -LiteralPath $reg)) {
        throw 'Running application was stopped or installer wrote before refusal.'
    }
    Write-Host 'PASS: actual running RadarDesk refused, no process termination, no installation.'
} finally {
    if (!$running.HasExited) { $running.Kill(); $null = $running.WaitForExit(5000) }
    $running.Dispose()
}

Run-Setup $setup 'fresh-install' 0
$owned = @(Get-PortableTreeFiles $Package | Sort-Object)
Assert-PortableFileSet $installed ($owned + @('NSIS-LICENSE.txt','Uninstall.exe','installed.marker'))
foreach ($name in $owned) {
    if ((Get-PortableHash (Join-Path $Package $name)) -cne (Get-PortableHash (Join-Path $installed $name))) {
        throw "Installed file differs from verified portable: $name"
    }
}
$marker = Join-Path $installed 'installed.marker'
if ([IO.File]::ReadAllText($marker) -cne "RadarDesk windows-x64 installed`n") { throw 'Unexpected installer marker.' }
if ((Get-Content -LiteralPath (Join-Path $installed 'NSIS-LICENSE.txt') -Raw) -notmatch '(?i)zlib') { throw 'NSIS license missing.' }
$entry = Get-ItemProperty -LiteralPath $reg
if ($entry.InstallLocation -ine $installed -or $entry.DisplayVersion -cne $version -or
    $entry.UninstallString -ine ('"' + (Join-Path $installed 'Uninstall.exe') + '"') -or
    !(Test-Path -LiteralPath $shortcut -PathType Leaf)) { throw 'Incorrect per-user uninstall entry or Start menu shortcut.' }
$link = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
if ($link.TargetPath -ine (Join-Path $installed 'RadarDesk.exe')) { throw 'Start menu shortcut target mismatch.' }
Write-Host 'PASS: installed every exact portable file, legal material, marker, per-user uninstall entry and shortcut.'

Run-Setup $setup 'same-version-rejection' 3
foreach ($name in $owned) {
    if ((Get-PortableHash (Join-Path $Package $name)) -cne (Get-PortableHash (Join-Path $installed $name))) {
        throw 'Same-version refusal changed installed bytes.'
    }
}
$versionResult = Run-App '--version' 'installed-version' 30000
if ($versionResult.Out -cne "RadarDesk $version") { throw "Installed version mismatch: $($versionResult.Out)" }
$tls = Run-App '--update-tls-check' 'installed-tls' 30000
Assert-PortableTlsEvidence ($tls.Out + "`n" + $tls.Err) $installed
$smoke = Run-App '--workspace-smoke --window-size 1366x768 --theme light' 'installed-smoke' 120000
$smokeText = $smoke.Out + "`n" + $smoke.Err
Write-Host $smokeText
if ($smokeText -notmatch 'DEVICE WORKSPACE checks 63 ALL PASS' -or $smokeText -notmatch 'apply safe UART draft offline') {
    throw 'Installed native offline workspace failed.'
}
Write-Host 'PASS: direct installed qwindows version and native offline workspace, no development kit.'

# Prove uninstall only removes owned files. Create synthetic unknown files
# and previous-version sibling, plus a uniquely named preference marker.
$unknownFile = Join-Path $installed 'user-project-must-remain.txt'
$previous = Join-Path $base 'synthetic-previous-version-probe'
if (Test-Path -LiteralPath $previous) { throw 'Previous-version fixture already exists.' }
$null = New-Item -Path $previous -ItemType Directory
$previousFile = Join-Path $previous 'old-version-must-remain.txt'
[IO.File]::WriteAllText($unknownFile,'synthetic user project')
[IO.File]::WriteAllText($previousFile,'synthetic old version')
$settings = 'HKCU:\Software\RadarDesk\RadarDesk'
$settingName = 'synthetic-installer-probe'
foreach ($key in @('HKCU:\Software\RadarDesk', $settings)) {
    if (!(Test-Path -LiteralPath $key)) { $null = New-Item -Path $key }
}
if ((Get-ItemProperty -LiteralPath $settings).PSObject.Properties.Name -contains $settingName) { throw 'Preference fixture already exists.' }
$null = New-ItemProperty -LiteralPath $settings -Name $settingName -Value 'must remain'
try {
    # Normal NSIS uninstaller copies itself to temp; wait for observed state,
    # not merely the original process's early exit.
    Run-Setup (Join-Path $installed 'Uninstall.exe') 'uninstall' 0
    $deadline=[DateTime]::UtcNow.AddSeconds(60)
    while ([DateTime]::UtcNow -lt $deadline -and ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $marker) -or (Test-Path -LiteralPath (Join-Path $installed 'Uninstall.exe')))) {
        Start-Sleep -Milliseconds 500
    }
    foreach ($name in $owned + @('NSIS-LICENSE.txt','Uninstall.exe','installed.marker')) {
        if (Test-Path -LiteralPath (Join-Path $installed $name)) { throw "Owned file was not removed: $name" }
    }
    if ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $shortcut) -or
        [IO.File]::ReadAllText($unknownFile) -cne 'synthetic user project' -or
        [IO.File]::ReadAllText($previousFile) -cne 'synthetic old version' -or
        (Get-ItemPropertyValue -LiteralPath $settings -Name $settingName) -cne 'must remain') {
        throw 'Uninstall did not preserve unknown files, previous version and settings or left registration.'
    }
    Write-Host 'PASS: uninstalled only owned files and own registration; unknown files, previous version and preferences preserved.'
} finally {
    # Remove only synthetic fixture data created by this test.
    Remove-ItemProperty -LiteralPath $settings -Name $settingName -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $unknownFile,$previousFile -ErrorAction SilentlyContinue
    if ((Test-Path -LiteralPath $previous) -and !(Get-ChildItem -LiteralPath $previous -Force)) { Remove-Item -LiteralPath $previous }
    if ((Test-Path -LiteralPath $installed) -and !(Get-ChildItem -LiteralPath $installed -Force)) { Remove-Item -LiteralPath $installed }
}
Assert-PortableContents $Package
Write-Host 'PASS: source portable distribution remained unchanged.'
