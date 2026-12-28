# SPDX-License-Identifier: MIT
# Windows CI exercises the launcher on the actual staged EXE. A no-Windows
# helper audit is available without loading DLLs, drivers, or hardware.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Launcher,
    [Parameter(Mandatory=$true)][string]$Scratch,
    [string]$Kit,
    [switch]$HelpersOnly
)
$ErrorActionPreference = 'Stop'
$Launcher = (Resolve-Path -LiteralPath $Launcher).Path
if (Test-Path -LiteralPath $Scratch) { throw "Test scratch already exists: $Scratch" }
$null = New-Item -Path $Scratch -ItemType Directory
$Scratch = (Resolve-Path -LiteralPath $Scratch).Path
$parsedTokens = $null; $parseErrors = $null
$null = [System.Management.Automation.Language.Parser]::ParseFile($Launcher, [ref]$parsedTokens, [ref]$parseErrors)
if ($parseErrors.Count) { throw ($parseErrors | Out-String) }
. $Launcher
function Assert-True([bool]$Condition, [string]$Message) {
    if (!$Condition) { throw "FAIL: $Message" }
    Write-Host "PASS: $Message"
}
function Expect-Failure([scriptblock]$Action, [string]$Pattern) {
    $caught = $null
    try { & $Action } catch { $caught = $_.Exception.Message }
    Assert-True ($null -ne $caught -and $caught -match $Pattern) "Failure is diagnosed: $Pattern"
}
# RadarDesk.exe uses the WIN32/GUI subsystem. Qt 6.8's command-line parser
# may show a blocking native message box for --version without a console or
# redirected handles. Request noninteractive parser output only for this
# child probe; ordinary GUI/help behavior remains unchanged.
# https://doc.qt.io/qt-6.8/qcommandlineparser.html
function New-NativeVersionProbe([string]$Exe, [string]$Directory, [string]$Bin, [string]$Plugins) {
    $info = New-LocalProcess $Exe $Directory $Bin $Plugins '--version'
    $info.EnvironmentVariables['QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES'] = '1'
    return $info
}
function Read-LocalProcessOutput([Diagnostics.ProcessStartInfo]$Info, [int]$WaitMs) {
    $Info.RedirectStandardOutput = $true
    $Info.RedirectStandardError = $true
    $process = [Diagnostics.Process]::Start($Info)
    try {
        # Drain both streams concurrently, not after a potentially blocked
        # child. GUI-subsystem applications can write to redirected handles.
        $stdout = $process.StandardOutput.ReadToEndAsync()
        $stderr = $process.StandardError.ReadToEndAsync()
        if (!$process.WaitForExit($WaitMs)) {
            $process.Kill()
            throw "Timed out waiting for $($Info.FileName) $($Info.Arguments)"
        }
        $output = $stdout.GetAwaiter().GetResult().Trim()
        $diagnostics = $stderr.GetAwaiter().GetResult().Trim()
        # Limit diagnostics to process output, never print the environment.
        if ($diagnostics.Length -gt 2048) { $diagnostics = $diagnostics.Substring(0, 2048) + ' [truncated]' }
        if ($process.ExitCode -ne 0) {
            $hex = [BitConverter]::ToUInt32([BitConverter]::GetBytes([int]$process.ExitCode), 0).ToString('X8')
            throw "$($Info.FileName) $($Info.Arguments) exited with $($process.ExitCode) (0x$hex). STDERR: $diagnostics"
        }
        if ($diagnostics) { Write-Host "STDERR: $diagnostics" }
        return $output
    } finally { $process.Dispose() }
}
# Tiny fake headers are not executable images; these tests prove the helpers
# inspect headers and reject malformed input without trying to load any binary.
$fake = Join-Path $Scratch 'fake-pe'
$bytes = [byte[]]::new(80)
$bytes[0] = 0x4d; $bytes[1] = 0x5a; $bytes[0x3c] = 64
$bytes[64] = 0x50; $bytes[65] = 0x45; $bytes[68] = 0x64; $bytes[69] = 0x86
[IO.File]::WriteAllBytes($fake, $bytes)
Assert-True ((Get-PeMachine $fake) -eq 0x8664) 'PE header reports x64'
$bytes[68] = 0x4c; $bytes[69] = 0x01
[IO.File]::WriteAllBytes($fake, $bytes)
Expect-Failure { Assert-X64Pe $fake } 'Not an x64'
$bytes[0x3c] = 255
[IO.File]::WriteAllBytes($fake, $bytes)
Expect-Failure { Get-PeMachine $fake } 'Invalid PE header'
foreach ($value in @('relative/Qt','\\server\share','C:\foo;bar','C:\file:stream')) {
    Expect-Failure { Assert-DrivePathShape $value } 'absolute local drive path'
}
Assert-DrivePathShape 'D:\Qt Kits\6.8.3\msvc2022_64'
$sample = Join-Path $Scratch 'clean-artifact'
$null = New-Item -Path $sample -ItemType Directory
$null = New-Item -Path (Join-Path $sample 'examples') -ItemType Directory
[IO.File]::WriteAllText((Join-Path $sample 'examples/sample.dbc'), 'synthetic')
Assert-ExeOnlyFolder $sample
$null = New-Item -Path (Join-Path $sample 'plugins') -ItemType Directory
Expect-Failure { Assert-ExeOnlyFolder $sample } 'Unexpected directory'
$bin = Join-Path $Scratch 'Qt/bin'
$plugins = Join-Path $Scratch 'Qt/plugins'
$old = $env:QT_PLUGIN_PATH; $oldPath = $env:PATH
$oldParserMessages = $env:QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES
try {
    $env:QT_PLUGIN_PATH = 'inherited-and-untrusted'
    $env:QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES = 'inherited-and-untrusted'
    $info = New-LocalProcess $fake $Scratch $bin $plugins
    Assert-True ($info.EnvironmentVariables['QT_PLUGIN_PATH'] -eq $plugins -and
                 $info.EnvironmentVariables['PATH'].StartsWith($bin) -and
                 !$info.UseShellExecute -and $env:QT_PLUGIN_PATH -eq 'inherited-and-untrusted' -and
                 $env:PATH -eq $oldPath) 'Only child process environment is changed'
    $nativeProbe = New-NativeVersionProbe $fake $Scratch $bin $plugins
    Assert-True ($nativeProbe.Arguments -eq '--version' -and
                 $nativeProbe.EnvironmentVariables['QT_QPA_PLATFORM'] -eq 'windows' -and
                 $nativeProbe.EnvironmentVariables['QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES'] -eq '1' -and
                 !$info.EnvironmentVariables.ContainsKey('QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES') -and
                 $env:QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES -eq 'inherited-and-untrusted') 'Only the native version child requests noninteractive parser output; qwindows retained'
} finally {
    $env:QT_PLUGIN_PATH = $old
    $env:QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES = $oldParserMessages
}
Assert-True (@(Get-KitFiles $Scratch $false $false).Count -eq 11) 'Normal mode requires MSVC kit files, five Qt DLLs, qwindows and Schannel'
Assert-True (@(Get-KitFiles $Scratch $true $true).Count -eq 13) 'Explicit deployment/smoke add required tools/plugins'
$mixed = Join-Path $Scratch 'mixed-runtime'
$null = New-Item -Path $mixed -ItemType Directory
[IO.File]::WriteAllText((Join-Path $mixed 'Qt6Core.dll'), 'not a DLL')
Expect-Failure { Assert-ExeOnlyFolder $mixed } 'Unexpected runtime file'
# Exercise actual exit handling using the current trusted PowerShell executable,
# not a fabricated Windows program or any installed Qt module.
$hostExe = (Get-Process -Id $PID).Path
$okProc = New-LocalProcess $hostExe $Scratch $bin $plugins '-NoProfile -NonInteractive -Command "exit 0"'
Wait-LocalProcess $okProc 20000 $true
$badProc = New-LocalProcess $hostExe $Scratch $bin $plugins '-NoProfile -NonInteractive -Command "exit 7"'
Expect-Failure { Wait-LocalProcess $badProc 20000 $true } 'exited with 7 \(0x00000007\)'
$captureProc = New-LocalProcess $hostExe $Scratch $bin $plugins '-NoProfile -NonInteractive -Command "[Console]::WriteLine(42); [Console]::Error.WriteLine(43); exit 0"'
Assert-True ((Read-LocalProcessOutput $captureProc 20000) -eq '42') 'Version probe captures actual child stdout independently of stderr'
Expect-Failure { Read-LocalProcessOutput $badProc 20000 } 'exited with 7 \(0x00000007\)'
$hangProc = New-LocalProcess $hostExe $Scratch $bin $plugins '-NoProfile -NonInteractive -Command "Start-Sleep -Seconds 5"'
Expect-Failure { Read-LocalProcessOutput $hangProc 500 } 'Timed out waiting for'
if ($HelpersOnly) {
    Expect-Failure { & $Launcher -CheckOnly } 'requires Windows x64'
    return
}
if (!$Kit) { throw 'Windows test requires the official installed Qt kit.' }
$artifact = Split-Path $Launcher -Parent
$expectedFiles = @('BUILD-INFO.txt','LICENSE','README.md','README_zh.md','RadarDesk.exe','Run-RadarDesk.cmd',
                   'Run-RadarDesk.ps1','THIRD_PARTY_NOTICES.md','WINDOWS-LAUNCH.md','examples/Demo_Radar.dbc','zlgcan License.txt') | Sort-Object
$actualFiles = @(Get-ChildItem -LiteralPath $artifact -Recurse -File | ForEach-Object {
    $_.FullName.Substring($artifact.Length+1).Replace('\','/')
} | Sort-Object)
Assert-True (!@(Compare-Object $expectedFiles $actualFiles).Count) 'Staged flat artifact matches the exact allowlist'
$exe = Join-Path $artifact 'RadarDesk.exe'
$before = (Get-FileHash -LiteralPath $exe).Hash
& $Launcher -QtPrefix $Kit -CheckOnly
$badKit = Join-Path $Scratch 'bad-kit'
$null = New-Item -Path $badKit -ItemType Directory
Expect-Failure { & $Launcher -QtPrefix $badKit -CheckOnly } 'Qt kit files missing or invalid'
& $Launcher -QtPrefix $Kit -OfflineSmoke
# QApplication initialization using the native Windows platform plugin,
# separately from the longer offscreen synthetic workspace test. The parser
# runs after QApplication construction, so the child must load qwindows.
$cmakeText = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../CMakeLists.txt') -Raw
$sourceVersion = [regex]::Match($cmakeText, '(?m)^project\(RadarDesk VERSION (\d+\.\d+\.\d+) LANGUAGES CXX\)')
Assert-True ($sourceVersion.Success) 'Source version found'
# Keep the check in sync with the version expression in CMakeLists.txt.
$productVersion = [regex]::Match($cmakeText, '(?m)^set\(RADARDESK_PRODUCT_VERSION "([^"]+)"\)')
Assert-True ($productVersion.Success) 'Source product version expression found'
$expectedVersion = 'RadarDesk ' + $productVersion.Groups[1].Value.Replace('${PROJECT_VERSION}', $sourceVersion.Groups[1].Value)
$version = New-NativeVersionProbe $exe $artifact (Join-Path $Kit 'bin') (Join-Path $Kit 'plugins')
Write-Host 'RUN: staged EXE --version with qwindows and redirected output (30s)'
$stagedVersion = Read-LocalProcessOutput $version 30000
Assert-True ($stagedVersion -ceq $expectedVersion) "Native qwindows application initialization: $stagedVersion (expected $expectedVersion)"
$kitTls = New-LocalProcess $exe $artifact (Join-Path $Kit 'bin') (Join-Path $Kit 'plugins') '--update-tls-check'
Wait-LocalProcess $kitTls 30000 $true
Write-Host "PASS: staged EXE uses matching kit Schannel capability without network"
$already = Join-Path $Scratch 'existing deployment'
$null = New-Item -Path $already -ItemType Directory
$sentinel = Join-Path $already 'keep.txt'
[IO.File]::WriteAllText($sentinel, 'original')
Expect-Failure { & $Launcher -QtPrefix $Kit -DeployTo $already } 'already exists'
Assert-True ([IO.File]::ReadAllText($sentinel) -eq 'original') 'Existing deployment untouched'
$deployment = Join-Path $Scratch 'fresh local deployment'
& $Launcher -QtPrefix $Kit -DeployTo $deployment
$copy = Join-Path $deployment 'RadarDesk.exe'
Assert-True ((Get-FileHash -LiteralPath $copy).Hash -eq $before) 'Deployment EXE identical to staged EXE'
$deployedVersion = New-NativeVersionProbe $copy $deployment $deployment $deployment
$deployedPath = $deployedVersion.EnvironmentVariables['PATH'] -split ';'
Assert-True ($deployedPath[0] -eq $deployment -and $deployedPath -notcontains (Join-Path $Kit 'bin') -and
             $deployedVersion.EnvironmentVariables['QT_PLUGIN_PATH'] -eq $deployment) 'Local deployment does not use the development kit PATH/plugins'
Write-Host 'RUN: local deployment EXE --version with qwindows and redirected output (30s)'
$localVersion = Read-LocalProcessOutput $deployedVersion 30000
Assert-True ($localVersion -ceq $expectedVersion) "Local deployment starts without the development kit PATH: $localVersion (expected $expectedVersion)"
$localTls = New-LocalProcess $copy $deployment $deployment $deployment '--update-tls-check'
Wait-LocalProcess $localTls 30000 $true
Write-Host "PASS: local deployment Schannel capability without network"
Assert-ExeOnlyFolder $artifact
Assert-True ((Get-FileHash -LiteralPath $exe).Hash -eq $before) 'Original EXE-only artifact unchanged'
Assert-True (@(Get-ChildItem -LiteralPath $artifact -Recurse -File | Where-Object { $_.Extension -eq '.dll' }).Count -eq 0) 'Artifact contains zero DLLs'
