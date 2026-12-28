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
    'ZLG SDK adapter: disabled. No proprietary libraries or runtime DLLs included.',
    'This hash identifies the built EXE; it is not a publisher signature.'
) | Set-Content -LiteralPath (Join-Path $destination 'BUILD-INFO.txt') -Encoding UTF8
Write-Host "Staged tested EXE-only artifact: $destination"
