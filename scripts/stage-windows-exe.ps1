# SPDX-License-Identifier: MIT
# CI stages a flat, auditable EXE-only artifact. Never deploy here.
[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$Output)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build-msvc/bin/Release/RadarDesk.exe'
if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Missing tested executable: $exe" }
if (Test-Path -LiteralPath $Output) { throw "Staging directory already exists: $Output" }
$null = New-Item -Path $Output -ItemType Directory
$destination = (Resolve-Path -LiteralPath $Output).Path
foreach ($name in @('Run-RadarDesk.ps1','Run-RadarDesk.cmd','WINDOWS-LAUNCH.md','README.md','README_zh.md','LICENSE','THIRD_PARTY_NOTICES.md')) {
    [IO.File]::Copy((Join-Path $root $name), (Join-Path $destination $name), $false)
}
$notice=Join-Path $root 'third_party/zlg/200u-x64/zlgcan License.txt'
if ((Get-FileHash -LiteralPath $notice -Algorithm SHA256).Hash -ne '97015eff9462b088e19acf0d411f389dfe246e42e236d42e97ef4fae1acc2873') { throw 'Missing exact ZLG notice.' }
[IO.File]::Copy($notice,(Join-Path $destination 'zlgcan License.txt'),$false)
[IO.File]::Copy($exe, (Join-Path $destination 'RadarDesk.exe'), $false)
$exampleDir = Join-Path $destination 'examples'
$null = New-Item -Path $exampleDir -ItemType Directory
[IO.File]::Copy((Join-Path $root 'examples/Demo_Radar.dbc'), (Join-Path $exampleDir 'Demo_Radar.dbc'), $false)
$commit = & git -C $root rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw 'Cannot identify source commit.' }
$hash = (Get-FileHash -LiteralPath (Join-Path $destination 'RadarDesk.exe') -Algorithm SHA256).Hash
@(
    'RadarDesk Windows x64 - EXE-only CI artifact',
    "Source commit: $commit",
    "Build run: $env:GITHUB_RUN_ID / attempt $env:GITHUB_RUN_ATTEMPT",
    "RadarDesk.exe SHA-256: $hash",
    'Qt kit: 6.8.3 MSVC 2022 64-bit with Qt Serial Port, Qt Network and Schannel (Qt Base)',
    'Microsoft Visual C++ v14 x64 runtime must be installed separately.',
    '200U adapter compiled; EXE-only artifact intentionally excludes the runtime. Use the complete portable or setup package for 200U.',
    'This hash identifies the built EXE; it is not a publisher signature.'
) | Set-Content -LiteralPath (Join-Path $destination 'BUILD-INFO.txt') -Encoding UTF8
Write-Host "Staged tested EXE-only artifact: $destination"
