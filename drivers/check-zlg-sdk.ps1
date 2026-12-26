# SPDX-License-Identifier: MIT
# Diagnostic inventory only; no DLL loading, hardware access or installation.
param([Parameter(Mandatory=$true)][string]$SdkRoot)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path -LiteralPath $SdkRoot).Path
if (!(Test-Path -LiteralPath $root -PathType Container)) { throw "SdkRoot must be a directory." }
function Get-PeArchitecture([string]$Path) {
    $stream = $null
    $reader = $null
    try {
        $stream = [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
        $reader = [IO.BinaryReader]::new($stream)
        if ($stream.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5A4D) { return "Not PE" }
        $stream.Position = 0x3c
        $peOffset = $reader.ReadUInt32()
        if ($peOffset -gt $stream.Length - 6) { return "Invalid PE offset" }
        $stream.Position = $peOffset
        if ($reader.ReadUInt32() -ne 0x00004550) { return "Invalid PE signature" }
        switch ($reader.ReadUInt16()) {
            0x8664 { return "x64" }
            0x014c { return "x86" }
            0xaa64 { return "ARM64" }
            default { return "Other" }
        }
    } catch { return "Unreadable" }
    finally {
        if ($reader) { $reader.Dispose() }
        if ($stream) { $stream.Dispose() }
    }
}
Write-Host "Inventory of a user-specified SDK directory; no DLL will be loaded."
$items = Get-ChildItem -LiteralPath $root -Recurse -Depth 4 -File |
    Where-Object { $_.Name -ieq "zlgcan.dll" -or $_.Name -ieq "zlgcan.lib" -or $_.Name -ieq "zlgcan.h" }
if (!$items) {
    Write-Host "No common-named candidate found. Confirm the actual vendor SDK package and header names."
    exit 1
}
$items | ForEach-Object {
    $arch = if ($_.Extension -ieq ".dll") { Get-PeArchitecture $_.FullName } else { "n/a" }
    [PSCustomObject]@{ Name=$_.Name; Architecture=$arch; Bytes=$_.Length; Directory=$_.DirectoryName }
} | Format-Table -AutoSize
Write-Host "Candidates only. Verify legal SDK access, ABI/version, driver, and actual device through a separate bench test."
