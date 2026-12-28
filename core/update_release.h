#pragma once
// SPDX-License-Identifier: MIT
#include <QByteArray>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QXmlStreamReader>
#include <optional>
#include <tuple>
#include <cmath>

namespace rd::updates {
constexpr qint64 MetadataLimit=2*1024*1024, ManifestLimit=16*1024, InstallerLimit=256LL*1024*1024;
inline const QString Repo=QStringLiteral("lolRustyNail/RadarDesk");
inline const QString ReleasePage=QStringLiteral("https://github.com/")+Repo+QStringLiteral("/releases");
inline const QUrl ReleaseFeed=QUrl(ReleasePage+QStringLiteral(".atom"));
inline const QUrl Releases=QUrl(QStringLiteral("https://api.github.com/repos/lolRustyNail/RadarDesk/releases?per_page=30"));
struct Version {
    int major=0, minor=0, patch=0; bool preview=false; QString text;
    auto rank() const { return std::tuple{major,minor,patch,!preview}; }
};
inline std::optional<Version> version(const QString &s) {
    static const QRegularExpression re(QStringLiteral("^(0|[1-9][0-9]{0,5})\\.(0|[1-9][0-9]{0,5})\\.(0|[1-9][0-9]{0,5})(-preview)?$"));
    const auto m=re.match(s);
    if(!m.hasMatch()||m.captured(0)!=s) return {};
    return Version{m.captured(1).toInt(),m.captured(2).toInt(),m.captured(3).toInt(),!m.captured(4).isEmpty(),s};
}
inline QString setupName(const Version &v){return QStringLiteral("RadarDesk-%1-windows-x64-setup.exe").arg(v.text);}
inline QString manifestName(const Version &v){return QStringLiteral("RadarDesk-%1-windows-x64-update.json").arg(v.text);}
inline QUrl assetUrl(const Version &v,const QString &name){return QUrl(QStringLiteral("https://github.com/%1/releases/download/v%2/%3").arg(Repo,v.text,name));}
inline bool validSha(const QString &s){static const QRegularExpression re(QStringLiteral("^[0-9a-f]{64}$"));return s.size()==64&&re.match(s).hasMatch();}
inline qint64 boundedSize(const QJsonValue &v,qint64 max){if(!v.isDouble())return -1;const auto n=v.toDouble();if(!std::isfinite(n)||n<1||n>max||std::floor(n)!=n)return -1;return qint64(n);}
inline bool exactUrl(const QJsonValue &val,const QUrl &u){return val.isString()&&val.toString().toUtf8()==u.toEncoded(QUrl::FullyEncoded);}
inline bool allowedRedirect(const QUrl &u){
    return u.isValid()&&u.scheme()==QStringLiteral("https")&&u.userInfo().isEmpty()&&!u.hasFragment()&&(u.port(-1)==-1||u.port(-1)==443)&&!u.path().isEmpty()&&
        (u.host()==QStringLiteral("release-assets.githubusercontent.com")||u.host()==QStringLiteral("objects.githubusercontent.com"));
}
struct Asset{QString name; QUrl url; qint64 size=-1; QString hash;};
struct Release{Version ver;QString tag,notes;Asset installer,manifest;};
inline std::optional<Asset> readAsset(const QJsonArray &a,const Version &v,const QString &name,qint64 limit){
    std::optional<Asset> found;
    for(const auto &x:a){
        if(!x.isObject())continue;
        const auto o=x.toObject();
        if(o.value("name").toString()!=name)continue;
        if(found||!o.value("name").isString()||o.value("state").toString()!=QStringLiteral("uploaded"))return {};
        const auto digest=o.value("digest").toString();const auto size=boundedSize(o.value("size"),limit);const auto url=assetUrl(v,name);
        if(!digest.startsWith(QStringLiteral("sha256:"))||!validSha(digest.mid(7))||size<1||!exactUrl(o.value("browser_download_url"),url))return {};
        found=Asset{name,url,size,digest.mid(7)};
    }return found;
}
// An Atom entry identifies a version only. It cannot supply trusted assets.
struct Advisory { QString reason; std::optional<Version> newer; };
struct Check{bool parsed=false;std::optional<Release> release;QString error;std::optional<Advisory> advisory={};};
inline Check selectFeed(const QByteArray &bytes,const QString &current,const QString &reason){
    const Check invalid{false,{},reason+QStringLiteral("，无法核对公开发布记录")};
    const auto cv=version(current);
    if(!cv||bytes.isEmpty()||bytes.size()>MetadataLimit)return invalid;
    QXmlStreamReader xml(bytes);
    const QString atom=QStringLiteral("http://www.w3.org/2005/Atom");
    const QString prefix=ReleasePage+QStringLiteral("/tag/v");
    while(!xml.atEnd()&&!xml.isStartElement()){
        if(xml.readNext()==QXmlStreamReader::DTD)return invalid;
    }
    if(xml.namespaceUri()!=atom||xml.name()!=u"feed")return invalid;
    bool identified=false;
    int entries=0;
    QSet<QString> seen;
    std::optional<Version> newer;
    while(xml.readNextStartElement()){
        if(xml.namespaceUri()==atom&&xml.name()==u"id"){
            if(identified||xml.readElementText()!=QStringLiteral("tag:github.com,2008:")+ReleasePage)return invalid;
            identified=true;
        }else if(xml.namespaceUri()==atom&&xml.name()==u"entry"){
            if(++entries>30)return invalid;
            QString href;bool sawAlternate=false;
            while(xml.readNextStartElement()){
                if(xml.namespaceUri()==atom&&xml.name()==u"link"&&xml.attributes().value("rel")==u"alternate"){
                    if(sawAlternate)return invalid;
                    sawAlternate=true;
                    href=xml.attributes().value("href").toString();
                }
                xml.skipCurrentElement();
            }
            if(!sawAlternate||!href.startsWith(prefix))return invalid;
            const auto v=version(href.mid(prefix.size()));
            if(!v||seen.contains(v->text))return invalid;
            seen.insert(v->text);
            if((cv->preview||!v->preview)&&v->rank()>cv->rank()&&(!newer||newer->rank()<v->rank()))
                newer=v;
        }else xml.skipCurrentElement();
    }
    while(!xml.atEnd())xml.readNext();
    if(xml.hasError()||!identified||seen.isEmpty())return invalid;
    return {true,{},{},Advisory{reason,newer}};
}
inline Check select(const QByteArray &bytes,const QString &current){
    const auto cv=version(current);
    if(!cv||bytes.isEmpty()||bytes.size()>MetadataLimit)return {false,{},QStringLiteral("版本或发布数据无效")};
    QJsonParseError pe;const auto doc=QJsonDocument::fromJson(bytes,&pe);
    if(pe.error!=QJsonParseError::NoError||!doc.isArray()||doc.array().size()>30)return {false,{},QStringLiteral("GitHub 发布数据格式不符合预期")};
    std::optional<Release> best;std::optional<Version> newest;QSet<QString> tags;
    for(const auto &x:doc.array()){
        if(!x.isObject())continue;
        const auto o=x.toObject();
        if(!o.value("tag_name").isString()||!o.value("draft").isBool()||!o.value("prerelease").isBool()||o.value("draft").toBool())continue;
        const QString tag=o.value("tag_name").toString();if(!tag.startsWith('v'))continue;
        const auto v=version(tag.mid(1));
        if(!v||v->rank()<=cv->rank()||(!cv->preview&&v->preview)||o.value("prerelease").toBool()!=v->preview)continue;
        if(tags.contains(tag))return {false,{},QStringLiteral("重复发布标签，拒绝歧义更新")};
        tags.insert(tag);
        if(!newest||newest->rank()<v->rank())newest=*v;
        if(!o.value("assets").isArray()||o.value("assets").toArray().size()>100)continue;
        const auto a=o.value("assets").toArray();const auto i=readAsset(a,*v,setupName(*v),InstallerLimit);const auto m=readAsset(a,*v,manifestName(*v),ManifestLimit);
        if(!i||!m)continue;
        if(!best||best->ver.rank()<v->rank())best=Release{*v,tag,o.value("body").toString().left(6000),*i,*m};
    }
    // Refuse an older complete release when the highest eligible release is incomplete.
    if(newest&&(!best||best->ver.rank()!=newest->rank()))return {false,{},QStringLiteral("较新版本未提供完整校验安装包，请稍后再试")};
    return {true,best,{}};
}
inline bool bytesMatch(const QByteArray &b,const Asset &a){return qint64(b.size())==a.size&&QString::fromLatin1(QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex())==a.hash;}
inline bool validateManifest(const QByteArray &b,const Release &r){
    if(b.size()>ManifestLimit||!bytesMatch(b,r.manifest))return false;
    QJsonParseError e;const auto d=QJsonDocument::fromJson(b,&e);if(e.error!=QJsonParseError::NoError||!d.isObject())return false;
    const auto o=d.object();
    return o.size()==8&&boundedSize(o.value("schema"),1)==1&&o.value("productVersion").toString()==r.ver.text&&o.value("tag").toString()==r.tag&&o.value("platform").toString()==QStringLiteral("windows")&&o.value("architecture").toString()==QStringLiteral("x64")&&o.value("asset").toString()==r.installer.name&&boundedSize(o.value("size"),InstallerLimit)==r.installer.size&&o.value("sha256").toString()==r.installer.hash&&validSha(r.installer.hash);
}
inline bool validAsset(const Release &r,const Asset &a,bool isInstaller){
    const auto v=version(r.ver.text);const auto expected=isInstaller?setupName(r.ver):manifestName(r.ver);
    return v&&v->rank()==r.ver.rank()&&r.tag==QStringLiteral("v")+r.ver.text&&a.name==expected&&a.url==assetUrl(r.ver,expected)&&a.size>=1&&a.size<=(isInstaller?InstallerLimit:ManifestLimit)&&validSha(a.hash);
}
} // namespace rd::updates
