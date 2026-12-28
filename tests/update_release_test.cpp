// SPDX-License-Identifier: MIT
#include "core/update_release.h"
#include <QCoreApplication>
#include <QDebug>
using namespace rd::updates;
static bool ok=true;
static int count=0;
static void check(bool b,const char *msg){++count;qInfo().noquote()<<(b?"PASS":"FAIL")<<msg;ok&=b;}
static QJsonObject asset(const Version &v,const QString &name,const QByteArray &b){return {{"name",name},{"state","uploaded"},{"size",double(b.size())},{"digest",QStringLiteral("sha256:")+QString::fromLatin1(QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex())},{"browser_download_url",assetUrl(v,name).toString(QUrl::FullyEncoded)}};}
static QJsonObject release(const QString &s){const auto v=*version(s);const QByteArray exe="synthetic-not-executable";
 const auto i=asset(v,setupName(v),exe);const QJsonObject m{{"schema",1},{"productVersion",v.text},{"tag","v"+v.text},{"platform","windows"},{"architecture","x64"},{"asset",setupName(v)},{"size",double(exe.size())},{"sha256",i.value("digest").toString().mid(7)}};
 const auto payload=QJsonDocument(m).toJson(QJsonDocument::Compact);return {{"tag_name","v"+v.text},{"draft",false},{"prerelease",v.preview},{"body","<script>plain text only</script>"},{"assets",QJsonArray{i,asset(v,manifestName(v),payload)}}};}
static QByteArray json(const QJsonArray &a){return QJsonDocument(a).toJson(QJsonDocument::Compact);}
int main(int argc,char **argv){QCoreApplication app(argc,argv);
 for(const auto &v:{"00.1.2","1.02.3","1.2","1.2.3-rc1","v1.2.3","1.2.3\n","1.2.3+foo"})check(!version(v),"invalid version rejected");
 check(version("1.2.3-preview")->rank()<version("1.2.3")->rank(),"stable greater than preview of same numeric version");
 const auto r=release("0.10.6-preview");const auto selected=select(json({release("0.10.4"),r,release("0.10.7")}),"0.10.5-preview");
 check(selected.parsed&&selected.release&&selected.release->ver.text=="0.10.7","choose highest eligible release regardless of order");check(!select(json({r}),"0.10.6-preview").release,"same version ignored");check(!select(json({release("0.10.7-preview")}),"0.10.6").release,"stable excludes preview");check(select(json({release("0.10.5")}),"0.10.5-preview").release.has_value(),"equal numeric stable offered to preview");
 auto draft=release("0.10.8");draft["draft"]=true;check(!select(json({draft}),"0.10.5-preview").release,"draft ignored");
 auto assets=r["assets"].toArray();auto bad=assets[0].toObject();bad["browser_download_url"]="https://github.com/evil/RadarDesk/releases/download/v0.10.6-preview/RadarDesk-0.10.6-preview-windows-x64-setup.exe";assets.replace(0,bad);auto wrong=r;wrong["assets"]=assets;check(!select(json({wrong}),"0.10.5-preview").parsed,"wrong repository URL rejected");
 assets=r["assets"].toArray();bad=assets[0].toObject();bad.remove("digest");assets.replace(0,bad);wrong["assets"]=assets;check(!select(json({wrong,release("0.10.5")}),"0.10.5-preview").parsed,"highest missing digest refuses older compatible release");
 assets=r["assets"].toArray();bad=assets[0].toObject();bad["size"]=double(InstallerLimit)+1;assets.replace(0,bad);wrong["assets"]=assets;check(!select(json({wrong}),"0.10.5-preview").parsed,"installer limit enforced");
 assets=r["assets"].toArray();assets.append(assets[0]);wrong["assets"]=assets;check(!select(json({wrong}),"0.10.5-preview").parsed,"duplicate asset rejected");check(!select(json({r,r}),"0.10.5-preview").parsed,"duplicate tag rejected");
 const auto one=select(json({r}),"0.10.5-preview");check(one.parsed&&one.release.has_value(),"complete update selected");if(one.release){const auto &rr=*one.release;
    auto m=QJsonObject{{"schema",1},{"productVersion",rr.ver.text},{"tag",rr.tag},{"platform","windows"},{"architecture","x64"},{"asset",rr.installer.name},{"size",double(rr.installer.size)},{"sha256",rr.installer.hash}};
    auto bytes=QJsonDocument(m).toJson(QJsonDocument::Compact);check(validateManifest(bytes,rr),"manifest exact digest/fields valid");check(!validateManifest(bytes+" ",rr),"manifest changed bytes rejected");
    m["architecture"]="arm64";bytes=QJsonDocument(m).toJson(QJsonDocument::Compact);auto rr2=rr;rr2.manifest.size=bytes.size();rr2.manifest.hash=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());check(!validateManifest(bytes,rr2),"wrong arch rejected even with rehashed manifest");
    check(bytesMatch("synthetic-not-executable",rr.installer)&&!bytesMatch("tampered",rr.installer),"installer size/digest enforced");
    check(validAsset(rr,rr.installer,true)&&validAsset(rr,rr.manifest,false),"exact valid assets");auto altered=rr.installer;altered.url=QUrl("https://example.invalid/setup.exe");check(!validAsset(rr,altered,true),"transport rejects arbitrary initial URL");}
 for(const auto &s:{"http://objects.githubusercontent.com/x","https://objects.githubusercontent.com.evil.test/x","https://evil@objects.githubusercontent.com/x","https://objects.githubusercontent.com:444/x","https://objects.githubusercontent.com/x#fragment","file:///tmp/x","https://github.com/evil/x"})check(!allowedRedirect(QUrl(s)),"host/scheme/port/userinfo redirect rejected");
 check(allowedRedirect(QUrl("https://release-assets.githubusercontent.com/path?sig=fake")),"official asset redirect allowed");check(!select(QByteArray("{}"),"0.10.5-preview").parsed,"wrong JSON shape rejected");check(!select(QByteArray(MetadataLimit+1,' '),"0.10.5-preview").parsed,"oversized metadata rejected");qInfo()<<"UPDATE RELEASE checks"<<count<<(ok?"ALL PASS":"FAIL");return ok?0:1;
}
