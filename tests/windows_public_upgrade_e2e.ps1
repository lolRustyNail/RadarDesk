param([Parameter(Mandatory=$true)][string]$Scratch)
$ErrorActionPreference='Stop'
$ProgressPreference='SilentlyContinue'
# Test branch only, never execute this as a local user-machine installation.
if ($env:GITHUB_ACTIONS -cne 'true' -or $env:RUNNER_ENVIRONMENT -cne 'github-hosted' -or
    $env:RUNNER_OS -cne 'Windows' -or $env:GITHUB_REPOSITORY -cne 'lolRustyNail/RadarDesk' -or
    $env:GITHUB_REF_NAME -cne 'dot/night-updater-public-e2e') {
    throw 'This test is restricted to the isolated GitHub-hosted Windows runner on its dedicated test branch.'
}
$root=[IO.Path]::GetFullPath($env:RUNNER_TEMP).TrimEnd('\')+'\'
$Scratch=[IO.Path]::GetFullPath($Scratch)
if (!$Scratch.StartsWith($root,[StringComparison]::OrdinalIgnoreCase) -or (Test-Path -LiteralPath $Scratch)) {
    throw 'The public upgrade test requires a new isolated directory below RUNNER_TEMP.'
}
$null=New-Item -ItemType Directory -Path $Scratch
$evidence=Join-Path $Scratch 'evidence';$null=New-Item -ItemType Directory -Path $evidence
$downloadDir=Join-Path $Scratch 'official-downloads';$null=New-Item -ItemType Directory -Path $downloadDir
$appTemp=Join-Path $Scratch 'app-temp';$null=New-Item -ItemType Directory -Path $appTemp
$base=Join-Path $Scratch 'installed apps';$null=New-Item -ItemType Directory -Path $base
$records=New-Object System.Collections.Generic.List[object]
function Record([string]$Step,[string]$Status,[object]$Detail) {
    $entry=[ordered]@{utc=[DateTime]::UtcNow.ToString('o');step=$Step;status=$Status;detail=$Detail}
    $records.Add([pscustomobject]$entry)
    $records | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $evidence 'results.json') -Encoding UTF8
    Write-Host ("EVIDENCE " + ([pscustomobject]$entry | ConvertTo-Json -Depth 8 -Compress))
}
Record 'scope' 'PASS' 'Disposable GitHub Windows runner; no real device, credentials, local user installation or security-policy override.'

# These pins were independently observed in the official public tag API and
# checked before this test. Never run a package selected from an unpinned tag.
$pins=@{
    '0.10.11-preview'=@{commit='577ab36fe6db9c16d243fdb9e4cf8bcd31e27b22';setupSize=62545107;
        setupSha='088d3b37482c8a2a7a8bb1179ee35184a38c6f896e4e5fc491f362cdeff3e132';manifestSize=265;
        manifestSha='8bc6a70a8335202bdd5431e96d11f688afb8de4168bbc569c89211f968ec12c8'}
    '0.10.13-preview'=@{commit='24c8fc7d88099666aee357cde0432d9b1c1b3dd3';setupSize=62597482;
        setupSha='8a4dcff674ae294166b26f13bb87de64757c627dce76055e350adeef0cc0341d';manifestSize=265;
        manifestSha='394df3b3b43d08b2174be5bcd9ad9218a99309766b33d4f5e14b1c7aebb3cee4'}
}
$oldVersion='0.10.11-preview'
Add-Type -AssemblyName System.Net.Http
[Net.ServicePointManager]::SecurityProtocol=[Net.SecurityProtocolType]::Tls12
$handler=New-Object Net.Http.HttpClientHandler
$handler.AllowAutoRedirect=$false;$handler.UseCookies=$false;$handler.UseDefaultCredentials=$false
$http=[Net.Http.HttpClient]::new($handler)
$http.Timeout=[TimeSpan]::FromSeconds(120)
$http.DefaultRequestHeaders.UserAgent.ParseAdd('RadarDesk-public-upgrade-fixture')
function AllowedAssetRedirect([Uri]$Uri) {
    return $Uri.IsAbsoluteUri -and $Uri.Scheme -ceq 'https' -and $Uri.IsDefaultPort -and
        [String]::IsNullOrEmpty($Uri.UserInfo) -and [String]::IsNullOrEmpty($Uri.Fragment) -and
        @('release-assets.githubusercontent.com','objects.githubusercontent.com') -ccontains $Uri.Host
}
function Fetch([string]$Url,[string]$Path,[long]$Limit,[long]$Expected,[bool]$AllowAssetRedirect) {
    $uri=[Uri]$Url
    if ($uri.Scheme -cne 'https' -or !$uri.IsDefaultPort -or $uri.UserInfo -or $uri.Fragment -or
        (!$AllowAssetRedirect -and $uri.Host -cne 'api.github.com') -or
        ($AllowAssetRedirect -and ($uri.Host -cne 'github.com' -or !$uri.AbsolutePath.StartsWith('/lolRustyNail/RadarDesk/releases/download/')))) {
        throw 'Unapproved initial URL.'
    }
    for ($hop=0;$hop -le 4;$hop++) {
        $request=[Net.Http.HttpRequestMessage]::new([Net.Http.HttpMethod]::Get,$uri)
        $request.Headers.Accept.ParseAdd($(if ($AllowAssetRedirect) {'application/octet-stream'} else {'application/vnd.github+json'}))
        if (!$AllowAssetRedirect) {$request.Headers.Add('X-GitHub-Api-Version','2022-11-28')}
        $response=$http.SendAsync($request,[Net.Http.HttpCompletionOption]::ResponseHeadersRead).GetAwaiter().GetResult()
        try {
            $code=[int]$response.StatusCode
            if ($code -ge 300 -and $code -lt 400) {
                if (!$AllowAssetRedirect -or $hop -eq 4 -or !$response.Headers.Location) {throw 'Refused redirect.'}
                $next=[Uri]::new($uri,$response.Headers.Location)
                if (!(AllowedAssetRedirect $next)) {throw 'Refused unofficial asset redirect.'}
                $uri=$next
                continue
            }
            if ($code -ne 200) {throw "Official request failed: HTTP $code (no credentials or fallback to unverified executable)."}
            $declared=$response.Content.Headers.ContentLength
            if ($null -ne $declared -and ($declared -lt 1 -or $declared -gt $Limit -or ($Expected -gt 0 -and $declared -ne $Expected))) {
                throw 'HTTP response size differs from approved bounds.'
            }
            $stream=$response.Content.ReadAsStreamAsync().GetAwaiter().GetResult()
            $file=[IO.File]::Open($Path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
            try {
                $buf=New-Object byte[] 65536;$size=0L
                while (($n=$stream.Read($buf,0,$buf.Length)) -gt 0) {
                    $size+=$n
                    if ($size -gt $Limit -or ($Expected -gt 0 -and $size -gt $Expected)) {throw 'Response exceeded approved byte count.'}
                    $file.Write($buf,0,$n)
                }
                if ($size -lt 1 -or ($Expected -gt 0 -and $size -ne $Expected)) {throw 'Truncated official asset.'}
            } finally {$file.Dispose();$stream.Dispose()}
            return
        } finally {$response.Dispose();$request.Dispose()}
    }
    throw 'Too many redirects.'
}
function Hash([string]$Path) {return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()}
function AssertPinnedFile([string]$Path,[long]$Size,[string]$Sha) {
    if (!(Test-Path -LiteralPath $Path -PathType Leaf) -or (Get-Item -LiteralPath $Path).Length -ne $Size -or (Hash $Path) -cne $Sha) {
        throw "Asset length/SHA-256 check failed: $([IO.Path]::GetFileName($Path))."
    }
}
function Fetch-Release([string]$Version) {
    if (!$pins.ContainsKey($Version)) {throw "Unpinned release $Version; no package will run."}
    $p=$pins[$Version];$tag='v'+$Version
    $jsonFile=Join-Path $downloadDir ("api-"+$Version+".json")
    Fetch "https://api.github.com/repos/lolRustyNail/RadarDesk/releases/tags/$tag" $jsonFile 2097152 -1 $false
    $r=ConvertFrom-Json -InputObject ([IO.File]::ReadAllText($jsonFile,[Text.Encoding]::UTF8))
    if ($r.tag_name -cne $tag -or $r.target_commitish -cne $p.commit -or $r.draft -or !$r.prerelease -or !$r.published_at) {
        throw 'Release identity/publication differs from the confirmed official tag.'
    }
    $setupName="RadarDesk-$Version-windows-x64-setup.exe";$manifestName="RadarDesk-$Version-windows-x64-update.json"
    $setupUrl="https://github.com/lolRustyNail/RadarDesk/releases/download/$tag/$setupName"
    $manifestUrl="https://github.com/lolRustyNail/RadarDesk/releases/download/$tag/$manifestName"
    foreach ($spec in @(@{name=$setupName;url=$setupUrl;size=$p.setupSize;sha=$p.setupSha},
                         @{name=$manifestName;url=$manifestUrl;size=$p.manifestSize;sha=$p.manifestSha})) {
        $assets=@($r.assets | Where-Object {$_.name -ceq $spec.name})
        if ($assets.Count -ne 1 -or $assets[0].state -cne 'uploaded' -or $assets[0].size -ne $spec.size -or
            $assets[0].digest -cne ('sha256:'+$spec.sha) -or $assets[0].browser_download_url -cne $spec.url) {
            throw 'Official asset metadata differs from the confirmed pin.'
        }
    }
    $manifest=Join-Path $downloadDir $manifestName
    Fetch $manifestUrl $manifest 16384 $p.manifestSize $true
    AssertPinnedFile $manifest $p.manifestSize $p.manifestSha
    $m=ConvertFrom-Json -InputObject ([IO.File]::ReadAllText($manifest,[Text.Encoding]::UTF8))
    if (@($m.PSObject.Properties).Count -ne 8 -or $m.schema -ne 1 -or $m.productVersion -cne $Version -or
        $m.tag -cne $tag -or $m.platform -cne 'windows' -or $m.architecture -cne 'x64' -or
        $m.asset -cne $setupName -or $m.size -ne $p.setupSize -or $m.sha256 -cne $p.setupSha) {
        throw 'Official manifest fields mismatch.'
    }
    $setup=Join-Path $downloadDir $setupName
    Fetch $setupUrl $setup 268435456 $p.setupSize $true
    AssertPinnedFile $setup $p.setupSize $p.setupSha
    # Explicit Internet zone on our independently downloaded bootstrap/test
    # copy. Never Unblock-File; the normal Windows shell and its security
    # policy remain in force. The old application's own download uses the
    # application's original Attachment Services flow, untouched.
    # .NET Framework's File.WriteAllText rejects alternate-stream paths.
    # The native Windows filesystem provider supports explicit ADS safely.
    Set-Content -LiteralPath $setup -Stream 'Zone.Identifier' -Encoding ASCII -Value "[ZoneTransfer]`r`nZoneId=3`r`nHostUrl=$setupUrl"
    if((Get-Content -LiteralPath $setup -Stream 'Zone.Identifier' -Raw) -notmatch '(?m)^ZoneId=3\s*$') {throw 'Internet zone not preserved; no execution.'}
    Record ('official-'+$Version) 'PASS' @{commit=$p.commit;setupSize=$p.setupSize;setupSha=$p.setupSha;manifestSha=$p.manifestSha;source=$setupUrl;authenticode='not asserted'}
    return [pscustomobject]@{Version=$Version;Setup=$setup;SetupName=$setupName;Size=$p.setupSize;Sha=$p.setupSha;Source=$setupUrl}
}

# Use the current official list; the old preview updater selects highest
# eligible release. Do not silently fall back to .13 if a newer unpinned
# public release appears.
$listFile=Join-Path $downloadDir 'public-list.json'
Fetch 'https://api.github.com/repos/lolRustyNail/RadarDesk/releases?per_page=30' $listFile 2097152 -1 $false
$public=ConvertFrom-Json -InputObject ([IO.File]::ReadAllText($listFile,[Text.Encoding]::UTF8))
# Windows PowerShell 5.1 ConvertFrom-Json emits the entire root array as one
# pipeline object. Enumerate it explicitly rather than filtering that object.
$eligible=foreach($release in $public) {
    if (!$release.draft -and $release.tag_name -cmatch '^v(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})(-preview)?$') {
        [pscustomobject]@{Version=$release.tag_name.Substring(1);Rank=[Version]($release.tag_name.Substring(1).Replace('-preview',''));Stable=(!$release.prerelease)}
    }
}
$ranked=@($eligible | Sort-Object -Property @{Expression='Rank';Descending=$true},@{Expression='Stable';Descending=$true})
if (!$ranked.Count -or !$pins.ContainsKey($ranked[0].Version) -or $ranked[0].Version -ceq $oldVersion) {
    Record 'selected-public-target' 'BLOCKED' @{reason='Latest eligible public release not on verified allowlist';observed=@($ranked|Select-Object -ExpandProperty Version)}
    throw 'No permitted latest public target; stop before execution.'
}
$targetVersion=$ranked[0].Version
Record 'selected-public-target' 'PASS' @{old=$oldVersion;target=$targetVersion}
$oldRelease=Fetch-Release $oldVersion
$targetRelease=Fetch-Release $targetVersion
$http.Dispose()

 # Reuse the proven per-process NSIS wizard control helper from the native installer test.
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

# UI Automation is confined to the exact launched fixture PID. The fallback
# posts the normal button/menu click to the verified owning HWND at the
# observed accessibility rectangle. No global keystrokes, security dialogs,
# unrelated process or modification of the released executable.
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,WindowsBase
Add-Type -ReferencedAssemblies @([System.Windows.Automation.AutomationElement].Assembly.Location,
    [System.Windows.Automation.ControlType].Assembly.Location,[System.Windows.Rect].Assembly.Location) -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows;
using System.Windows.Automation;

public static class RDPublicUi {
    [StructLayout(LayoutKind.Sequential)]
    struct POINT { public int x,y; }
    [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr h,out uint pid);
    [DllImport("user32")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32")] static extern bool IsWindowEnabled(IntPtr h);
    [DllImport("user32")] static extern bool ScreenToClient(IntPtr h,ref POINT p);
    [DllImport("user32",EntryPoint="PostMessageW")] static extern bool Post(IntPtr h,uint m,IntPtr w,IntPtr p);
    [DllImport("user32")] static extern IntPtr WindowFromPoint(POINT p);
    [DllImport("user32")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr h,StringBuilder s,int n);
    [DllImport("user32",EntryPoint="SendMessageTimeoutW",CharSet=CharSet.Unicode)] static extern IntPtr Write(IntPtr h,uint m,IntPtr w,string s,uint flags,uint ms,out IntPtr result);
    static List<AutomationElement> Nodes(int pid) {
        var result=new List<AutomationElement>();
        var roots=AutomationElement.RootElement.FindAll(TreeScope.Children,new PropertyCondition(AutomationElement.ProcessIdProperty,pid));
        foreach(AutomationElement r in roots) {
            result.Add(r);
            try { foreach(AutomationElement e in r.FindAll(TreeScope.Descendants,Condition.TrueCondition)) if(result.Count<1600) result.Add(e); }
            catch(ElementNotAvailableException) {}
        }
        return result;
    }
    static bool Scope(AutomationElement e,int pid,string pattern) {
        if(String.IsNullOrEmpty(pattern))return true;
        for(int i=0;e!=null&&i<30;i++,e=TreeWalker.RawViewWalker.GetParent(e)) {
            if(e.Current.ProcessId!=pid)break;
            if(Regex.IsMatch(e.Current.Name??"",pattern,RegexOptions.IgnoreCase))return true;
        }
        return false;
    }
    static AutomationElement Find(int pid,string name,string type,string scope,bool enabled) {
        foreach(var e in Nodes(pid))try {
            var c=e.Current;
            if(c.ProcessId!=pid || c.IsOffscreen || (enabled&&!c.IsEnabled))continue;
            if(Regex.IsMatch(c.Name??"",name,RegexOptions.IgnoreCase) &&
               Regex.IsMatch(c.ControlType.ProgrammaticName,type,RegexOptions.IgnoreCase) && Scope(e,pid,scope))return e;
        } catch(ElementNotAvailableException) {} catch(InvalidOperationException) {}
        return null;
    }
    public static string FindName(int pid,string name,string type,string scope,bool enabled) {
        var e=Find(pid,name,type,scope,enabled);return e==null?"":e.Current.Name;
    }
    public static string Snapshot(int pid) {
        var sb=new StringBuilder();int n=0;
        foreach(var e in Nodes(pid))try {
            var c=e.Current;if(c.ProcessId!=pid||c.IsOffscreen)continue;
            string s=(c.Name??"").Replace("\r"," ").Replace("\n"," ");
            if(s.Length>300)s=s.Substring(0,300)+"…";
            if(++n>450)break;
            sb.AppendLine(c.ControlType.ProgrammaticName+" enabled="+c.IsEnabled+" id="+c.AutomationId+" hwnd="+c.NativeWindowHandle+" name=["+s+"]");
        } catch(ElementNotAvailableException) {} catch(InvalidOperationException) {}
        return sb.ToString();
    }
    public static string Click(int pid,string name,string type,string scope) {
        var e=Find(pid,name,type,scope,true);if(e==null)return "";
        var c=e.Current;
        // A normal UIA invocation may return after a nested modal closes.
        // Bound our wait without dispatching a duplicate click.
        object pattern;
        if(e.TryGetCurrentPattern(InvokePattern.Pattern,out pattern)) {
            var invoke=(InvokePattern)pattern;Exception error=null;
            var thread=new Thread(delegate(){try{invoke.Invoke();}catch(Exception ex){error=ex;}});
            thread.IsBackground=true;thread.SetApartmentState(ApartmentState.MTA);thread.Start();
            if(!thread.Join(1500))return "UIA Invoke (pending)";
            if(error==null)return "UIA Invoke";
        }
        if(e.TryGetCurrentPattern(ExpandCollapsePattern.Pattern,out pattern))try {
            ((ExpandCollapsePattern)pattern).Expand();return "UIA Expand";
        }catch(InvalidOperationException){}
        Rect rect=c.BoundingRectangle;
        if(rect.IsEmpty || rect.Width<=0 || rect.Height<=0)return "";
        var p=new POINT{x=(int)(rect.X+rect.Width/2),y=(int)(rect.Y+rect.Height/2)};
        IntPtr h=IntPtr.Zero;var parent=e;
        for(int i=0;i<30&&parent!=null;i++,parent=TreeWalker.RawViewWalker.GetParent(parent)) {
            if(parent.Current.ProcessId!=pid)break;
            if(parent.Current.NativeWindowHandle!=0){h=(IntPtr)parent.Current.NativeWindowHandle;break;}
        }
        uint owner;
        if(h==IntPtr.Zero||GetWindowThreadProcessId(h,out owner)==0||owner!=(uint)pid||!IsWindowVisible(h)||!IsWindowEnabled(h))return "";
        SetForegroundWindow(h);
        IntPtr hit=WindowFromPoint(p);uint hitOwner;
        if(hit==IntPtr.Zero||GetWindowThreadProcessId(hit,out hitOwner)==0||hitOwner!=(uint)pid||!IsWindowVisible(hit)||!IsWindowEnabled(hit))return "";
        if(!ScreenToClient(hit,ref p)||p.x<0||p.y<0||p.x>32767||p.y>32767)return "";
        IntPtr packed=(IntPtr)((p.y<<16)|(p.x&0xffff));
        if(!Post(hit,0x0200,IntPtr.Zero,packed)||!Post(hit,0x0201,(IntPtr)1,packed)||!Post(hit,0x0202,IntPtr.Zero,packed))return "";
        return "PID-owned HWND click";
    }
    public static bool FillSaveName(int pid,string scope,string path) {
        var list=new List<AutomationElement>();
        foreach(var e in Nodes(pid))try {
            var c=e.Current;
            if(c.ProcessId!=pid||c.IsOffscreen||!c.IsEnabled||c.ControlType!=ControlType.Edit||!Scope(e,pid,scope))continue;
            if(Regex.IsMatch(c.Name??"","File name|文件名",RegexOptions.IgnoreCase)||c.AutomationId=="1001")list.Insert(0,e);
            else list.Add(e);
        }catch(ElementNotAvailableException){}
        if(list.Count==0)return false;
        var field=list[0];var cur=field.Current;
        if(list.Count>1&&!Regex.IsMatch(cur.Name??"","File name|文件名",RegexOptions.IgnoreCase)&&cur.AutomationId!="1001")return false;
        object p;
        if(field.TryGetCurrentPattern(ValuePattern.Pattern,out p))try {
            var vp=(ValuePattern)p;if(vp.Current.IsReadOnly)return false;vp.SetValue(path);return vp.Current.Value==path;
        }catch(InvalidOperationException){}
        IntPtr h=(IntPtr)cur.NativeWindowHandle;uint owner;var cls=new StringBuilder(64);IntPtr result;
        return h!=IntPtr.Zero&&GetWindowThreadProcessId(h,out owner)!=0&&owner==(uint)pid&&GetClassName(h,cls,64)>0&&
            cls.ToString()=="Edit"&&Write(h,0x000c,IntPtr.Zero,path,2,2000,out result)!=IntPtr.Zero;
    }
}
public static class RDNormalShell {
    [StructLayout(LayoutKind.Sequential,CharSet=CharSet.Unicode)]
    struct INFO {
        public uint cbSize,fMask;public IntPtr hwnd;
        [MarshalAs(UnmanagedType.LPWStr)]public string lpVerb,lpFile,lpParameters,lpDirectory;
        public int nShow;public IntPtr hInstApp,lpIDList;
        [MarshalAs(UnmanagedType.LPWStr)]public string lpClass;
        public IntPtr hkeyClass;public uint dwHotKey;public IntPtr hIconOrMonitor,hProcess;
    }
    [DllImport("shell32.dll",CharSet=CharSet.Unicode,SetLastError=true)]
    [return:MarshalAs(UnmanagedType.Bool)]static extern bool ShellExecuteExW(ref INFO info);
    [DllImport("kernel32.dll")]static extern uint GetProcessId(IntPtr handle);
    [DllImport("kernel32.dll")]static extern bool CloseHandle(IntPtr handle);
    public static int Open(string file) {
        int pid=0;string failure=null;
        var t=new Thread(delegate(){
            try {
                var x=new INFO();x.cbSize=(uint)Marshal.SizeOf(typeof(INFO));
                x.fMask=0x40|0x100; // NOCLOSEPROCESS | NOASYNC; no NO_UI, no runas
                x.lpVerb="open";x.lpFile=file;x.lpDirectory=Path.GetDirectoryName(file);x.nShow=1;
                if(!ShellExecuteExW(ref x)||x.hProcess==IntPtr.Zero){failure="Normal Windows Shell did not confirm launch: "+Marshal.GetLastWin32Error();return;}
                try{pid=(int)GetProcessId(x.hProcess);}finally{CloseHandle(x.hProcess);}
            }catch(Exception ex){failure=ex.Message;}
        });
        t.IsBackground=true;t.SetApartmentState(ApartmentState.STA);t.Start();
        if(!t.Join(20000))throw new InvalidOperationException("Normal Shell is waiting for Windows UI/security; the fixture did not authorize or dismiss it.");
        if(pid==0)throw new InvalidOperationException(failure??"No process handle from ordinary Shell.");
        return pid;
    }
}
'@

function AssertProcess([Diagnostics.Process]$Process,[string]$Expected) {
    $Process.Refresh()
    if ($Process.HasExited -or $Process.MainModule.FileName -ine $Expected) {throw 'Process did not match the exact verified fixture path.'}
}
function SaveSnapshot([Diagnostics.Process]$Process,[string]$Label) {
    try {[RDPublicUi]::Snapshot($Process.Id) | Set-Content -LiteralPath (Join-Path $evidence ($Label+'.txt')) -Encoding UTF8}
    catch {Write-Host "Snapshot unavailable for fixture $Label."}
}
function WaitUi([Diagnostics.Process]$Process,[string]$Name,[string]$Type,[string]$Scope,[bool]$Enabled,[int]$Seconds=25) {
    $end=[DateTime]::UtcNow.AddSeconds($Seconds)
    do {
        $Process.Refresh();if($Process.HasExited){return ''}
        try {$match=[RDPublicUi]::FindName($Process.Id,$Name,$Type,$Scope,$Enabled);if($match){return $match}}
        catch {Write-Host ('UIA temporarily unavailable: '+$_.Exception.Message)}
        Start-Sleep -Milliseconds 250
    } while([DateTime]::UtcNow -lt $end)
    return ''
}
function ClickUi([Diagnostics.Process]$Process,[string]$Name,[string]$Type,[string]$Scope,[int]$Seconds=20) {
    if (!(WaitUi $Process $Name $Type $Scope $true $Seconds)) {return $false}
    $route=[RDPublicUi]::Click($Process.Id,$Name,$Type,$Scope)
    if ($route) {Write-Host "Fixture click: [$Name] via $route";return $true}
    return $false
}

function WaitExit([Diagnostics.Process]$Process,[int]$Seconds=30) {return $Process.WaitForExit($Seconds*1000)}
function InstallFolder([string]$Version) {return Join-Path (Join-Path $base 'RadarDesk') $Version}
function RegPath([string]$Version) {return "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\RadarDesk-$Version"}
function DesktopLink([string]$Version) {return Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::DesktopDirectory)) "RadarDesk $Version.lnk"}
function StartLink([string]$Version) {return Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::Programs)) "RadarDesk/RadarDesk $Version.lnk"}
function AssertNotInstalled([string]$Version) {
    if ((Test-Path -LiteralPath (RegPath $Version)) -or (Test-Path -LiteralPath (InstallFolder $Version)) -or
        (Test-Path -LiteralPath (DesktopLink $Version)) -or (Test-Path -LiteralPath (StartLink $Version))) {
        throw "Unexpected pre-existing or premature installation of $Version."
    }
}
function ConfirmInstalled([string]$Version) {
    $folder=InstallFolder $Version;$exe=Join-Path $folder 'RadarDesk.exe'
    $reg=RegPath $Version;$marker=Join-Path $folder 'installed.marker'
    if (!(Test-Path -LiteralPath $exe -PathType Leaf) -or !(Test-Path -LiteralPath $reg) -or
        !(Test-Path -LiteralPath $marker -PathType Leaf) -or [IO.File]::ReadAllText($marker) -cne "RadarDesk windows-x64 installed`n") {
        throw 'Version directory/marker/registration missing after wizard.'
    }
    $entry=Get-ItemProperty -LiteralPath $reg
    if ($entry.InstallLocation -ine $folder -or $entry.DisplayVersion -cne $Version) {throw 'Wrong version registered.'}
    $shell=New-Object -ComObject WScript.Shell
    foreach($link in @((DesktopLink $Version),(StartLink $Version))) {
        if (!(Test-Path -LiteralPath $link -PathType Leaf)) {throw 'Version-specific shortcut missing.'}
        $lnk=$shell.CreateShortcut($link)
        if ($lnk.TargetPath -ine $exe -or $lnk.WorkingDirectory -ine $folder) {throw 'A shortcut did not target the expected isolated version folder.'}
    }
    $info=New-Object Diagnostics.ProcessStartInfo
    $info.FileName=$exe;$info.Arguments='--version';$info.WorkingDirectory=$folder;$info.UseShellExecute=$false
    $info.RedirectStandardOutput=$true;$info.RedirectStandardError=$true
    $info.EnvironmentVariables['QT_FORCE_STDERR_LOGGING']='1'
    $proc=[Diagnostics.Process]::Start($info)
    if (!(WaitExit $proc 30)) {throw 'Installed version dry-run did not exit.'}
    $out=$proc.StandardOutput.ReadToEnd().Trim()
    if($proc.ExitCode -ne 0 -or $out -cne "RadarDesk $Version"){throw "Actual installed executable reported unexpected version: $out"}
    Record ('installed-'+$Version) 'PASS' @{path=$folder;exeSha=(Hash $exe);version=$out;desktop=(DesktopLink $Version);start=(StartLink $Version)}
    return $exe
}
function CompleteWizard([Diagnostics.Process]$Wizard,[string]$Exe,[string]$Version) {
    AssertProcess $Wizard $Exe
    # The only clicks are on this pinned installer's own standard controls.
    # If Windows presents any separate OS/signature/security prompt, the
    # expected installer buttons will be absent and the test stops.
    [RDSetupFixture]::Click($Wizard,(Get-WizardControl $Wizard 'Button' '(?i)^Next|^下一步'))
    [RDSetupFixture]::Click($Wizard,(Get-WizardControl $Wizard 'Button' '(?i)I Agree|我同意|同意|接受'))
    $desktopBox=Get-WizardControl $Wizard 'Button' '(?i)desktop shortcut|桌面快捷方式'
    if(![RDSetupFixture]::Checked($desktopBox)){throw 'Expected default desktop choice missing.'}
    $edit=Get-WizardControl $Wizard 'Edit' '.*'
    [RDSetupFixture]::Edit($edit,$base)
    $folder=InstallFolder $Version
    $null=Get-WizardControl $Wizard 'Static' ([regex]::Escape($folder))
    $button=Get-WizardControl $Wizard 'Button' '(?i)^(Install|安装|Next\s*>?|下一步.*)$'
    [RDSetupFixture]::Snapshot($Wizard) | Set-Content -LiteralPath (Join-Path $evidence ("wizard-options-$Version.txt")) -Encoding UTF8
    [RDSetupFixture]::Click($Wizard,$button)
    $limit=[DateTime]::UtcNow.AddSeconds(80)
    do {
        $Wizard.Refresh()
        if((Test-Path -LiteralPath (RegPath $Version)) -and (Test-Path -LiteralPath (Join-Path $folder 'installed.marker') -PathType Leaf)){break}
        if($Wizard.HasExited){throw 'Installer exited before committed version appeared.'}
        Start-Sleep -Milliseconds 250
    } while([DateTime]::UtcNow -lt $limit)
    if(!(Test-Path -LiteralPath (Join-Path $folder 'installed.marker') -PathType Leaf)){throw 'Wizard did not actually commit the selected version.'}
    $limit=[DateTime]::UtcNow.AddSeconds(35);$last='';$clicks=0
    while(!$Wizard.HasExited -and [DateTime]::UtcNow -lt $limit) {
        $finish=[RDSetupFixture]::Find($Wizard,'Button','(?i)^(Finish|Close|完成|关闭)(\s*[>）)]*)?$')
        $next=[RDSetupFixture]::Find($Wizard,'Button','(?i)^(Next\s*>?|下一步.*)$')
        $action=if($finish -ne [IntPtr]::Zero){$finish}else{$next}
        if($action -ne [IntPtr]::Zero) {
            $view=[RDSetupFixture]::Snapshot($Wizard);$signature="$action|$view"
            if($signature -cne $last) {
                $last=$signature;$clicks++
                if($clicks -gt 4){throw 'Unexpected extra wizard completion steps.'}
                [RDSetupFixture]::Click($Wizard,$action)
            }
        }
        Start-Sleep -Milliseconds 300;$Wizard.Refresh()
    }
    if(!$Wizard.HasExited -or $Wizard.ExitCode -ne 0){throw 'Normal installation wizard did not finish successfully.'}
    return (ConfirmInstalled $Version)
}
function OpenNormal([string]$Path) {
    # The normal Shell is not told to suppress UI, elevation, policy or
    # attachment prompts. A prompt or refusal blocks automation.
    $id=[RDNormalShell]::Open($Path)
    return (Get-Process -Id $id -ErrorAction Stop)
}
function StartApp([string]$Executable) {
    $priorTemp=$env:TEMP;$priorTmp=$env:TMP
    try {
        $env:TEMP=$appTemp;$env:TMP=$appTemp
        $p=OpenNormal $Executable
    } finally {$env:TEMP=$priorTemp;$env:TMP=$priorTmp}
    AssertProcess $p $Executable
    $limit=[DateTime]::UtcNow.AddSeconds(25)
    do {
        $p.Refresh()
        if($p.HasExited){throw 'Installed application exited before a normal window appeared.'}
        if($p.MainWindowHandle -ne [IntPtr]::Zero){return $p}
        Start-Sleep -Milliseconds 200
    } while([DateTime]::UtcNow -lt $limit)
    throw 'Installed application did not show a window.'
}
function CloseAppNormally([Diagnostics.Process]$Process) {
    $Process.Refresh();if($Process.HasExited){return}
    if(!$Process.CloseMainWindow() -or !(WaitExit $Process 15)){throw 'Old app did not close normally; no force-close, installation not attempted.'}
}
function CurrentUpdateFolders {
    $roots=@($appTemp,[IO.Path]::GetTempPath()) | Sort-Object -Unique
    return @($roots | ForEach-Object {Get-ChildItem -LiteralPath $_ -Directory -Filter 'RadarDesk-update-*' -ErrorAction SilentlyContinue} | Select-Object -ExpandProperty FullName)
}
function NewUpdateFolders {return @(CurrentUpdateFolders | Where-Object {$beforeFolders -notcontains $_})}
function WaitUpdateFoldersGone([int]$Seconds=10) {
    $limit=[DateTime]::UtcNow.AddSeconds($Seconds)
    do {if(@(NewUpdateFolders).Count -eq 0){return $true};Start-Sleep -Milliseconds 200} while([DateTime]::UtcNow -lt $limit)
    return $false
}
function ShowUpdate([Diagnostics.Process]$App) {
    # Check the actual accessible menu item, then the actual modal dialog.
    $scope='RadarDesk.*软件更新'
    if(!(ClickUi $App '^帮助$' 'MenuItem|Button' '' 12)){SaveSnapshot $App 'no-help-menu';throw 'Actual old Qt Help menu could not be activated through process-scoped accessibility.'}
    if(!(ClickUi $App '^检查更新' 'MenuItem|Button' '' 12)){SaveSnapshot $App 'no-update-action';throw 'Actual old Qt update menu item could not be activated.'}
    if(!(WaitUi $App '^检查更新$' 'Button' $scope $false 15)){SaveSnapshot $App 'no-update-dialog';throw 'Actual old Qt update dialog not observed.'}
    $status=WaitUi $App '可更新到|待核验|当前没有更高|更新未完成|尚未完成安装包核验' 'Text' $scope $false 75
    SaveSnapshot $App 'update-check'
    if(!$status){throw 'Did not observe completed old-app update query.'}
    Record 'actual-old-check' $(if($status -match '可更新到'){'PASS'}else{'BLOCKED'}) $status
    if($status -notmatch ('可更新到\s*'+[regex]::Escape($targetVersion))){throw 'Actual app did not select the exact independently pinned target; no download or launch requested.'}
}

$oldExe=$null;$newExe=$null;$app=$null;$setupProcess=$null;$confirmedHandoff=$false
$uiPrefs='HKCU:\Software\RadarDesk\RadarDesk\ui'
try {
    AssertNotInstalled $oldVersion;AssertNotInstalled $targetVersion
    if(@(Get-Process -Name RadarDesk -ErrorAction SilentlyContinue).Count){throw 'Unexpected pre-existing RadarDesk.exe in empty runner.'}
    AssertPinnedFile $oldRelease.Setup $oldRelease.Size $oldRelease.Sha
    $setupProcess=OpenNormal $oldRelease.Setup
    $oldExe=CompleteWizard $setupProcess $oldRelease.Setup $oldVersion
    $setupProcess.Dispose();$setupProcess=$null
    $oldExeSha=Hash $oldExe;$oldDesktopHash=Hash (DesktopLink $oldVersion);$oldStartHash=Hash (StartLink $oldVersion)
    foreach($key in @('HKCU:\Software\RadarDesk','HKCU:\Software\RadarDesk\RadarDesk',$uiPrefs)){if(!(Test-Path -LiteralPath $key)){$null=New-Item -Path $key}}
    $oldPrefs=Get-ItemProperty -LiteralPath $uiPrefs
    if($oldPrefs.PSObject.Properties.Name -contains 'fontPt' -or $oldPrefs.PSObject.Properties.Name -contains 'appearance'){throw 'Unexpected existing preference values; do not overwrite.'}
    $null=New-ItemProperty -LiteralPath $uiPrefs -Name fontPt -PropertyType DWord -Value 11
    $null=New-ItemProperty -LiteralPath $uiPrefs -Name appearance -PropertyType String -Value 'light'
    $prefBefore=@{fontPt=11;appearance='light'}
    $project=Join-Path $Scratch 'offline-project.rdp'
    $sentinel=Join-Path $Scratch 'project-preservation-sentinel.txt'
    [IO.File]::WriteAllText($sentinel,'Synthetic unrelated project data; never opened by installer.')
    $sentinelSha=Hash $sentinel
    $beforeFolders=CurrentUpdateFolders
    $app=StartApp $oldExe;SaveSnapshot $app 'old-start'
    # Save the actual blank offline workbench, if the normal accessibility
    # UI exposes its command and native Save dialog. Never create a fake
    # success claim for an unavailable app control.
    $saved=$false
    if((ClickUi $app '^(保存工程|保存)$' 'Button|MenuItem' '' 3) -or
       ((ClickUi $app '^(文件|工程)$' 'MenuItem|Button' '' 4) -and (ClickUi $app '^保存工程' 'MenuItem|Button' '' 4))) {
        $saveScope='保存 RadarDesk 工程|Save RadarDesk|Save As'
        $limit=[DateTime]::UtcNow.AddSeconds(12)
        do {
            try{if([RDPublicUi]::FillSaveName($app.Id,$saveScope,$project)){break}}catch{}
            Start-Sleep -Milliseconds 250
        }while([DateTime]::UtcNow -lt $limit)
        if((ClickUi $app '^(Save|保存)(\s*\(&S\))?$' 'Button' $saveScope 5)) {
            $limit=[DateTime]::UtcNow.AddSeconds(8)
            do{if(Test-Path -LiteralPath $project -PathType Leaf){$saved=$true;break};Start-Sleep -Milliseconds 200}while([DateTime]::UtcNow -lt $limit)
        }
    }
    if($saved){$projectSha=Hash $project;Record 'old-project-save' 'PASS' @{path=$project;sha=$projectSha}}
    else {
        SaveSnapshot $app 'project-save-unavailable'
        # Close only a known app-owned Save File dialog, not system/security UI.
        $null=ClickUi $app '^(Cancel|取消)(\s*\(&C\))?$' 'Button' '保存 RadarDesk 工程|Save RadarDesk|Save As' 2
        Record 'old-project-save' 'PARTIAL' 'Actual project Save control not observed; independent byte-preservation sentinel only.'
    }
    $scope='RadarDesk.*软件更新'
    ShowUpdate $app
    if(!(ClickUi $app '^下载并校验$' 'Button' $scope 10)){throw 'Actual old app download button not available.'}
    $cancelState=WaitUi $app '正在下载|下载更新清单|安装包已完成长度' 'Text' $scope $false 60
    if(!$cancelState){SaveSnapshot $app 'first-download-unobserved';throw 'No observed download state before cancellation.'}
    if(!(ClickUi $app '取消\s*/\s*关闭' 'Button' $scope 10)){throw 'Actual old app cancel button unavailable.'}
    if(!(WaitUpdateFoldersGone 15)){throw 'Canceled updater did not clean its new temporary folder(s).'}
    AssertProcess $app $oldExe;AssertNotInstalled $targetVersion
    Record 'actual-old-download-cancel' 'PASS' @{observed=$cancelState;oldStillRunning=$true;targetAbsent=$true;newTempFoldersRemoved=$true}
    ShowUpdate $app
    if(!(ClickUi $app '^下载并校验$' 'Button' $scope 10)){throw 'Actual old app retry unavailable.'}
    $ready=WaitUi $app '^关闭并安装$' 'Button' $scope $true 180
    SaveSnapshot $app 'actual-download-ready'
    if(!$ready){throw 'Actual old app did not report verified download.'}
    $dir=@(NewUpdateFolders)
    if($dir.Count -ne 1){throw 'Cannot uniquely locate actual old app downloaded package.'}
    $actualSetup=Join-Path $dir[0] $targetRelease.SetupName
    AssertPinnedFile $actualSetup $targetRelease.Size $targetRelease.Sha
    Record 'actual-old-download-verified' 'PASS' @{path=$actualSetup;bytes=$targetRelease.Size;sha=$targetRelease.Sha;target=$targetVersion}
    # Explicitly cancel the real old-app exit confirmation first. This does not
    # dismiss or click any Windows signature/security warning.
    if(!(ClickUi $app '^关闭并安装$' 'Button' $scope 10)){throw 'Actual verified install button not available.'}
    if(!(ClickUi $app '^(No|否)(\s*\(&N\))?$' 'Button' '确认退出并安装' 10)){SaveSnapshot $app 'no-confirmation';throw 'Old app confirmation/No button unavailable.'}
    AssertProcess $app $oldExe;AssertNotInstalled $targetVersion
    AssertPinnedFile $actualSetup $targetRelease.Size $targetRelease.Sha
    Record 'actual-old-install-confirmation-no' 'PASS' 'Old app remained open, target absent, verified download unchanged.'
    # The exact yes is only given to the old app's own confirmation title
    # after independent hash verification. Never authorize OS security UI.
    if(!(ClickUi $app '^关闭并安装$' 'Button' $scope 10)){throw 'Actual old app install retry unavailable.'}
    if(!(ClickUi $app '^(Yes|是)(\s*\(&Y\))?$' 'Button' '确认退出并安装' 10)){throw 'Explicit old app confirmation/Yes unavailable.'}
    $limit=[DateTime]::UtcNow.AddSeconds(35)
    do {
        $app.Refresh()
        $processes=@(Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($actualSetup)) -ErrorAction SilentlyContinue | Where-Object {
            try {$_.MainModule.FileName -ieq $actualSetup} catch {$false}
        })
        if($processes.Count -eq 1 -and $app.HasExited){$setupProcess=$processes[0];break}
        Start-Sleep -Milliseconds 250
    } while([DateTime]::UtcNow -lt $limit)
    if(!$setupProcess){if(!$app.HasExited){SaveSnapshot $app 'actual-handoff-blocked'};throw 'Normal old-app handoff not observed; would not dismiss Windows security prompt or force a process to exit.'}
    $confirmedHandoff=$true;AssertProcess $setupProcess $actualSetup
    AssertPinnedFile $actualSetup $targetRelease.Size $targetRelease.Sha
    Record 'actual-old-installer-handoff' 'PASS' @{oldExited=$true;installerPid=$setupProcess.Id;installerPath=$actualSetup;sha=$targetRelease.Sha;normalShell='old app original Attachment Services + ShellExecute'}
    $newExe=CompleteWizard $setupProcess $actualSetup $targetVersion
    $setupProcess.Dispose();$setupProcess=$null
    if((Hash $oldExe) -cne $oldExeSha -or (Hash (DesktopLink $oldVersion)) -cne $oldDesktopHash -or (Hash (StartLink $oldVersion)) -cne $oldStartHash -or
        (Hash $sentinel) -cne $sentinelSha -or ($saved -and (Hash $project) -cne $projectSha) -or
        (Get-ItemPropertyValue -LiteralPath $uiPrefs -Name fontPt) -ne $prefBefore.fontPt -or
        (Get-ItemPropertyValue -LiteralPath $uiPrefs -Name appearance) -cne $prefBefore.appearance) {
        throw 'Old version, shortcut, project bytes or persistent preferences were changed.'
    }
    Record 'preservation-after-upgrade' 'PASS' @{oldVersionRetained=$true;oldShortcutsRetained=$true;sentinelBytesUnchanged=$true;
        actualSavedProjectUnchanged=$saved;fontPt=11;appearance='light'}
    $newApp=OpenNormal (DesktopLink $targetVersion)
    AssertProcess $newApp $newExe
    $limit=[DateTime]::UtcNow.AddSeconds(20)
    do{$newApp.Refresh();if($newApp.MainWindowHandle -ne [IntPtr]::Zero){break};Start-Sleep -Milliseconds 200}while([DateTime]::UtcNow -lt $limit)
    if($newApp.MainWindowHandle -eq [IntPtr]::Zero){throw 'New shortcut did not open a usable app window.'}
    Record 'new-shortcut-launch' 'PASS' @{target=$newExe;pid=$newApp.Id;ordinaryWindowsShell=$true}
    SaveSnapshot $newApp 'new-app'
    CloseAppNormally $newApp
    if(!$saved){throw 'PARTIAL: genuine upgrade succeeded but native old-project Save control was not exercised.'}
    Record 'overall' 'PASS' 'Unmodified public old app checked, downloaded, canceled/retried, handed off to ordinary installer; new app launched; old version, project and UI preferences preserved.'
} catch {
    Record 'overall' 'PARTIAL_OR_FAILED' @{actualInstallerHandoff=$confirmedHandoff;oldInstalled=($null -ne $oldExe);newInstalled=($null -ne $newExe);error=$_.Exception.Message}
    throw
} finally {
    # All files/registry entries belong to this disposable runner. Do not
    # force-kill processes, auto-dismiss security prompts, uninstall or
    # remove files while a normal installer may still be active.
    if($app -and !$app.HasExited) {try {SaveSnapshot $app 'final-old-state'} catch {}}
    if($setupProcess -and !$setupProcess.HasExited) {try {[RDSetupFixture]::Snapshot($setupProcess) | Set-Content -LiteralPath (Join-Path $evidence 'final-wizard-state.txt') -Encoding UTF8} catch {}}
}

