# SPDX-License-Identifier: MIT
param(
  [Parameter(Mandatory=$true)][string]$QtPrefix,
  [switch]$Deploy,
  [switch]$EnableZlgRx, # compatible explicit ON; default is ON for native x64
  [switch]$DisableZlgRx,
  [string]$ZlgSdkRoot = ""
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
if (!(Test-Path (Join-Path $QtPrefix "lib/cmake/Qt6/Qt6Config.cmake"))) {
    throw "QtPrefix must point to a Qt6 MSVC x64 kit, e.g. E:/Qt/6.8.2/msvc2022_64."
}
$QtPrefix = (Resolve-Path -LiteralPath $QtPrefix).Path
$BuildDir = "build-msvc"
if($DisableZlgRx -and ($EnableZlgRx -or $ZlgSdkRoot)) { throw 'Do not combine -DisableZlgRx with an enable/override option.' }
$ZlgArgs = @('-DRADARDESK_ENABLE_ZLG_RX=ON', "-DRADARDESK_ZLG_SDK_ROOT=$Root/third_party/zlg/200u-x64")
if($DisableZlgRx) {
    $BuildDir = "build-msvc-no-zlg"
    $ZlgArgs = @('-DRADARDESK_ENABLE_ZLG_RX=OFF')
} elseif($ZlgSdkRoot) {
    $ZlgSdkRoot = (Resolve-Path -LiteralPath $ZlgSdkRoot).Path
    $BuildDir = "build-msvc-zlg-rx"
    $ZlgArgs = @('-DRADARDESK_ENABLE_ZLG_RX=ON', "-DRADARDESK_ZLG_SDK_ROOT=$ZlgSdkRoot")
}
$PreviousPath = $env:Path
$PreviousPluginPath = $env:QT_PLUGIN_PATH
Push-Location $Root
try {
    # CMake locates headers/libraries through its prefix; Windows runtime/CTest
    # also need the matching Qt DLLs and platform plugins.
    $env:Path = (Join-Path $QtPrefix "bin") + ";" + $PreviousPath
    $env:QT_PLUGIN_PATH = (Join-Path $QtPrefix "plugins")
    & cmake -S . -B $BuildDir -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$QtPrefix" @ZlgArgs
    if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed." }
    & cmake --build $BuildDir --config Release --parallel
    if ($LASTEXITCODE -ne 0) { throw "Build failed." }
    $TestStartedUtc = [DateTime]::UtcNow
    & ctest --test-dir $BuildDir -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) {
        # Preserve the actual synthetic assertion text when Qt's GUI subsystem
        # wrote no usable message to CTest. Do not dump captures or project files.
        Get-ChildItem -LiteralPath $BuildDir -Filter "ui-audit-*.log" -File |
            Where-Object { $_.LastWriteTimeUtc -ge $TestStartedUtc.AddSeconds(-1) } |
            ForEach-Object {
                Write-Host "UI audit diagnostics: $($_.Name)"
                Get-Content -LiteralPath $_.FullName -Encoding UTF8
            }
        throw "Tests failed."
    }
    if ($Deploy) {
        & (Join-Path $QtPrefix "bin/windeployqt.exe") --release "$BuildDir/bin/Release/RadarDesk.exe"
        if ($LASTEXITCODE -ne 0) { throw "windeployqt failed." }
    }
    Write-Host "RadarDesk: $BuildDir/bin/Release/RadarDesk.exe"
    if (!$DisableZlgRx) { Write-Host "Verified app-local 200U runtime staged. Device driver and Microsoft VC++ 2013 x64 remain system prerequisites. No device was opened." }
} finally {
    $env:Path = $PreviousPath
    $env:QT_PLUGIN_PATH = $PreviousPluginPath
    Pop-Location
}
