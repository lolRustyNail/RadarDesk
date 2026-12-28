# SPDX-License-Identifier: MIT
# Synthetic manifest/allowlist regressions; no Windows DLLs or downloads.
param([Parameter(Mandatory=$true)][string]$Scratch)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../scripts/windows-portable-common.ps1')
if (Test-Path -LiteralPath $Scratch) { throw 'Synthetic probe scratch already exists.' }
$null = New-Item -Path $Scratch -ItemType Directory
$Scratch = (Resolve-Path -LiteralPath $Scratch).Path
function Expect-PortableFailure([scriptblock]$Action, [string]$Pattern) {
    try { & $Action } catch {
        if ($_.Exception.Message -notmatch $Pattern) { throw }
        return
    }
    throw "Expected rejection: $Pattern"
}
# The names are fake plain text, not actual runtime/license files. Replace
# expected source hashes only in this helper test scope.
$files = @('RadarDesk.exe') + @($PortableQtOriginals.Keys) + $PortableCrtRequired + $PortableDocs + @($PortableSourceHashes.Keys) + @($PortableZlgHashes.Keys)
foreach ($module in @('qtbase','qtserialport')) {
    $files += @("licenses/qt-notices/$module/LICENSES/LGPL-3.0-only.txt", "licenses/qt-notices/$module/LICENSES/GPL-3.0-only.txt")
}
foreach ($name in $files) {
    $path = Join-Path $Scratch $name
    $null = New-Item -Path (Split-Path $path -Parent) -ItemType Directory -Force
    [IO.File]::WriteAllText($path, "synthetic $name")
}
Assert-PortableFileSet $Scratch $files
foreach ($name in @($PortableSourceHashes.Keys)) { $PortableSourceHashes[$name] = Get-PortableHash (Join-Path $Scratch $name) }
foreach ($name in @($PortableZlgHashes.Keys)) { $PortableZlgHashes[$name] = Get-PortableHash (Join-Path $Scratch $name) }
Write-PortableManifest $Scratch
Assert-PortableContents $Scratch
Write-Host 'PASS: complete synthetic package and manifest'
$zlg = Join-Path $Scratch 'kerneldlls/USBCANFD.dll'
[IO.File]::AppendAllText($zlg, 'changed')
Expect-PortableFailure { Assert-PortableContents $Scratch } '200U component or notice hash mismatch'
[IO.File]::WriteAllText($zlg, 'synthetic kerneldlls/USBCANFD.dll')
$sourceName = @($PortableSourceHashes.Keys)[0]
$source = Join-Path $Scratch $sourceName
[IO.File]::AppendAllText($source, 'changed')
Expect-PortableFailure { Assert-PortableContents $Scratch } 'source hash mismatch'
[IO.File]::WriteAllText($source, "synthetic $sourceName")
$exe = Join-Path $Scratch 'RadarDesk.exe'
[IO.File]::AppendAllText($exe, 'changed')
Expect-PortableFailure { Assert-PortableContents $Scratch } 'altered manifest file'
[IO.File]::WriteAllText($exe, 'synthetic RadarDesk.exe')
$extra = Join-Path $Scratch 'unexpected.dll'
[IO.File]::WriteAllText($extra, 'not executable')
Expect-PortableFailure { Assert-PortableContents $Scratch } 'Unexpected portable package file'
Remove-Item -LiteralPath $extra
$notice = Join-Path $Scratch 'licenses/qt-notices/qtbase/LICENSES/LGPL-3.0-only.txt'
Remove-Item -LiteralPath $notice
Expect-PortableFailure { Assert-PortableContents $Scratch } 'Missing qtbase'
[IO.File]::WriteAllText($notice, 'synthetic licenses/qt-notices/qtbase/LICENSES/LGPL-3.0-only.txt')
Assert-PortableContents $Scratch
Write-Host 'PASS: source/EXE alteration, unexpected DLL, missing license rejected; restored package passes'

# Only genuine loaded-library diagnostic (not merely found metadata), exact
# staged path, and successful Schannel capability qualify for the gate.
$pluginPath = (Join-Path $Scratch 'tls/qschannelbackend.dll').Replace('\','/')
$syntheticPass = "RADARDESK UPDATE TLS `"schannel`" PASS`nqt.core.library: `"$pluginPath`" loaded library"
Assert-PortableTlsEvidence $syntheticPass $Scratch
Expect-PortableFailure { Assert-PortableTlsEvidence ("RADARDESK UPDATE TLS `"schannel`" PASS`n found metadata in $pluginPath") $Scratch } 'Missing real Qt Schannel'
Expect-PortableFailure { Assert-PortableTlsEvidence ("RADARDESK UPDATE TLS `"schannel`" PASS`nqt.core.library: `"C:/other/tls/qschannelbackend.dll`" loaded library") $Scratch } 'outside the tested'
Expect-PortableFailure { Assert-PortableTlsEvidence ("RADARDESK UPDATE TLS `"openssl`" PASS`nqt.core.library: `"$pluginPath`" loaded library") $Scratch } 'probe did not pass'
Write-Host 'PASS: exact synthetic TLS loaded-library evidence and three rejection paths'
