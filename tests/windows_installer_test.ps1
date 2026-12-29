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
$desktop = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::DesktopDirectory)) "RadarDesk $version.lnk"
if ((Test-Path -LiteralPath $desktop) -or (Test-Path -LiteralPath $installed) -or (Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $shortcut) -or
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

# WScript.Shell exposes legacy ANSI shortcut accessors on some Windows builds.
# Read the actual .lnk via the explicit Unicode IShellLinkW interface and
# IPersistFile.Load. Also launch the file through the native Windows shell to
# prove that Explorer's actual launch path works, not only that bytes exist.
Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;
public static class RDWideShortcut {
    [ComImport,Guid("00021401-0000-0000-C000-000000000046")]
    class ShellLink { }
    [ComImport,Guid("000214F9-0000-0000-C000-000000000046"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellLinkW {
        [PreserveSig] int GetPath([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder path,int capacity,IntPtr findData,uint flags);
        [PreserveSig] int GetIDList(out IntPtr list);
        [PreserveSig] int SetIDList(IntPtr list);
        [PreserveSig] int GetDescription([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder text,int capacity);
        [PreserveSig] int SetDescription([MarshalAs(UnmanagedType.LPWStr)] string text);
        [PreserveSig] int GetWorkingDirectory([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder path,int capacity);
    }
    public sealed class Evidence {
        public string TargetPath { get; set; }
        public string WorkingDirectory { get; set; }
    }
    public static Evidence Read(string path) {
        object instance=new ShellLink();
        try {
            ((IPersistFile)instance).Load(path,0); // STGM_READ
            var link=(IShellLinkW)instance;
            var target=new StringBuilder(32768); var dir=new StringBuilder(32768);
            int targetHr=link.GetPath(target,target.Capacity,IntPtr.Zero,0);
            int dirHr=link.GetWorkingDirectory(dir,dir.Capacity);
            if (targetHr!=0 || dirHr!=0 || target.Length==0 || dir.Length==0)
                throw new InvalidOperationException("IShellLinkW failed: target HRESULT="+targetHr+" working directory HRESULT="+dirHr);
            return new Evidence { TargetPath=target.ToString(), WorkingDirectory=dir.ToString() };
        } finally { Marshal.FinalReleaseComObject(instance); }
    }
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]
    struct SHELLEXECUTEINFO {
        public uint cbSize,fMask;
        public IntPtr hwnd;
        [MarshalAs(UnmanagedType.LPWStr)] public string lpVerb,lpFile,lpParameters,lpDirectory;
        public int nShow;
        public IntPtr hInstApp,lpIDList;
        [MarshalAs(UnmanagedType.LPWStr)] public string lpClass;
        public IntPtr hkeyClass;
        public uint dwHotKey;
        public IntPtr hIconOrMonitor,hProcess;
    }
    [DllImport("shell32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    [return:MarshalAs(UnmanagedType.Bool)]
    static extern bool ShellExecuteExW(ref SHELLEXECUTEINFO info);
    [DllImport("kernel32.dll",SetLastError=true)]
    static extern uint GetProcessId(IntPtr handle);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    public static int Open(string path) {
        var info=new SHELLEXECUTEINFO();
        info.cbSize=(uint)Marshal.SizeOf(typeof(SHELLEXECUTEINFO));
        info.fMask=0x40|0x400; // SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI
        info.lpVerb="open"; info.lpFile=path; info.nShow=1;
        if (!ShellExecuteExW(ref info)) throw new Win32Exception(Marshal.GetLastWin32Error());
        if (info.hProcess==IntPtr.Zero) throw new InvalidOperationException("Shell open returned no process handle");
        try {
            uint id=GetProcessId(info.hProcess);
            if (id==0) throw new Win32Exception(Marshal.GetLastWin32Error());
            return (int)id;
        } finally { CloseHandle(info.hProcess); }
    }
}
'@
function Test-ShellLinkLaunch([string]$Link,[string]$ExpectedExe,[string]$Label) {
    # Hosted runner only: no hardware, no real configured projects, and no
    # previously running RadarDesk process. Open the .lnk exactly as Explorer
    # would, with no caller-provided executable target or working directory.
    if (@(Get-Process -Name RadarDesk -ErrorAction SilentlyContinue).Count) { throw "Unexpected pre-existing RadarDesk process: $Label" }
    $evidence=[RDWideShortcut]::Read($Link)
    if ($evidence.TargetPath -ine $ExpectedExe -or $evidence.WorkingDirectory -ine [IO.Path]::GetDirectoryName($ExpectedExe)) {
        throw "Cannot launch mismatched shortcut: target=[$($evidence.TargetPath)] workingDirectory=[$($evidence.WorkingDirectory)]"
    }
    $linkPid=[RDWideShortcut]::Open($Link)
    $process=Get-Process -Id $linkPid -ErrorAction Stop
    $actualPath=''
    try {
        $ready=$false
        for ($i=0; $i -lt 150 -and !$process.HasExited; $i++) {
            $process.Refresh()
            $actualPath=$process.MainModule.FileName
            if ($actualPath -and $actualPath -ine $ExpectedExe) { throw "Shell launched $actualPath, expected $ExpectedExe" }
            if ($actualPath -and $process.MainWindowHandle -ne [IntPtr]::Zero) { $ready=$true; break }
            Start-Sleep -Milliseconds 150
        }
        if (!$ready) { throw "Shell link did not open real RadarDesk window: $Label (PID $linkPid, exe=[$actualPath])" }
        Write-Host "PASS: $Label opened actual RadarDesk through Windows Shell, pid=$linkPid exe=[$actualPath] workingDirectory=[$($evidence.WorkingDirectory)]"
    } finally {
        # Only close our own exact disposable RadarDesk fixture, never a
        # pre-existing process. This is test cleanup, not installer behavior.
        if (!$process.HasExited -and $actualPath -ieq $ExpectedExe) {
            $null=$process.CloseMainWindow()
            if (!$process.WaitForExit(3000)) { $process.Kill(); $null=$process.WaitForExit(5000) }
        }
        $process.Dispose()
    }
}

function Run-Setup([string]$Exe,[string]$Label,[int]$ExpectedExit,[string]$Arguments = '/S') {
    # Explicit silent switch ONLY for hosted automation; interactive default
    # installer continues to require the user to initiate installation.
    Write-Host "Setup probe: label=$Label; arguments=[$Arguments]; expectedExit=$ExpectedExit"
    $proc = Start-Probe $Exe $Arguments $Label $false
    try {
        if (!$proc.WaitForExit(120000)) { throw "Installer probe timed out: $Label" }
        if ($proc.ExitCode -ne $ExpectedExit) {
            if (Test-Path -LiteralPath $reg) { Write-Host ("Observed registered install location: " + (Get-ItemProperty -LiteralPath $reg).InstallLocation) }
            throw "Installer probe $Label exit $($proc.ExitCode), expected $ExpectedExit"
        }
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

function Test-InstalledZlgRuntime([string]$Label) {
    # This is a file-only preflight, never DLL load, device enumeration,
    # opening, starting or sending. Only run for an approved bundled runtime.
    if (@(Get-ChildItem -LiteralPath $Package -Filter 'zlgcan.dll' -File -Recurse).Count) {
        $result = Run-App '--zlg-package-check' $Label 30000
        if (($result.Out + "`n" + $result.Err) -notmatch 'RADARDESK ZLG PACKAGE PASS') {
            throw "Installed ZLG package check failed at $Label."
        }
        Write-Host "PASS: $Label - packaged ZLG runtime without hardware access."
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

# Simulate preferences left by an older installed version *before* installing
# this version. These are the actual app's Qt native-format user keys, not
# only a sentinel written after the installer has already completed.
$uiPrefs='HKCU:\Software\RadarDesk\RadarDesk\ui'
foreach ($key in @('HKCU:\Software\RadarDesk','HKCU:\Software\RadarDesk\RadarDesk',$uiPrefs)) {
    if (!(Test-Path -LiteralPath $key)) { $null=New-Item -Path $key }
}
$oldPrefs=Get-ItemProperty -LiteralPath $uiPrefs
if ($oldPrefs.PSObject.Properties.Name -contains 'fontPt' -or $oldPrefs.PSObject.Properties.Name -contains 'appearance') {
    throw 'Upgrade preference fixture already exists; refusing to replace existing app settings.'
}
try {
    $null=New-ItemProperty -LiteralPath $uiPrefs -Name 'fontPt' -PropertyType DWord -Value 11
    $null=New-ItemProperty -LiteralPath $uiPrefs -Name 'appearance' -PropertyType String -Value 'light'
    Run-Setup $setup 'fresh-install' 0
    if ((Get-ItemPropertyValue -LiteralPath $uiPrefs -Name 'fontPt') -ne 11 -or
        (Get-ItemPropertyValue -LiteralPath $uiPrefs -Name 'appearance') -cne 'light') {
        throw 'New version installer changed existing user font or appearance preference.'
    }
    Write-Host 'PASS: existing version-independent native Qt font and appearance settings survived installation.'
} finally {
    Remove-ItemProperty -LiteralPath $uiPrefs -Name 'fontPt','appearance' -ErrorAction SilentlyContinue
}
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
$link = [RDWideShortcut]::Read($shortcut)
if ($link.TargetPath -ine (Join-Path $installed 'RadarDesk.exe') -or $link.WorkingDirectory -ine $installed) {
    throw 'Start menu shortcut target or working directory mismatch.'
}
if (!(Test-Path -LiteralPath $desktop -PathType Leaf) -or
    [RDWideShortcut]::Read($desktop).TargetPath -ine (Join-Path $installed 'RadarDesk.exe') -or
    [RDWideShortcut]::Read($desktop).WorkingDirectory -ine $installed) {
    throw 'Default desktop shortcut target or working directory mismatch.'
}
Write-Host 'PASS: default path, exact payload, per-user registration, and version-specific Start menu and desktop shortcuts.'

Run-Setup $setup 'same-version-rejection' 3
foreach ($name in $owned) {
    if ((Get-PortableHash (Join-Path $Package $name)) -cne (Get-PortableHash (Join-Path $installed $name))) {
        throw 'Same-version refusal changed installed bytes.'
    }
}
$versionResult = Run-App '--version' 'installed-version' 30000
if ($versionResult.Out -cne "RadarDesk $version") { throw "Installed version mismatch: $($versionResult.Out)" }
Test-InstalledZlgRuntime 'default-zlg-runtime'
# Real version-isolated install, not the packaged staging tree. Preserve the
# optional vendor runtime file across separate process starts and uninstall.
$installedState = Join-Path $installed 'kerneldlls/devices_property/candtu.ini'
$installedStateHash = ''
if (Test-Path -LiteralPath (Join-Path $Package 'zlgcan.dll') -PathType Leaf) {
    if (Test-Path -LiteralPath $installedState) { throw 'Installer unexpectedly contains local candtu.ini state.' }
    $bytes = [Text.Encoding]::ASCII.GetBytes("[CAN0]`r`nFltCNT=0`r`n[CAN1]`r`nFltCNT=0`r`n")
    [IO.File]::WriteAllBytes($installedState,$bytes)
    $installedStateHash = Get-PortableHash $installedState
    Test-InstalledZlgRuntime 'default-zlg-existing-state'
    Test-InstalledZlgRuntime 'default-zlg-state-relaunch'
    if ((Get-PortableHash $installedState) -cne $installedStateHash) { throw 'Installed probes changed candtu.ini.' }
    Write-Host 'PASS: installed executable accepts the existing runtime INI across separate launches, byte-for-byte unchanged.'
}
$tls = Run-App '--update-tls-check' 'installed-tls' 30000
Assert-PortableTlsEvidence ($tls.Out + "`n" + $tls.Err) $installed
$smoke = Run-App '--workspace-smoke --window-size 1366x768 --theme light' 'installed-smoke' 120000
$smokeText = $smoke.Out + "`n" + $smoke.Err
Write-Host $smokeText
if ($smokeText -notmatch 'DEVICE WORKSPACE checks 63 ALL PASS' -or $smokeText -notmatch 'apply safe UART draft offline') {
    throw 'Installed native offline workspace failed.'
}
if ($installedStateHash -and (Get-PortableHash $installedState) -cne $installedStateHash) {
    throw 'Installed software smoke modified the existing runtime INI.'
}
Write-Host 'PASS: direct installed qwindows version and native offline workspace, no development kit.'


# Investigate the exact shortcut bytes separately from target resolution,
# including Windows Installer's native hash in the same signed-DWORD format
# as the NSIS System plug-in. These probes never write or resolve a link.
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class RDInstallerHashProbe {
    sealed class HeldLink : IDisposable {
        readonly System.IO.FileStream held;
        readonly System.Threading.Timer timer;
        public HeldLink(string path,int ms) {
            held=System.IO.File.Open(path,System.IO.FileMode.Open,System.IO.FileAccess.Read,System.IO.FileShare.Read);
            timer=new System.Threading.Timer(_=>held.Dispose(),null,ms,System.Threading.Timeout.Infinite);
        }
        public void Dispose() { timer.Dispose(); held.Dispose(); }
    }
    public static IDisposable HoldDeleteFor(string path,int milliseconds) { return new HeldLink(path,milliseconds); }

    [StructLayout(LayoutKind.Sequential)]
    struct HashInfo { public uint Size; public int W1,W2,W3,W4; }
    [DllImport("msi.dll", CharSet=CharSet.Unicode)]
    static extern uint MsiGetFileHashW(string path, uint flags, ref HashInfo h);
    public static string Get(string path) {
        HashInfo h=new HashInfo(); h.Size=(uint)Marshal.SizeOf(typeof(HashInfo));
        uint result=MsiGetFileHashW(path,0,ref h);
        return result!=0 ? "ERROR:"+result : h.W1+":"+h.W2+":"+h.W3+":"+h.W4;
    }
}
'@
function Show-ShortcutState([string]$Label, $Entry) {
    foreach ($item in @(@{Path=$shortcut; Field='StartShortcut'}, @{Path=$desktop; Field='DesktopShortcut'})) {
        $p=$item.Path
        $exists=Test-Path -LiteralPath $p -PathType Leaf
        $expectedPath=$Entry.($item.Field+'Path')
        $expectedHash=$Entry.($item.Field+'Hash')
        $hash=if ($exists) {[RDInstallerHashProbe]::Get($p)} else {'missing'}
        $sha=if ($exists) {(Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash} else {'missing'}
        Write-Host "Shortcut $Label $($item.Field): exists=$exists registeredPathMatches=$($expectedPath -ieq $p) expectedHash=$expectedHash measuredHash=$hash sha256=$sha"
        $dir=[IO.Path]::GetDirectoryName($p)
        while (![string]::IsNullOrEmpty($dir)) {
            try {
                $ancestor=Get-Item -LiteralPath $dir -Force
                Write-Host "  Ancestor [$dir]: name=[$($ancestor.Name)] attrs=$($ancestor.Attributes)"
                if (($ancestor.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { break }
            } catch { Write-Host "  Ancestor lookup [$dir] failed: $($_.Exception.Message)" }
            $dir=[IO.Path]::GetDirectoryName($dir)
        }
    }
}
$shortcutEvidence=Get-ItemProperty -LiteralPath $reg
Show-ShortcutState 'before-default-uninstall' $shortcutEvidence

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
    # Exercise the actual bounded retry: an ordinary reader can momentarily
    # hold our desktop link without sharing deletion. Release it independently
    # so we never terminate Explorer or force removal of locked files.
    $heldDesktop = [RDInstallerHashProbe]::HoldDeleteFor($desktop,1800)
    try {
        Run-Setup (Join-Path $installed 'Uninstall.exe') 'uninstall' 0
        Start-Sleep -Milliseconds 1900
    } finally { $heldDesktop.Dispose() }
    $deadline=[DateTime]::UtcNow.AddSeconds(60)
    while ([DateTime]::UtcNow -lt $deadline -and ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $marker) -or (Test-Path -LiteralPath (Join-Path $installed 'Uninstall.exe')))) {
        Start-Sleep -Milliseconds 500
    }
    foreach ($name in $owned + @('NSIS-LICENSE.txt','Uninstall.exe','installed.marker')) {
        if (Test-Path -LiteralPath (Join-Path $installed $name)) {
            if (Test-Path -LiteralPath $reg) {
                $failure=(Get-ItemProperty -LiteralPath $reg).ShortcutCleanupFailure
                Write-Host "Retained uninstall registration; shortcut diagnostic: $failure"
            }
            throw "Owned file was not removed: $name"
        }
    }
    $state = [ordered]@{
        RegistryAbsent = !(Test-Path -LiteralPath $reg)
        StartShortcutAbsent = !(Test-Path -LiteralPath $shortcut)
        DesktopShortcutAbsent = !(Test-Path -LiteralPath $desktop)
        UnknownPreserved = (Test-Path -LiteralPath $unknownFile -PathType Leaf) -and [IO.File]::ReadAllText($unknownFile) -ceq 'synthetic user project'
        RuntimeStatePreserved = (!$installedStateHash) -or ((Test-Path -LiteralPath $installedState -PathType Leaf) -and (Get-PortableHash $installedState) -ceq $installedStateHash)
        PreviousPreserved = (Test-Path -LiteralPath $previousFile -PathType Leaf) -and [IO.File]::ReadAllText($previousFile) -ceq 'synthetic old version'
        SettingsPreserved = (Get-ItemPropertyValue -LiteralPath $settings -Name $settingName -ErrorAction SilentlyContinue) -ceq 'must remain'
    }
    Write-Host ("Default uninstall checks: " + ($state | ConvertTo-Json -Compress))
    if (Test-Path -LiteralPath $reg) {
        Write-Host ("Shortcut cleanup diagnostic: " + (Get-ItemProperty -LiteralPath $reg).ShortcutCleanupFailure)
    }
    Show-ShortcutState 'after-default-uninstall' $shortcutEvidence
    if ($state.Values -contains $false) {
        throw 'Uninstall did not preserve unknown files, previous version and settings or left registration.'
    }
    Write-Host 'PASS: uninstalled only owned files and own registration; unknown files, previous version and preferences preserved.'
} finally {
    # Remove only synthetic fixture data created by this test.
    Remove-ItemProperty -LiteralPath $settings -Name $settingName -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $unknownFile,$previousFile -ErrorAction SilentlyContinue
    if ($installedStateHash) {
        # Runtime data is not an installer-owned file. Remove our synthetic
        # fixture only now, after proving the real uninstaller preserved it.
        if (Test-Path -LiteralPath $installedState -PathType Leaf) { [IO.File]::Delete($installedState) }
        foreach ($part in @('kerneldlls/devices_property','kerneldlls')) {
            $folder = Join-Path $installed $part
            if ((Test-Path -LiteralPath $folder -PathType Container) -and !(Get-ChildItem -LiteralPath $folder -Force)) {
                [IO.Directory]::Delete($folder,$false)
            }
        }
    }
    if ((Test-Path -LiteralPath $previous) -and !(Get-ChildItem -LiteralPath $previous -Force)) { Remove-Item -LiteralPath $previous }
    if ((Test-Path -LiteralPath $installed) -and !(Get-ChildItem -LiteralPath $installed -Force)) { Remove-Item -LiteralPath $installed }
}

# /D= is the base directory and MUST be the last raw argument. Spaces
# (including spaces in the fixture path) are supported without quotes.
$customRoot = Join-Path $Scratch 'My Apps 自选路径'
$custom = Join-Path (Join-Path $customRoot 'RadarDesk') $version
$customExe = Join-Path $custom 'RadarDesk.exe'
$customUninst = Join-Path $custom 'Uninstall.exe'
$customMarker = Join-Path $custom 'installed.marker'
$null = New-Item -Path $customRoot -ItemType Directory
$sibling = Join-Path $customRoot 'notes from owner.txt'
[IO.File]::WriteAllText($sibling,'preserve sibling')

foreach ($pair in @(
    @{ Label='reject-root'; Base=[IO.Path]::GetPathRoot($customRoot) },
    @{ Label='reject-system'; Base=(Join-Path $env:windir 'RadarDesk installer test') },
    @{ Label='reject-empty-base'; Base='' },
    @{ Label='reject-drive-relative'; Base=([IO.Path]::GetPathRoot($customRoot).TrimEnd('\') + 'relative') },
    @{ Label='reject-noncanonical'; Base=($customRoot + '\..\another') },
    @{ Label='reject-unc'; Base='\\localhost\RadarDeskProbeShare\apps' }
)) {
    Run-Setup $setup $pair.Label 3 ('/S /D=' + $pair.Base)
    if ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $installed) -or (Test-Path -LiteralPath $shortcut) -or (Test-Path -LiteralPath $desktop)) {
        throw "Illegal destination $($pair.Label) wrote to the default or registered locations."
    }
}
$occupiedRoot = Join-Path $Scratch 'occupied'
$occupied = Join-Path (Join-Path $occupiedRoot 'RadarDesk') $version
$null = New-Item -Path $occupied -ItemType Directory -Force
$occupiedFile = Join-Path $occupied 'keep.txt'
[IO.File]::WriteAllText($occupiedFile,'existing data')
Run-Setup $setup 'reject-occupied' 3 ('/S /D=' + $occupiedRoot)
if ([IO.File]::ReadAllText($occupiedFile) -cne 'existing data') { throw 'Occupied path changed.' }
$junction = Join-Path $Scratch 'redirected path'
$null = New-Item -ItemType Junction -Path $junction -Target $customRoot
Run-Setup $setup 'reject-junction' 3 ('/S /D=' + (Join-Path $junction 'apps'))
if ((Test-Path -LiteralPath (Join-Path $customRoot 'apps')) -or (Test-Path -LiteralPath $reg)) {
    throw 'Refused path created files/registration.'
}
# An unrelated .lnk collision must not be overwritten on fresh install.
[IO.File]::WriteAllText($desktop,'unrelated fixture')
Run-Setup $setup 'reject-occupied-desktop' 3 ('/S /D=' + $customRoot)
if ([IO.File]::ReadAllText($desktop) -cne 'unrelated fixture' -or (Test-Path -LiteralPath $custom)) {
    throw 'Existing desktop item was altered.'
}
# Explicit opt-out never touches an existing link. Both registration and
# the independent Start menu shortcut use the exact custom version folder.
Run-Setup $setup 'custom-install-no-desktop' 0 ('/S /NODESKTOP /D=' + $customRoot)
$customEntry=Get-ItemProperty -LiteralPath $reg
$customLink=[RDWideShortcut]::Read($shortcut)
$customState=[ordered]@{
    InstallLocationMatches = $customEntry.InstallLocation -ieq $custom
    TargetMatches = $customLink.TargetPath -ieq $customExe
    WorkingDirectoryMatches = $customLink.WorkingDirectory -ieq $custom
    MarkerExists = Test-Path -LiteralPath $customMarker -PathType Leaf
    DesktopFixturePreserved = (Test-Path -LiteralPath $desktop -PathType Leaf) -and [IO.File]::ReadAllText($desktop) -ceq 'unrelated fixture'
    DesktopUnregistered = [string]::IsNullOrEmpty($customEntry.DesktopShortcutHash) -and [string]::IsNullOrEmpty($customEntry.DesktopShortcutPath)
}
Write-Host ("Custom install checks: " + ($customState | ConvertTo-Json -Compress))
Write-Host "Custom install expected=[$custom] registry=[$($customEntry.InstallLocation)]"
Write-Host "Custom shortcut expected=[$customExe] target=[$($customLink.TargetPath)] workingDirectory=[$($customLink.WorkingDirectory)]"
Write-Host "Custom marker=[$customMarker] desktop fixture exists=$(Test-Path -LiteralPath $desktop -PathType Leaf)"
if ($customState.Values -contains $false) {
    throw 'Custom install registration, shortcut, marker or desktop opt-out mismatch.'
}
Run-Setup $setup 'custom-repeat' 3 ('/S /D=' + (Join-Path $Scratch 'alt root'))
$installed = $custom
if ((Run-App '--version' 'custom-version' 30000).Out -cne "RadarDesk $version") { throw 'Custom executable did not launch.' }
Test-InstalledZlgRuntime 'custom-zlg-runtime'
Test-ShellLinkLaunch $shortcut $customExe 'custom Unicode Start menu shortcut'
$directUninst = Join-Path $Scratch 'uninstall-guard.exe'
Copy-Item -LiteralPath $customUninst -Destination $directUninst
# _?= disables temp re-exec, so guard refusals yield the true process code.
$directArgs = '/S _?=' + $custom
try {
    Set-ItemProperty -LiteralPath $reg -Name InstallLocation -Value $occupied
    Run-Setup $directUninst 'refuse-wrong-registration' 5 $directArgs
    if (!(Test-Path -LiteralPath $customExe)) { throw 'Mismatched registry removed files.' }
} finally {
    Set-ItemProperty -LiteralPath $reg -Name InstallLocation -Value $custom
}
try {
    [IO.File]::WriteAllText($customMarker,'unrelated')
    Run-Setup $directUninst 'refuse-wrong-marker' 5 $directArgs
    if (!(Test-Path -LiteralPath $customExe)) { throw 'Mismatched marker removed files.' }
} finally {
    [IO.File]::WriteAllText($customMarker,"RadarDesk windows-x64 installed`n",[Text.UTF8Encoding]::new($false))
}
# A user-edited shortcut is no longer owned. Leave it, the opted-out
# desktop link, and unrelated files in the selected base untouched.
[IO.File]::WriteAllText($shortcut,'user replaced the link')
Run-Setup $customUninst 'custom-uninstall' 0
$deadline=[DateTime]::UtcNow.AddSeconds(60)
while ([DateTime]::UtcNow -lt $deadline -and (Test-Path -LiteralPath $reg)) { Start-Sleep -Milliseconds 250 }
if ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $customExe) -or
    [IO.File]::ReadAllText($shortcut) -cne 'user replaced the link' -or
    [IO.File]::ReadAllText($desktop) -cne 'unrelated fixture' -or
    [IO.File]::ReadAllText($sibling) -cne 'preserve sibling') { throw 'Custom uninstall or shortcut ownership failed.' }
Remove-Item -LiteralPath $desktop,$shortcut
Write-Host 'PASS: paths with spaces/Unicode, custom app launch, independent registry/marker guards, no-clobber shortcuts, opt-out and safe uninstall.'


# Exercise the actual non-silent wizard. This harness enumerates only this
# fixture process's child controls. It never sends global keys or clicks.
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
public static class RDSetupFixture {
  delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32")] static extern bool EnumWindows(EnumProc fn, IntPtr p);
  [DllImport("user32")] static extern bool EnumChildWindows(IntPtr root, EnumProc fn, IntPtr p);
  [DllImport("user32",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h,StringBuilder s,int n);
  [DllImport("user32")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32")] static extern bool IsWindowEnabled(IntPtr h);
  [DllImport("user32")] static extern int GetDlgCtrlID(IntPtr h);
  [DllImport("user32")] static extern IntPtr GetParent(IntPtr h);
  [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
  [DllImport("user32",EntryPoint="SendMessageTimeoutW",CharSet=CharSet.Unicode)] static extern IntPtr Read(IntPtr h,uint m,IntPtr w,StringBuilder s,uint f,uint ms,out IntPtr result);
  [DllImport("user32",EntryPoint="SendMessageTimeoutW",CharSet=CharSet.Unicode)] static extern IntPtr Write(IntPtr h,uint m,IntPtr w,string s,uint f,uint ms,out IntPtr result);
  [DllImport("user32",EntryPoint="SendMessageTimeoutW")] static extern IntPtr Query(IntPtr h,uint m,IntPtr w,IntPtr p,uint f,uint ms,out IntPtr result);
  [DllImport("user32",EntryPoint="PostMessageW")] static extern bool Post(IntPtr h,uint m,IntPtr w,IntPtr p);
  static List<IntPtr> Controls(Process process) {
    var windows=new List<IntPtr>(); var pid=(uint)process.Id;
    EnumWindows(delegate(IntPtr root,IntPtr _) {
      uint id; GetWindowThreadProcessId(root,out id);
      if(id!=pid || !IsWindowVisible(root)) return true;
      windows.Add(root);
      EnumChildWindows(root,delegate(IntPtr h,IntPtr ignored) {
        GetWindowThreadProcessId(h,out id);
        if(id==pid && IsWindowVisible(h)) windows.Add(h);
        return true;
      },IntPtr.Zero);
      return true;
    },IntPtr.Zero);
    return windows;
  }
  static string ClassName(IntPtr h) {
    var sb=new StringBuilder(128); GetClassName(h,sb,sb.Capacity); return sb.ToString();
  }
  static string Label(IntPtr h) {
    var sb=new StringBuilder(2048); IntPtr result;
    if(Read(h,0x000d,(IntPtr)sb.Capacity,sb,2,250,out result)==IntPtr.Zero) return "";
    return sb.ToString();
  }
  public static IntPtr Find(Process process,string cls,string pattern) {
    foreach(var h in Controls(process)) {
      if(!IsWindowEnabled(h) || !String.Equals(ClassName(h),cls,StringComparison.OrdinalIgnoreCase)) continue;
      if(Regex.IsMatch(Label(h).Replace("&","").Trim(),pattern,RegexOptions.IgnoreCase)) return h;
    }
    return IntPtr.Zero;
  }
  public static string Snapshot(Process process) {
    var output=new StringBuilder();
    if(process.HasExited) return "process exited: "+process.ExitCode;
    foreach(var h in Controls(process)) {
      string cls=ClassName(h);
      if(!String.Equals(cls,"Button",StringComparison.OrdinalIgnoreCase) &&
         !String.Equals(cls,"Static",StringComparison.OrdinalIgnoreCase) &&
         !String.Equals(cls,"Edit",StringComparison.OrdinalIgnoreCase) &&
         !String.Equals(cls,"#32770",StringComparison.OrdinalIgnoreCase)) continue;
      string label=Label(h).Replace("\r"," ").Replace("\n"," ");
      if(label.Length>400) label=label.Substring(0,400)+"...";
      output.AppendLine("HWND=0x"+h.ToInt64().ToString("X")+" ID="+GetDlgCtrlID(h)+" class="+cls+" enabled="+IsWindowEnabled(h)+" label=["+label+"]");
    }
    return output.Length==0?"no visible fixture controls":output.ToString();
  }
  public static void Click(Process process,IntPtr h) {
    // BM_CLICK can silently fail when a real dialog isn't active (for
    // example, a hosted CI desktop). Deliver the actual enabled button's
    // standard WM_COMMAND / BN_CLICKED notification to its own parent,
    // with its real control ID and HWND. No global input or other process.
    uint pid=(uint)process.Id, childPid, parentPid;
    IntPtr parent=GetParent(h);
    if(h==IntPtr.Zero || parent==IntPtr.Zero ||
       GetWindowThreadProcessId(h,out childPid)==0 || childPid!=pid ||
       GetWindowThreadProcessId(parent,out parentPid)==0 || parentPid!=pid ||
       !IsWindowVisible(h) || !IsWindowEnabled(h) || !IsWindowEnabled(parent) ||
       !String.Equals(ClassName(h),"Button",StringComparison.OrdinalIgnoreCase))
       throw new InvalidOperationException("Wizard button is not an enabled control owned by the fixture");
    int id=GetDlgCtrlID(h);
    if(id<=0 || id>65535) throw new InvalidOperationException("Wizard button has unexpected control ID "+id);
    // WM_COMMAND wParam: LOWORD=id, HIWORD=BN_CLICKED (zero).
    if(!Post(parent,0x0111,(IntPtr)id,h)) throw new InvalidOperationException("Wizard BN_CLICKED notification failed");
  }
  public static void Edit(IntPtr h,string path) {
    IntPtr result;
    if (Write(h,0x000c,IntPtr.Zero,path,2,2000,out result)==IntPtr.Zero || result==IntPtr.Zero) throw new Exception("Wizard edit failed");
  }
  public static string Text(IntPtr h) { return Label(h); }
  public static void SetChecked(IntPtr h,bool checkedValue) {
    IntPtr result;
    if (Query(h,0x00f1,(IntPtr)(checkedValue?1:0),IntPtr.Zero,2,2000,out result)==IntPtr.Zero ||
        Checked(h)!=checkedValue) throw new Exception("Wizard checkbox selection failed");
  }
  public static bool Checked(IntPtr h) {
    IntPtr result;
    return Query(h,0x00f0,IntPtr.Zero,IntPtr.Zero,2,2000,out result)!=IntPtr.Zero && result==(IntPtr)1;
  }
}
'@
function Get-WizardControl($Process,[string]$Class,[string]$Pattern,[int]$Seconds=30) {
    $limit=[DateTime]::UtcNow.AddSeconds($Seconds)
    do {
        if ($Process.HasExited) { throw "Wizard exited before $Class/$Pattern ($($Process.ExitCode))." }
        $handle=[RDSetupFixture]::Find($Process,$Class,$Pattern)
        if ($handle -ne [IntPtr]::Zero) { return $handle }
        Start-Sleep -Milliseconds 150
    } while ([DateTime]::UtcNow -lt $limit)
    Write-Host ("Wizard snapshot on timeout:`n" + [RDSetupFixture]::Snapshot($Process))
    throw "Wizard did not show $Class/$Pattern."
}
$uiRoot = Join-Path $Scratch 'Chosen In Wizard 自选目录'
$uiInstall = Join-Path (Join-Path $uiRoot 'RadarDesk') $version
$wizard = Start-Probe $setup '' 'interactive-wizard' $false
try {
    [RDSetupFixture]::Click($wizard,(Get-WizardControl $wizard 'Button' '(?i)Next|下一步'))
    [RDSetupFixture]::Click($wizard,(Get-WizardControl $wizard 'Button' '(?i)I Agree|我同意|同意|接受'))
    $box = Get-WizardControl $wizard 'Button' '(?i)desktop shortcut|桌面快捷方式'
    if (![RDSetupFixture]::Checked($box)) {
        throw 'Desktop shortcut was not checked by default in the real wizard.'
    }
    $edit = Get-WizardControl $wizard 'Edit' '.*'
    [RDSetupFixture]::Edit($edit,$uiRoot)
    $null = Get-WizardControl $wizard 'Static' ([regex]::Escape($uiInstall))
    $installButton=Get-WizardControl $wizard 'Button' '(?i)^(Install|安装|Next\s*>?|下一步.*)$'
    Write-Host "Wizard selected custom path [$uiInstall]. Visible controls before Install:"
    Write-Host ([RDSetupFixture]::Snapshot($wizard))
    [RDSetupFixture]::Click($wizard,$installButton)
    $transitionLimit=[DateTime]::UtcNow.AddSeconds(10)
    while (!$wizard.HasExited -and [DateTime]::UtcNow -lt $transitionLimit -and
        [RDSetupFixture]::Find($wizard,'Button','(?i)desktop shortcut|桌面快捷方式') -ne [IntPtr]::Zero -and
        !(Test-Path -LiteralPath (Join-Path $uiInstall 'installed.marker'))) {
        Start-Sleep -Milliseconds 150
    }
    if (!$wizard.HasExited -and [RDSetupFixture]::Find($wizard,'Button','(?i)desktop shortcut|桌面快捷方式') -ne [IntPtr]::Zero -and
        !(Test-Path -LiteralPath (Join-Path $uiInstall 'installed.marker'))) {
        Write-Host ("Wizard remained on directory page after actual BN_CLICKED notification:`n" + [RDSetupFixture]::Snapshot($wizard))
        throw 'Wizard did not advance from installation options.'
    }
    # First verify that installation actually committed to the UI-selected
    # version folder. A button labelled Next is not proof of completion.
    $limit=[DateTime]::UtcNow.AddSeconds(60)
    $committed=$false
    while ([DateTime]::UtcNow -lt $limit) {
        if ((Test-Path -LiteralPath $reg) -and (Test-Path -LiteralPath (Join-Path $uiInstall 'installed.marker') -PathType Leaf)) {
            $location=(Get-ItemProperty -LiteralPath $reg).InstallLocation
            if ($location -ine $uiInstall) { throw "Wizard registered wrong folder [$location]." }
            if ([IO.File]::ReadAllText((Join-Path $uiInstall 'installed.marker')) -cne "RadarDesk windows-x64 installed`n") {
                throw 'Wizard wrote wrong install marker.'
            }
            $committed=$true
            break
        }
        if ($wizard.HasExited) { break }
        Start-Sleep -Milliseconds 200
    }
    if (!$committed) {
        Write-Host ("Wizard failed to commit selected install folder. Visible controls:`n" + [RDSetupFixture]::Snapshot($wizard))
        throw 'Wizard did not actually install to the chosen directory.'
    }
    Write-Host ("Wizard committed expected install folder. Visible controls:`n" + [RDSetupFixture]::Snapshot($wizard))
    # NSIS may use a completion page, or a final Next/Close button on the
    # install details page. Only after the real commit can we follow one of
    # those verified non-cancel actions. Legitimate auto-close is accepted.
    $limit=[DateTime]::UtcNow.AddSeconds(30)
    $completionClicks=0
    $lastCompletionState=''
    while (!$wizard.HasExited -and [DateTime]::UtcNow -lt $limit) {
        $finish=[RDSetupFixture]::Find($wizard,'Button','(?i)^(Finish|Close|完成|关闭)(\s*[>）)]*)?$')
        $next=[RDSetupFixture]::Find($wizard,'Button','(?i)^(Next\s*>?|下一步.*)$')
        $action=if ($finish -ne [IntPtr]::Zero) {$finish} else {$next}
        if ($action -ne [IntPtr]::Zero) {
            $state=[RDSetupFixture]::Snapshot($wizard)
            $signature="$action|$state"
            if ($signature -ceq $lastCompletionState) { Start-Sleep -Milliseconds 150; continue }
            $lastCompletionState=$signature
            $completionClicks++
            if ($completionClicks -gt 4) { break }
            Write-Host ("Wizard completion action HWND=" + $action + " state:`n" + $state)
            [RDSetupFixture]::Click($wizard,$action)
            Start-Sleep -Milliseconds 600
        } else { Start-Sleep -Milliseconds 150 }
    }
    if (!$wizard.HasExited -or $wizard.ExitCode -ne 0) {
        Write-Host ("Wizard completion failure, observed state:`n" + [RDSetupFixture]::Snapshot($wizard))
        throw 'Wizard did not finish successfully.'
    }
} finally {
    if (!$wizard.HasExited) { $wizard.Kill(); $null = $wizard.WaitForExit(5000) }
    $wizard.Dispose()
}
$target = Join-Path $uiInstall 'RadarDesk.exe'
if ((Get-ItemPropertyValue -LiteralPath $reg -Name OptionsPreferenceSchema) -ne 1 -or
    (Get-ItemPropertyValue -LiteralPath $reg -Name DesktopShortcutPreference) -ne 1 -or
    (Get-ItemPropertyValue -LiteralPath $reg -Name InstallLocation) -ine $uiInstall -or
    [RDWideShortcut]::Read($desktop).TargetPath -ine $target -or
    [RDWideShortcut]::Read($desktop).WorkingDirectory -ine $uiInstall -or
    [RDWideShortcut]::Read($shortcut).TargetPath -ine $target -or
    [RDWideShortcut]::Read($shortcut).WorkingDirectory -ine $uiInstall) {
    throw 'Interactive directory choice, shortcut target or working directory did not match installed version.'
}
Test-ShellLinkLaunch $desktop $target 'interactive Unicode desktop shortcut'
Test-ShellLinkLaunch $shortcut $target 'interactive Unicode Start menu shortcut'
Run-Setup (Join-Path $uiInstall 'Uninstall.exe') 'interactive-cleanup' 0
$deadline=[DateTime]::UtcNow.AddSeconds(60)
while ([DateTime]::UtcNow -lt $deadline -and (Test-Path -LiteralPath $reg)) { Start-Sleep -Milliseconds 250 }
if ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $desktop) -or (Test-Path -LiteralPath $shortcut)) {
    throw 'Interactive install did not remove its own version shortcuts or registration.'
}
Write-Host 'PASS: non-silent wizard changed directory, showed final path, defaulted desktop shortcut on and installed both valid links.'

# The next fixture is compiled on this disposable runner from the production
# installer recipe, with an older version identity and a minimal set of
# known, already-verified payload files. It is not an official old release
# or an authenticity test. It creates real old HKCU registration, a real
# marker, PE files and a Start menu link. Nothing is fetched or executed from
# a registry-supplied command, and no app/driver is launched by these probes.
$priorNumeric = [version]($version -replace '-preview$','')
if ($priorNumeric.Build -gt 0) {
    $priorNumeric = '{0}.{1}.{2}' -f $priorNumeric.Major,$priorNumeric.Minor,($priorNumeric.Build-1)
} elseif ($priorNumeric.Minor -gt 0) {
    $priorNumeric = '{0}.{1}.65535' -f $priorNumeric.Major,($priorNumeric.Minor-1)
} elseif ($priorNumeric.Major -gt 0) {
    $priorNumeric = '{0}.65535.65535' -f ($priorNumeric.Major-1)
} else { throw 'No older canonical fixture version exists.' }
$priorVersion="$priorNumeric-preview"
$regRoot='HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall'
$priorReg=Join-Path $regRoot "RadarDesk-$priorVersion"
$priorBase=Join-Path $Scratch 'Previous Choice 旧安装目录'
$priorInstall=Join-Path (Join-Path $priorBase 'RadarDesk') $priorVersion
$priorNew=Join-Path (Join-Path $priorBase 'RadarDesk') $version
$priorStart=Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::Programs)) "RadarDesk/RadarDesk $priorVersion.lnk"
$priorDesktop=Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::DesktopDirectory)) "RadarDesk $priorVersion.lnk"
$fixtureBuild=Join-Path $Scratch 'prior-setup-source-fixture'
if (@($priorReg,$priorBase,$priorStart,$priorDesktop,$fixtureBuild | Where-Object { Test-Path -LiteralPath $_ }).Count) {
    throw 'Previous-version test requires fresh fixture paths and registration.'
}
$null=New-Item -ItemType Directory -Path $fixtureBuild
$fixtureInstall=Join-Path $fixtureBuild 'install.nsh'
$fixtureRemove=Join-Path $fixtureBuild 'remove.nsh'
$fixtureCheck=Join-Path $fixtureBuild 'check.nsh'
$fixtureSetup=Join-Path $fixtureBuild 'PriorFixture.exe'
$sourceLines=[Collections.Generic.List[string]]::new()
$deleteLines=[Collections.Generic.List[string]]::new()
# Match the production generator for the root-only fixture. Both helpers
# participate in the real install/uninstall path; /WX must stay enabled.
$sourceLines.Add('  Push "$INSTDIR"')
$sourceLines.Add('  Call CheckOrdinaryParent')
$sourceLines.Add('  SetOutPath "$INSTDIR"')
foreach ($name in @('RadarDesk.exe','SHA256SUMS.txt')) {
    $source=Join-Path $Package $name
    if ($source -match '["\r\n]') { throw 'Unsafe local fixture payload path.' }
    $sourceLines.Add('  ClearErrors')
    $sourceLines.Add('  File "' + $source.Replace('$','$$') + '"')
    $sourceLines.Add('  IfErrors payload_failed')
    $deleteLines.Add('  ClearErrors')
    $deleteLines.Add('  Delete "$INSTDIR\' + $name + '"')
    $deleteLines.Add('  IfErrors uninstall_failed')
}
$utf8=[Text.UTF8Encoding]::new($true)
[IO.File]::WriteAllLines($fixtureInstall,$sourceLines,$utf8)
[IO.File]::WriteAllLines($fixtureRemove,$deleteLines,$utf8)
[IO.File]::WriteAllLines($fixtureCheck,[string[]]@('  Push "$INSTDIR"','  Call un.CheckOrdinaryParent'),$utf8)
# PowerShell needs braces around the environment name containing parentheses.
$compiler=Join-Path ${env:ProgramFiles(x86)} 'NSIS/makensis.exe'
if (!(Test-Path -LiteralPath $compiler -PathType Leaf) -or
    ((& $compiler /VERSION | Out-String).Trim() -notmatch '^v?3\.10(?:\b|$)')) {
    throw 'Real previous-version fixture requires the same official runner compiler.'
}
& $compiler /V3 /WX /INPUTCHARSET UTF8 '/DMAX_BASE_CHARS=180' "/DPRODUCT_VERSION=$priorVersion" "/DPRODUCT_VERSION_NUM=$priorNumeric" "/DSETUP_FILE=$fixtureSetup" '/DESTIMATED_KIB=4096' "/DINSTALL_INCLUDE=$fixtureInstall" "/DUNINSTALL_INCLUDE=$fixtureRemove" "/DUNINSTALL_CHECK_INCLUDE=$fixtureCheck" "/DPORTABLE_NOTICE=$(Join-Path $Package 'PORTABLE-THIRD-PARTY-NOTICES.md')" (Join-Path $repo 'installer/RadarDesk.nsi')
if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $fixtureSetup -PathType Leaf)) { throw 'Previous fixture compilation failed.' }
Run-Setup $fixtureSetup 'prior-real-setup' 0 ('/S /NODESKTOP /D=' + $priorBase)
$oldEntry=Get-ItemProperty -LiteralPath $priorReg
if ($oldEntry.InstallLocation -ine $priorInstall -or $oldEntry.DisplayVersion -cne $priorVersion -or
    $oldEntry.OptionsPreferenceSchema -ne 1 -or $oldEntry.DesktopShortcutPreference -ne 0 -or
    (Get-Item -LiteralPath $priorReg).GetValueKind('DesktopShortcutPreference') -ne [Microsoft.Win32.RegistryValueKind]::DWord -or
    !(Test-Path -LiteralPath $priorStart -PathType Leaf) -or (Test-Path -LiteralPath $priorDesktop)) {
    throw 'Actual previous fixture did not write expected per-version registration or desktop choice.'
}
$priorFiles=@{}
foreach ($name in @('RadarDesk.exe','SHA256SUMS.txt','Uninstall.exe','installed.marker')) {
    $priorFiles[$name]=Get-PortableHash (Join-Path $priorInstall $name)
}
$priorStartHash=Get-PortableHash $priorStart
$priorProject=Join-Path $priorBase 'preserve-project-fixture.txt'
[IO.File]::WriteAllText($priorProject,'synthetic project must stay unchanged')
$priorFields=@('DisplayName','DisplayVersion','Publisher','InstallLocation','DisplayIcon','UninstallString','NoModify','NoRepair','StartShortcutPath','StartShortcutHash','OptionsPreferenceSchema','DesktopShortcutPreference')
$priorSnapshot=@{}
foreach ($name in $priorFields) { $priorSnapshot[$name]=Get-ItemPropertyValue -LiteralPath $priorReg -Name $name }
function Assert-PriorPreserved {
    foreach ($name in $priorFiles.Keys) {
        if ((Get-PortableHash (Join-Path $priorInstall $name)) -cne $priorFiles[$name]) { throw "Old fixture changed: $name" }
    }
    foreach ($name in $priorFields) {
        if ((Get-ItemPropertyValue -LiteralPath $priorReg -Name $name) -cne $priorSnapshot[$name]) { throw "Old registration changed: $name" }
    }
    if ((Get-PortableHash $priorStart) -cne $priorStartHash -or (Test-Path -LiteralPath $priorDesktop) -or
        [IO.File]::ReadAllText($priorProject) -cne 'synthetic project must stay unchanged') {
        throw 'Old shortcut or project fixture was changed.'
    }
}
function Set-PriorLocation([string]$Loc) {
    Set-ItemProperty -LiteralPath $priorReg -Name InstallLocation -Value $Loc
    Set-ItemProperty -LiteralPath $priorReg -Name DisplayIcon -Value ($Loc+'\RadarDesk.exe')
    Set-ItemProperty -LiteralPath $priorReg -Name UninstallString -Value ('"'+$Loc+'\Uninstall.exe"')
}
function Open-PreferenceWizard([string]$Label,[string]$ExpectedBase,[bool]$ExpectedDesktop,[string]$ExpectedSource='',[bool]$Unknown=$false,[string]$SetupArgs='', [bool]$Commit=$false) {
    $target=Join-Path (Join-Path $ExpectedBase 'RadarDesk') $version
    $beforeTarget=Test-Path -LiteralPath $target
    $beforeShortcut=Test-Path -LiteralPath $shortcut
    $beforeDesktop=Test-Path -LiteralPath $desktop
    $p=Start-Probe $setup $SetupArgs "preference-$Label" $false
    try {
        [RDSetupFixture]::Click($p,(Get-WizardControl $p 'Button' '(?i)Next|下一步'))
        [RDSetupFixture]::Click($p,(Get-WizardControl $p 'Button' '(?i)I Agree|我同意|同意|接受'))
        $box=Get-WizardControl $p 'Button' '(?i)desktop shortcut|桌面快捷方式'
        $edit=Get-WizardControl $p 'Edit' '.*'
        $actual=[RDSetupFixture]::Text($edit)
        if ($actual -ine $ExpectedBase -or [RDSetupFixture]::Checked($box) -ne $ExpectedDesktop) {
            Write-Host ([RDSetupFixture]::Snapshot($p))
            throw "Wizard $Label defaults base=[$actual], desktop=$([RDSetupFixture]::Checked($box)); expected [$ExpectedBase], $ExpectedDesktop."
        }
        $null=Get-WizardControl $p 'Static' ([regex]::Escape($target))
        $snapshot=[RDSetupFixture]::Snapshot($p)
        if ($ExpectedSource) {
            $sourcePattern='(?i)(Suggested folder from|参考).*'+[regex]::Escape($ExpectedSource)
            $null=Get-WizardControl $p 'Static' $sourcePattern
            $snapshot=[RDSetupFixture]::Snapshot($p)
            if (($snapshot -match '(?i)not recorded|未记录') -ne $Unknown) { throw "Wizard $Label did not explain desktop-choice confidence." }
        } elseif ($snapshot -match '(?i)Suggested folder from|参考.*安装目录') { throw "Wizard $Label claimed unverified preferences." }
        Write-Host "PASS: actual wizard $Label defaults [$ExpectedBase], desktop=$ExpectedDesktop, source=[$ExpectedSource]."
        if (!$Commit) {
            [RDSetupFixture]::Click($p,(Get-WizardControl $p 'Button' '(?i)^(Cancel|取消)$'))
            if (!$p.WaitForExit(650)) {
                [RDSetupFixture]::Click($p,(Get-WizardControl $p 'Button' '(?i)^(Yes|是|确定)(\s*\(Y\))?$'))
            }
            if (!$p.WaitForExit(10000)) { throw "Wizard $Label did not cancel." }
            if ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $target) -ne $beforeTarget -or
                (Test-Path -LiteralPath $shortcut) -ne $beforeShortcut -or (Test-Path -LiteralPath $desktop) -ne $beforeDesktop) {
                throw "Cancelled wizard $Label wrote a version folder, shortcut or registration."
            }
            return
        }
        # Exercise both editable defaults before accepting the original
        # values. Never silently accept the previous path or desktop state.
        $other=Join-Path $Scratch 'Alternative Editable 修改选择'
        [RDSetupFixture]::Edit($edit,$other)
        $null=Get-WizardControl $p 'Static' ([regex]::Escape((Join-Path (Join-Path $other 'RadarDesk') $version)))
        [RDSetupFixture]::SetChecked($box,!$ExpectedDesktop)
        if ([RDSetupFixture]::Checked($box) -eq $ExpectedDesktop) { throw 'Desktop inherited value could not be changed.' }
        [RDSetupFixture]::Edit($edit,$ExpectedBase)
        $null=Get-WizardControl $p 'Static' ([regex]::Escape($target))
        [RDSetupFixture]::SetChecked($box,$ExpectedDesktop)
        [RDSetupFixture]::Click($p,(Get-WizardControl $p 'Button' '(?i)^(Install|安装|Next\s*>?|下一步.*)$'))
        $deadline=[DateTime]::UtcNow.AddSeconds(90)
        do {
            $committed=(Test-Path -LiteralPath $reg) -and (Test-Path -LiteralPath (Join-Path $target 'installed.marker') -PathType Leaf)
            if ($committed -or $p.HasExited) { break }
            Start-Sleep -Milliseconds 200
        } while ([DateTime]::UtcNow -lt $deadline)
        if (!$committed -or (Get-ItemPropertyValue -LiteralPath $reg -Name InstallLocation) -ine $target) {
            Write-Host ([RDSetupFixture]::Snapshot($p))
            throw 'Inherited editable wizard did not commit its explicitly confirmed new version folder.'
        }
        $deadline=[DateTime]::UtcNow.AddSeconds(30)
        $last=''
        $actions=0
        while (!$p.HasExited -and [DateTime]::UtcNow -lt $deadline) {
            $action=[RDSetupFixture]::Find($p,'Button','(?i)^(Finish|Close|完成|关闭|Next\s*>?|下一步.*)$')
            if ($action -ne [IntPtr]::Zero) {
                $state="$action|$([RDSetupFixture]::Snapshot($p))"
                if ($state -ceq $last) { Start-Sleep -Milliseconds 180; continue }
                $last=$state
                if (++$actions -gt 4) { break }
                [RDSetupFixture]::Click($p,$action)
                Start-Sleep -Milliseconds 600
            } else { Start-Sleep -Milliseconds 150 }
        }
        if (!$p.HasExited -or $p.ExitCode -ne 0) {
            Write-Host ([RDSetupFixture]::Snapshot($p))
            throw 'Inherited wizard did not finish normally.'
        }
    } finally {
        if (!$p.HasExited) { $p.Kill(); $null=$p.WaitForExit(5000) }
        $p.Dispose()
    }
}

$freshBase=Split-Path $base -Parent
# Legacy registrations lack an explicit desktop-choice field: do not infer
# opt-out from a missing desktop shortcut.
Remove-ItemProperty -LiteralPath $priorReg -Name 'OptionsPreferenceSchema','DesktopShortcutPreference'
try {
    Open-PreferenceWizard 'legacy-no-desktop-field' $priorBase $true $priorVersion $true
} finally {
    $null=New-ItemProperty -LiteralPath $priorReg -Name OptionsPreferenceSchema -PropertyType DWord -Value 1
    $null=New-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference -PropertyType DWord -Value 0
}
Open-PreferenceWizard 'known-opt-out' $priorBase $false $priorVersion
# Wrong-type or out-of-domain preferences don't establish a user choice.
Remove-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference
try {
    $null=New-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference -PropertyType String -Value '0'
    Open-PreferenceWizard 'wrong-pref-type' $priorBase $true $priorVersion $true
    Remove-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference
    $null=New-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference -PropertyType DWord -Value 2
    Open-PreferenceWizard 'wrong-pref-value' $priorBase $true $priorVersion $true
} finally {
    Remove-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference -ErrorAction SilentlyContinue
    $null=New-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference -PropertyType DWord -Value 0
}
# Explicit CLI selection always wins, and quiet installs never inherit.
$explicit=Join-Path $Scratch 'Explicit command directory'
Open-PreferenceWizard 'explicit-base' $explicit $true '' $false ('/D='+$explicit)
try {
    Set-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference -Value 1
    Open-PreferenceWizard 'known-opt-in' $priorBase $true $priorVersion
    Open-PreferenceWizard 'explicit-opt-out' $priorBase $false $priorVersion $false '/NODESKTOP'
} finally { Set-ItemProperty -LiteralPath $priorReg -Name DesktopShortcutPreference -Value 0 }
# A missing required registration field, inconsistent command string, wrong
# text type, absent local folder, or network-looking path must fall back.
Remove-ItemProperty -LiteralPath $priorReg -Name DisplayName
try {
    Open-PreferenceWizard 'missing-registration-field' $freshBase $true
} finally {
    $null=New-ItemProperty -LiteralPath $priorReg -Name DisplayName -PropertyType String -Value $priorSnapshot.DisplayName
}
try {
    Set-ItemProperty -LiteralPath $priorReg -Name UninstallString -Value '"C:\NotARealFixture\never-execute.exe" /unexpected'
    Open-PreferenceWizard 'untrusted-command' $freshBase $true
} finally { Set-ItemProperty -LiteralPath $priorReg -Name UninstallString -Value $priorSnapshot.UninstallString }
Remove-ItemProperty -LiteralPath $priorReg -Name InstallLocation
try {
    $null=New-ItemProperty -LiteralPath $priorReg -Name InstallLocation -PropertyType ExpandString -Value $priorInstall
    Open-PreferenceWizard 'untrusted-expand-string' $freshBase $true
} finally {
    Remove-ItemProperty -LiteralPath $priorReg -Name InstallLocation
    $null=New-ItemProperty -LiteralPath $priorReg -Name InstallLocation -PropertyType String -Value $priorInstall
}
try {
    Set-PriorLocation (Join-Path (Join-Path (Join-Path $Scratch 'Never existed') 'RadarDesk') $priorVersion)
    Open-PreferenceWizard 'stale-folder' $freshBase $true
    Set-PriorLocation ("\\localhost\RadarDeskProbeShare\RadarDesk\$priorVersion")
    Open-PreferenceWizard 'network-path' $freshBase $true
    $inheritedJunction=Join-Path $Scratch 'prior-junction'
    $null=New-Item -ItemType Junction -Path $inheritedJunction -Target $priorBase
    Set-PriorLocation (Join-Path (Join-Path $inheritedJunction 'RadarDesk') $priorVersion)
    Open-PreferenceWizard 'reparse-ancestor' $freshBase $true
} finally { Set-PriorLocation $priorInstall }
# Wrong marker, missing PE and occupied destination are distinct refusals.
$priorMarker=Join-Path $priorInstall 'installed.marker'
$markerBytes=[IO.File]::ReadAllBytes($priorMarker)
try {
    [IO.File]::WriteAllText($priorMarker,'not a RadarDesk installation')
    Open-PreferenceWizard 'wrong-marker' $freshBase $true
} finally { [IO.File]::WriteAllBytes($priorMarker,$markerBytes) }
$oldExe=Join-Path $priorInstall 'RadarDesk.exe'
$heldExe=Join-Path $fixtureBuild 'temporarily-held.exe'
[IO.File]::Move($oldExe,$heldExe)
try {
    Open-PreferenceWizard 'missing-old-exe' $freshBase $true
} finally { [IO.File]::Move($heldExe,$oldExe) }
$null=New-Item -ItemType Directory -Path $priorNew
$occupiedPrior=Join-Path $priorNew 'old-canary.txt'
[IO.File]::WriteAllText($occupiedPrior,'occupied new target')
try {
    Open-PreferenceWizard 'occupied-new-target' $freshBase $true
    if ([IO.File]::ReadAllText($occupiedPrior) -cne 'occupied new target') { throw 'Occupied destination changed.' }
} finally {
    Remove-Item -LiteralPath $occupiedPrior
    [IO.Directory]::Delete($priorNew,$false)
}
# Structural attack fixtures: known local PE/marker bytes, but independently
# crafted metadata. This deliberately does not claim old binary authenticity.
# All malformed/future names must be rejected even if their folders exist.
function New-StructuralPreferenceFixture([string]$Ver,[string]$Name) {
    $key=Join-Path $regRoot "RadarDesk-$Ver"
    $folder=Join-Path $Scratch $Name
    $loc=Join-Path (Join-Path $folder 'RadarDesk') $Ver
    if (Test-Path -LiteralPath $key) { throw "Unexpected structural-key collision: $key" }
    $null=New-Item -ItemType Directory -Path $loc -Force
    foreach ($name in $priorFiles.Keys) { [IO.File]::Copy((Join-Path $priorInstall $name),(Join-Path $loc $name),$false) }
    $null=New-Item -Path $key
    $values=@{
        DisplayName="RadarDesk $Ver"; DisplayVersion=$Ver; Publisher='RadarDesk contributors';
        InstallLocation=$loc; DisplayIcon=($loc+'\RadarDesk.exe'); UninstallString=('"'+$loc+'\Uninstall.exe"')
    }
    foreach ($name in $values.Keys) { $null=New-ItemProperty -LiteralPath $key -Name $name -PropertyType String -Value $values[$name] }
    foreach ($name in @('NoModify','NoRepair','OptionsPreferenceSchema','DesktopShortcutPreference')) {
        $null=New-ItemProperty -LiteralPath $key -Name $name -PropertyType DWord -Value 1
    }
    return @{ Key=$key; Base=$folder; Location=$loc; Version=$Ver }
}
$vObj=[version]($version -replace '-preview$','')
if ($vObj.Build -gt 1) {
    $lowerVer='{0}.{1}.{2}-preview' -f $vObj.Major,$vObj.Minor,($vObj.Build-2)
    $lower=New-StructuralPreferenceFixture $lowerVer 'Older valid structural fixture'
    try {
        Open-PreferenceWizard 'highest-valid-older' $priorBase $false $priorVersion
        Remove-ItemProperty -LiteralPath $priorReg -Name DisplayName
        try {
            Open-PreferenceWizard 'fallback-to-lower-valid' $lower.Base $true $lower.Version
        } finally { $null=New-ItemProperty -LiteralPath $priorReg -Name DisplayName -PropertyType String -Value $priorSnapshot.DisplayName }
        foreach ($name in $priorFiles.Keys) {
            if ((Get-PortableHash (Join-Path $lower.Location $name)) -cne $priorFiles[$name]) { throw 'Lower version fixture changed.' }
        }
    } finally { Remove-Item -LiteralPath $lower.Key }
}
$badFixtures=[Collections.Generic.List[object]]::new()
try {
    $badFixtures.Add((New-StructuralPreferenceFixture '0.01.1-preview' 'Noncanonical leading-zero key'))
    $badFixtures.Add((New-StructuralPreferenceFixture '0.0.65536-preview' 'Out-of-range key'))
    $badFixtures.Add((New-StructuralPreferenceFixture '65535.65535.65535-preview' 'Future key'))
    Remove-ItemProperty -LiteralPath $priorReg -Name DisplayName
    try {
        Open-PreferenceWizard 'malformed-and-future-keys' $freshBase $true
    } finally { $null=New-ItemProperty -LiteralPath $priorReg -Name DisplayName -PropertyType String -Value $priorSnapshot.DisplayName }
} finally { foreach ($item in $badFixtures) { Remove-Item -LiteralPath $item.Key } }

# Too many plausible older version names must not yield an incomplete
# arbitrary suggestion. All fixture keys are verified absent before creation.
$many=[Collections.Generic.List[string]]::new()
try {
    foreach ($n in 1..65) {
        $key=Join-Path $regRoot "RadarDesk-0.0.$n-preview"
        if (Test-Path -LiteralPath $key) { throw "Registry bound fixture collision: $key" }
        $null=New-Item -Path $key
        $many.Add($key)
    }
    Open-PreferenceWizard 'registry-candidate-bound' $freshBase $true
} finally { foreach ($key in $many) { Remove-Item -LiteralPath $key } }
Assert-PriorPreserved
# Deployment /S uses its original default path even with a good prior version.
# $installed is rebound to the earlier custom-install launch fixture.
# Derive this deployment's expected location from the immutable default base.
$silentDefault=Join-Path $base $version
Run-Setup $setup 'silent-with-valid-prior' 0
$silentEntry=Get-ItemProperty -LiteralPath $reg
if ($silentEntry.InstallLocation -ine $silentDefault -or
    $silentEntry.PSObject.Properties.Name -contains 'OptionsPreferenceSchema' -or
    $silentEntry.PSObject.Properties.Name -contains 'DesktopShortcutPreference' -or
    !(Test-Path -LiteralPath (Join-Path $silentDefault 'installed.marker') -PathType Leaf) -or
    (Test-Path -LiteralPath $priorNew)) {
    throw "Silent install mismatch: actual [$($silentEntry.InstallLocation)], expected [$silentDefault], prior target [$priorNew]."
}
Run-Setup (Join-Path $silentDefault 'Uninstall.exe') 'silent-prior-cleanup' 0
$deadline=[DateTime]::UtcNow.AddSeconds(45)
while ((Test-Path -LiteralPath $reg) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 250 }
if ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $shortcut) -or (Test-Path -LiteralPath $desktop)) { throw 'Silent fixture did not clean its own registration and links.' }
Assert-PriorPreserved
# Actual new-version installation from visible options, explicitly confirmed.
Open-PreferenceWizard 'commit-inherited' $priorBase $false $priorVersion $false '' $true
$nextEntry=Get-ItemProperty -LiteralPath $reg
if ($nextEntry.InstallLocation -ine $priorNew -or
    $nextEntry.OptionsPreferenceSchema -ne 1 -or $nextEntry.DesktopShortcutPreference -ne 0 -or
    (Get-Item -LiteralPath $reg).GetValueKind('DesktopShortcutPreference') -ne [Microsoft.Win32.RegistryValueKind]::DWord -or
    (Test-Path -LiteralPath $desktop) -or
    [RDWideShortcut]::Read($shortcut).TargetPath -ine (Join-Path $priorNew 'RadarDesk.exe')) {
    throw 'Actual inherited installation did not preserve editable path/desktop selection.'
}
Assert-PortableFileSet $priorNew ($owned + @('NSIS-LICENSE.txt','Uninstall.exe','installed.marker'))
Assert-PriorPreserved
Run-Setup (Join-Path $priorNew 'Uninstall.exe') 'new-version-separate-cleanup' 0
$deadline=[DateTime]::UtcNow.AddSeconds(45)
while ((Test-Path -LiteralPath $reg) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 250 }
if ((Test-Path -LiteralPath $reg) -or (Test-Path -LiteralPath $shortcut) -or (Test-Path -LiteralPath $desktop)) { throw 'New version cleanup affected its own registry/links.' }
Assert-PriorPreserved
Write-Host 'PASS: actual prior setup, legacy/typed desktop preferences, Unicode editable inherited folder, malformed/absent/network/reparse/occupied/bounded registry fallback, CLI priority; new version install/uninstall preserved old files, old registration, old shortcut and project.'
# Explicitly clean only the synthetic prior fixture, after preservation proof.
Run-Setup (Join-Path $priorInstall 'Uninstall.exe') 'prior-fixture-only-cleanup' 0
$deadline=[DateTime]::UtcNow.AddSeconds(45)
while ((Test-Path -LiteralPath $priorReg) -and [DateTime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 250 }
if ((Test-Path -LiteralPath $priorReg) -or (Test-Path -LiteralPath $priorStart) -or
    [IO.File]::ReadAllText($priorProject) -cne 'synthetic project must stay unchanged') { throw 'Prior fixture cleanup did not preserve the project.' }



Assert-PortableContents $Package
Write-Host 'PASS: source portable distribution remained unchanged.'
