# SPDX-License-Identifier: MIT
# Packaging/test helpers. Dot-source only; no deployment side effects.
$PortableQtVersion = '6.8.3'
$PortableQtOriginals = [ordered]@{
    'Qt6Core.dll' = 'bin/Qt6Core.dll'
    'Qt6Gui.dll' = 'bin/Qt6Gui.dll'
    'Qt6Widgets.dll' = 'bin/Qt6Widgets.dll'
    'Qt6Network.dll' = 'bin/Qt6Network.dll'
    'Qt6SerialPort.dll' = 'bin/Qt6SerialPort.dll'
    'platforms/qwindows.dll' = 'plugins/platforms/qwindows.dll'
    'tls/qschannelbackend.dll' = 'plugins/tls/qschannelbackend.dll'
}
# VS 2022 REDIST list, release Microsoft.VC143.CRT only. Never copy all of
# VC/Redist, System32, compiler/SDK directories, or a redistributable installer.
$PortableCrtRequired = @('msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')
$PortableCrtAllowed = $PortableCrtRequired + @(
    'msvcp140_1.dll','msvcp140_2.dll','msvcp140_atomic_wait.dll',
    'msvcp140_codecvt_ids.dll','concrt140.dll'
)
# Pinned application-local 200U files. No device drivers, V120 CRT, SDK headers,
# other model plugins, or SDK import libraries are part of a binary distribution.
$PortableZlgHashes = [ordered]@{
    'zlgcan.dll' = 'ba5d526921a2b5c491bb1105ef045763b10d7d4f3780a9dcb7c111bf03cbc71c'
    'kerneldlls/USBCANFD.dll' = '219c820ee17523431cc62157340d1002da760ece0ede8835458930526ba5bcc4'
    'kerneldlls/dll_cfg.ini' = '2459fa27fbb5c3fab6b3134c798d2d2c8e8c6dc9ec5d1fd9d803799836205cfd'
    'kerneldlls/devices_property/can.xml' = 'a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f'
    'kerneldlls/devices_property/default/can.xml' = 'a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f'
    'kerneldlls/devices_property/usbcanfd-200u.xml' = 'e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94'
    'kerneldlls/devices_property/default/usbcanfd-200u.xml' = 'e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94'
    'kerneldlls/devices_property/device_locale_strings.xml' = '63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b'
    'kerneldlls/devices_property/default/device_locale_strings.xml' = '63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b'
    'licenses/zlg/zlgcan License.txt' = '97015eff9462b088e19acf0d411f389dfe246e42e236d42e97ef4fae1acc2873'
}
$PortableDocs = @('licenses/zlg/README.md','LICENSE','README.md','README_zh.md','THIRD_PARTY_NOTICES.md',
    'WINDOWS-PORTABLE.md','PORTABLE-THIRD-PARTY-NOTICES.md','BUILD-INFO.txt','qt.conf')
$PortableSourceHashes = [ordered]@{
    'licenses/qt-source/qtbase-everywhere-src-6.8.3.tar.xz' = '56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80'
    'licenses/qt-source/qtserialport-everywhere-src-6.8.3.tar.xz' = 'c164a0392dc7cab3d072fa8fdcacc8fc4f3e685234b021b3128020719cdf5fa5'
}
function Get-PortableTreeFiles([string]$Folder) {
    foreach ($item in @(Get-ChildItem -LiteralPath $Folder -Force -Recurse)) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Unexpected link in package: $($item.FullName)"
        }
        if (!$item.PSIsContainer) {
            $item.FullName.Substring($Folder.Length + 1).Replace('\','/')
        }
    }
}
function Get-PortableHash([string]$File) {
    (Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash.ToLowerInvariant()
}
function Assert-PortableFileSet([string]$Folder, [string[]]$Expected) {
    $actual = @(Get-PortableTreeFiles $Folder | Sort-Object)
    $difference = @(Compare-Object -ReferenceObject @($Expected | Sort-Object) -DifferenceObject $actual -CaseSensitive)
    if ($difference.Count) {
        throw "Unexpected/missing deployment files:`n$($difference | Out-String)"
    }
}
function Write-PortableManifest([string]$Folder) {
    $manifest = Join-Path $Folder 'SHA256SUMS.txt'
    if (Test-Path -LiteralPath $manifest) { throw 'Manifest already exists.' }
    $lines = @(Get-PortableTreeFiles $Folder | Sort-Object | ForEach-Object {
        "$(Get-PortableHash (Join-Path $Folder $_))  $_"
    })
    [IO.File]::WriteAllLines($manifest, [string[]]$lines, [Text.UTF8Encoding]::new($false))
}
function Assert-PortableManifest([string]$Folder) {
    $actual = @(Get-PortableTreeFiles $Folder | Sort-Object)
    $lines = @(Get-Content -LiteralPath (Join-Path $Folder 'SHA256SUMS.txt') -Encoding UTF8)
    $seen = @{}
    foreach ($line in $lines) {
        if ($line -cnotmatch '^([a-f0-9]{64})  ([^\\:\r\n]+)$') { throw 'Malformed manifest entry.' }
        $hash = $Matches[1]
        $name = $Matches[2]
        if ($name -notin $actual -or $name -eq 'SHA256SUMS.txt' -or $seen.ContainsKey($name) -or
            $name -match '(^|/)\.\.?(/|$)' -or (Get-PortableHash (Join-Path $Folder $name)) -cne $hash) {
            throw "Unmatched, unsafe or altered manifest file: $name"
        }
        $seen[$name] = $true
    }
    if ($seen.Count + 1 -ne $actual.Count) { throw 'Manifest does not cover all files.' }
}
function Assert-PortableContents([string]$Folder) {
    $files = @(Get-PortableTreeFiles $Folder | Sort-Object)
    $required = @('RadarDesk.exe','SHA256SUMS.txt') + @($PortableQtOriginals.Keys) + $PortableCrtRequired + $PortableDocs + @($PortableSourceHashes.Keys) + @($PortableZlgHashes.Keys)
    foreach ($name in $required) {
        if ($name -cnotin $files) { throw "Missing package file: $name" }
    }
    foreach ($name in $files) {
        if ($name -cin $required -or $name -cin $PortableCrtAllowed) { continue }
        # Source/legal notices only. No runtime, installer, kit, vendor, test
        # capture or arbitrary file under the licenses subtree.
        if ($name -cmatch '^licenses/qt-notices/(qtbase|qtserialport)/LICENSES/[^/]+\.txt$') { continue }
        if ($name -cmatch '^licenses/qt-notices/(qtbase|qtserialport)/.+' -and
            [IO.Path]::GetFileName($name) -match '^(license|licence|copying|copyright|notice|thirdparty|qt_attribution)' -and
            [IO.Path]::GetExtension($name) -in @('','.txt','.text','.md','.html','.rst','.json')) { continue }
        throw "Unexpected portable package file: $name"
    }
    foreach ($name in $PortableZlgHashes.Keys) {
        if ((Get-PortableHash (Join-Path $Folder $name)) -cne $PortableZlgHashes[$name]) {
            throw "200U component or notice hash mismatch: $name"
        }
    }
    foreach ($module in @('qtbase', 'qtserialport')) {
        foreach ($license in @('LGPL-3.0-only.txt','GPL-3.0-only.txt')) {
            if ("licenses/qt-notices/$module/LICENSES/$license" -cnotin $files) { throw "Missing $module $license" }
        }
    }
    foreach ($name in $PortableSourceHashes.Keys) {
        if ((Get-PortableHash (Join-Path $Folder $name)) -cne $PortableSourceHashes[$name]) {
            throw "Qt corresponding source hash mismatch: $name"
        }
    }
    Assert-PortableManifest $Folder
}

function Assert-PortableTlsEvidence([string]$Text, [string]$Folder) {
    if ($Text -notmatch 'RADARDESK UPDATE TLS\s+"?schannel"?\s+PASS') {
        throw "Native Schannel TLS probe did not pass: $Text"
    }
    $expected = [IO.Path]::GetFullPath((Join-Path $Folder 'tls/qschannelbackend.dll')).Replace('\','/')
    $lines = @($Text.Replace('\','/') -split '\r?\n' | Where-Object {
        $_ -match '(?i)qschannelbackend\.dll.*\bloaded library\b|\bloaded library\b.*qschannelbackend\.dll'
    })
    if (!$lines.Count) { throw "Missing real Qt Schannel loaded-library diagnostic: $Text" }
    foreach ($line in $lines) {
        if ($line.IndexOf($expected, [StringComparison]::OrdinalIgnoreCase) -lt 0) {
            throw "Schannel plugin was loaded outside the tested distribution: $line"
        }
        Write-Host "PASS: native Schannel plugin actual load: $line"
    }
}

# Validate the actual native app output, not just a canned success sentence.
# New checks may increase the count; removing any existing floor, behavioral
# marker, or evidence line cannot silently make a package qualify.
function Assert-PortableWorkspaceEvidence([string]$Text) {
    $lines = @($Text -split '\r?\n' | ForEach-Object { $_.TrimEnd() } | Where-Object { $_ })
    $passes = @($lines | Where-Object { $_ -clike 'PASS *' })
    $summaries = @($lines | Where-Object { $_ -clike 'DEVICE WORKSPACE checks *' })
    $required = @(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../tests/fixtures/windows-workspace-required.txt'))
    if ($required.Count -lt 64 -or @($required | Sort-Object -Unique).Count -ne $required.Count -or
        $passes.Count -lt $required.Count -or @($passes | Sort-Object -Unique).Count -ne $passes.Count -or
        $summaries.Count -ne 1 -or $summaries[0] -cne "DEVICE WORKSPACE checks $($passes.Count) ALL PASS" -or
        $lines[-1] -cne $summaries[0] -or @($lines | Where-Object { $_ -cmatch '^FAIL(?:\s|$)' }).Count) {
        throw 'Incomplete native workspace assertion count or failure.'
    }
    # All baseline checkpoints, in execution order. Additional distinct
    # assertions are allowed; fabricated filler cannot replace an old one.
    $next = 0
    foreach ($line in $passes) {
        if ($next -lt $required.Count -and $line -ceq ('PASS ' + $required[$next])) { ++$next }
    }
    if ($next -ne $required.Count) { throw "Missing native workspace evidence: $($required[$next])" }
}
