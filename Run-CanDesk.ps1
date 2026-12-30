# SPDX-License-Identifier: MIT
# Launch the EXE-only CI artifact with your trusted, locally installed Qt kit.
[CmdletBinding()]
param(
    [string]$QtPrefix,
    [switch]$PromptIfMissing,
    [switch]$CheckOnly,
    [switch]$OfflineSmoke,
    [string]$DeployTo
)

$RequiredQtVersion = '6.8.3'
$QtDownload = 'https://www.qt.io/development/download-qt-installer-oss'
$MsvcDownload = 'https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist'
$QtDlls = @('Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll', 'Qt6SerialPort.dll', 'Qt6Network.dll')
$MsvcDlls = @('msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')

function Get-PeMachine([string]$File) {
    # Inspect only a small PE header; never load or run a candidate file.
    $stream = [IO.File]::OpenRead($File)
    try {
        $reader = New-Object IO.BinaryReader($stream)
        try {
            if ($stream.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5A4D) { throw "Not a Windows PE file: $File" }
            $stream.Position = 0x3c
            $offset = $reader.ReadUInt32()
            if ($offset -lt 64 -or [long]$offset + 6 -gt $stream.Length) { throw "Invalid PE header: $File" }
            $stream.Position = $offset
            if ($reader.ReadUInt32() -ne 0x4550) { throw "Invalid PE signature: $File" }
            return $reader.ReadUInt16()
        } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
}
function Assert-X64Pe([string]$File) {
    if (!(Test-Path -LiteralPath $File -PathType Leaf)) { throw "Missing required file: $File" }
    if ((Get-PeMachine $File) -ne 0x8664) { throw "Not an x64 Windows file: $File" }
}
function Assert-DrivePathShape([string]$Path) {
    if ($Path -notmatch '^[A-Za-z]:[\\/]' -or $Path.Contains(';') -or $Path.Substring(2).Contains(':')) {
        throw "Use an absolute local drive path (e.g. C:\Qt\6.8.3\msvc2022_64): $Path"
    }
}
function Resolve-LocalPath([string]$Path, [bool]$Directory) {
    # Avoid UNC, mapped network drives and reparse points; inspect parents
    # before descendants. No PATH-wide search or running a discovered helper.
    Assert-DrivePathShape $Path
    $full = [IO.Path]::GetFullPath($Path)
    $drive = New-Object IO.DriveInfo($full.Substring(0, 3))
    if ($drive.DriveType -notin @([IO.DriveType]::Fixed, [IO.DriveType]::Removable)) {
        throw "A local fixed/removable drive is required: $full"
    }
    $current = $drive.RootDirectory.FullName
    foreach ($part in ($full.Substring(3) -split '[\\/]')) {
        if (!$part) { continue }
        $current = Join-Path $current $part
        $item = Get-Item -LiteralPath $current -Force -ErrorAction Stop
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Links/junctions are not accepted: $current"
        }
    }
    $type = if ($Directory) { 'Container' } else { 'Leaf' }
    if (!(Test-Path -LiteralPath $full -PathType $type)) { throw "Missing required $type at: $full" }
    return $full
}
function Assert-ExeOnlyFolder([string]$Root) {
    # Application-directory DLLs take precedence over PATH. Do not mix
    # different distributions, app-local DLLs, or app-local plugin trees.
    foreach ($item in (Get-ChildItem -LiteralPath $Root -Force)) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Unexpected link in artifact: $($item.Name)" }
        if ($item.PSIsContainer -and $item.Name -ne 'examples') {
            throw "Unexpected directory '$($item.Name)'. Extract the EXE-only ZIP to a new folder."
        }
        if (!$item.PSIsContainer -and ($item.Extension -in @('.dll', '.ocx') -or $item.Name -in @('qt.conf', 'qt6.conf'))) {
            throw "Unexpected runtime file '$($item.Name)'. Use a fresh EXE-only folder; do not mix Qt runtimes."
        }
    }
    $examples = Join-Path $Root 'examples'
    if (Test-Path -LiteralPath $examples -PathType Container) {
        foreach ($item in (Get-ChildItem -LiteralPath $examples -Force)) {
            if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.Extension -ne '.dbc') {
                throw "Unexpected file in examples: $($item.Name). Use a fresh EXE-only folder."
            }
        }
    }
}
function Get-KitFiles([string]$Prefix, [bool]$NeedDeploy, [bool]$NeedSmoke) {
    # The .lib/CMake files identify an installed MSVC development kit, not MinGW.
    $files = @('lib/cmake/Qt6/Qt6Config.cmake', 'lib/Qt6Core.lib', 'lib/Qt6SerialPort.lib', 'lib/Qt6Network.lib')
    $files += $QtDlls | ForEach-Object { Join-Path 'bin' $_ }
    $files += @('plugins/platforms/qwindows.dll','plugins/tls/qschannelbackend.dll')
    if ($NeedDeploy) { $files += 'bin/windeployqt.exe' }
    if ($NeedSmoke) { $files += 'plugins/platforms/qoffscreen.dll' }
    return $files | ForEach-Object { Join-Path $Prefix $_ }
}
function Assert-MatchingKit([string]$Prefix, [bool]$NeedDeploy, [bool]$NeedSmoke) {
    $errors = @()
    foreach ($file in (Get-KitFiles $Prefix $NeedDeploy $NeedSmoke)) {
        try {
            $null = Resolve-LocalPath $file $false
            if ([IO.Path]::GetExtension($file) -in @('.dll', '.exe')) { Assert-X64Pe $file }
        } catch { $errors += "$file : $($_.Exception.Message)" }
    }
    if ($errors.Count) { throw ("Required Qt kit files missing or invalid:`n" + ($errors -join "`n") + "`nInstall Qt $RequiredQtVersion MSVC 2022 64-bit and Qt Serial Port: $QtDownload") }
    foreach ($dll in $QtDlls) {
        $file = Join-Path (Join-Path $Prefix 'bin') $dll
        $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($file)
        $version = "$($info.FileMajorPart).$($info.FileMinorPart).$($info.FileBuildPart)"
        if ($version -ne $RequiredQtVersion) {
            throw "$dll is version $version; expected $RequiredQtVersion. Select the matching MSVC 2022 x64 kit."
        }
    }
}
function Resolve-DeployTarget([string]$Destination, [string]$ArtifactRoot, [string]$Prefix) {
    Assert-DrivePathShape $Destination
    if ($Destination -match '[*?\[\]<>|"]' -or ($Destination -split '[\\/]') -match '[ .]$') {
        throw 'Use an ordinary, unambiguous new folder name (no wildcards or trailing periods/spaces).'
    }
    $full = [IO.Path]::GetFullPath($Destination).TrimEnd('\', '/')
    if ($full.Length -le 2) { throw 'Deployment destination must be a new folder, not a drive root.' }
    $protectedRoots = @($ArtifactRoot, $Prefix,
        [Environment]::GetFolderPath([Environment+SpecialFolder]::Windows),
        [Environment]::GetFolderPath([Environment+SpecialFolder]::ProgramFiles),
        [Environment]::GetFolderPath([Environment+SpecialFolder]::ProgramFilesX86))
    foreach ($protected in ($protectedRoots | Where-Object { $_ })) {
        $base = $protected.TrimEnd('\', '/')
        if ($full.Equals($base, [StringComparison]::OrdinalIgnoreCase) -or
            $full.StartsWith($base + '\', [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Deploy to a new user directory outside the artifact, Qt kit and system directories.'
        }
    }
    $null = Resolve-LocalPath ([IO.Path]::GetDirectoryName($full)) $true
    if (Test-Path -LiteralPath $full) { throw "Deployment directory already exists; nothing was overwritten: $full" }
    return $full
}
function New-LocalProcess([string]$Executable, [string]$Directory, [string]$Bin,
                          [string]$Plugins, [string]$Arguments = '', [switch]$Smoke) {
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.FileName = $Executable
    $info.WorkingDirectory = $Directory
    $info.Arguments = $Arguments
    $info.UseShellExecute = $false
    foreach ($key in @($info.EnvironmentVariables.Keys)) {
        if ($key -match '^(QT_|QTDIR$|QML)') { $info.EnvironmentVariables.Remove($key) }
    }
    $system = [Environment]::SystemDirectory
    $windows = [Environment]::GetFolderPath([Environment+SpecialFolder]::Windows)
    # Child environment only; no inherited PATH/other Qt plugin locations.
    $info.EnvironmentVariables['PATH'] = (@($Bin, $system, $windows) | Where-Object { $_ }) -join ';'
    $info.EnvironmentVariables['QT_PLUGIN_PATH'] = $Plugins
    $info.EnvironmentVariables['QT_QPA_PLATFORM_PLUGIN_PATH'] = Join-Path $Plugins 'platforms'
    if ($Smoke) {
        $info.EnvironmentVariables['QT_QPA_PLATFORM'] = 'offscreen'
        $info.EnvironmentVariables['QT_QPA_FONTDIR'] = Join-Path $windows 'Fonts'
    } else { $info.EnvironmentVariables['QT_QPA_PLATFORM'] = 'windows' }
    return $info
}
function Wait-LocalProcess([Diagnostics.ProcessStartInfo]$Info, [int]$WaitMs, [bool]$MustFinish) {
    $process = [Diagnostics.Process]::Start($Info)
    try {
        if (!$process.WaitForExit($WaitMs)) {
            if ($MustFinish) {
                $process.Kill() # Only the chosen local deploy tool or isolated smoke process.
                throw "Timed out waiting for $($Info.FileName); output (if any) was left untouched."
            }
            Write-Host "CanDesk started (PID $($process.Id))."
            return
        }
        if ($process.ExitCode -ne 0) {
            $hex = [BitConverter]::ToUInt32([BitConverter]::GetBytes([int]$process.ExitCode), 0).ToString('X8')
            throw "$($Info.FileName) exited with $($process.ExitCode) (0x$hex). Check Qt/Windows platform plugin and current x64 VC++ v14 Redistributable: $MsvcDownload"
        }
    } finally { $process.Dispose() }
}
function Invoke-CanDeskLauncher {
    if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT -or ![Environment]::Is64BitProcess -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
        throw 'This artifact launcher requires Windows x64 and a 64-bit x64 PowerShell process.'
    }
    if (@($CheckOnly, $OfflineSmoke, [bool]$DeployTo).Where({ $_ }).Count -gt 1) {
        throw 'Choose one of -CheckOnly, -OfflineSmoke or -DeployTo.'
    }
    $root = Resolve-LocalPath $PSScriptRoot $true
    Assert-ExeOnlyFolder $root
    $exe = Resolve-LocalPath (Join-Path $root 'CanDesk.exe') $false
    Assert-X64Pe $exe
    if (!$QtPrefix) {
        if ($env:CANDESK_QT_PREFIX) { $QtPrefix = $env:CANDESK_QT_PREFIX }
        elseif ($env:RADARDESK_QT_PREFIX) { $QtPrefix = $env:RADARDESK_QT_PREFIX }
        else {
            $QtPrefix = "$([Environment]::SystemDirectory.Substring(0,2))\Qt\$RequiredQtVersion\msvc2022_64"
            if ($PromptIfMissing) {
                try { $null = Resolve-LocalPath $QtPrefix $true }
                catch { $QtPrefix = Read-Host "Enter your Qt $RequiredQtVersion MSVC 2022 x64 kit's absolute folder" }
            }
        }
    }
    try { $prefix = Resolve-LocalPath $QtPrefix $true }
    catch { throw "Matching Qt kit not found/invalid: $($_.Exception.Message). Use -QtPrefix 'D:\Qt\$RequiredQtVersion\msvc2022_64' (example) or install it from $QtDownload" }
    Assert-MatchingKit $prefix ([bool]$DeployTo) ([bool]$OfflineSmoke)
    $system = [Environment]::SystemDirectory
    $missing = @($MsvcDlls | ForEach-Object { Join-Path $system $_ } | Where-Object { !(Test-Path -LiteralPath $_ -PathType Leaf) })
    if ($missing.Count) {
        throw ("Missing Microsoft x64 VC++ runtime: " + ($missing -join ', ') + ". Install the official current x64 Visual C++ v14 Redistributable: $MsvcDownload")
    }
    foreach ($dll in $MsvcDlls) { Assert-X64Pe (Join-Path $system $dll) }
    Write-Host "CanDesk: $exe"
    Write-Host "Qt $RequiredQtVersion MSVC x64: $prefix"
    Write-Host 'Known Qt/VC++ requirements present (not a full transitive dependency check).'
    if ($CheckOnly) { return }
    $bin = Join-Path $prefix 'bin'
    $plugins = Join-Path $prefix 'plugins'
    if ($DeployTo) {
        $destination = Resolve-DeployTarget $DeployTo $root $prefix
        $null = New-Item -Path $destination -ItemType Directory -ErrorAction Stop
        try {
            $copy = Join-Path $destination 'CanDesk.exe'
            [IO.File]::Copy($exe, $copy, $false)
            foreach ($file in @('LICENSE','THIRD_PARTY_NOTICES.md','BUILD-INFO.txt','WINDOWS-LAUNCH.md','zlgcan License.txt')) {
                $source = Join-Path $root $file
                if (Test-Path -LiteralPath $source -PathType Leaf) {
                    [IO.File]::Copy($source, (Join-Path $destination $file), $false)
                }
            }
            $tool = Join-Path $bin 'windeployqt.exe'
            $arguments = '--release --no-compiler-runtime --no-translations --include-plugins qschannelbackend "' + $copy + '"'
            $info = New-LocalProcess $tool $destination $bin $plugins $arguments
            Wait-LocalProcess $info 180000 $true
            foreach ($dll in $QtDlls) { Assert-X64Pe (Join-Path $destination $dll) }
            Assert-X64Pe (Join-Path $destination 'platforms\qwindows.dll')
            Assert-X64Pe (Join-Path $destination 'tls\qschannelbackend.dll')
            $unexpected = @(Get-ChildItem -LiteralPath $destination -Recurse -File |
                Where-Object { $_.Name -match '^(msvcp140|vcruntime140|concrt140|vccorlib140|vc_redist|ucrtbase)' })
            if ($unexpected.Count) { throw "Unexpected compiler runtime in deployment: $($unexpected.Name -join ', ')" }
            Write-Host "Local deployment ready: $copy"
            Write-Host 'Run the new EXE directly. Microsoft VC++ runtime still required. Personal local copy only; do not redistribute without checking licenses/source obligations.'
        } catch {
            throw "Deployment failed; new directory left for inspection, no previous version deleted. $($_.Exception.Message)"
        }
        return
    }
    if ($OfflineSmoke) {
        $info = New-LocalProcess $exe $root $bin $plugins '--workspace-smoke --window-size 1366x768' -Smoke
        Wait-LocalProcess $info 90000 $true
        Write-Host 'Native offline workspace smoke passed.'
    } else {
        $info = New-LocalProcess $exe $root $bin $plugins
        Wait-LocalProcess $info 4000 $false
    }
}

# Dot-sourcing exposes helpers for tests only. Normal launch never persists
# environment settings, fetches packages, installs software or opens hardware.
if ($MyInvocation.InvocationName -ne '.') {
    $ErrorActionPreference = 'Stop'
    Invoke-CanDeskLauncher
}
