// SPDX-License-Identifier: MIT
#include "app/update_fetch.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QQueue>
#include <QDebug>
#include <cstring>
using namespace rd::updates;
namespace {
int count=0;bool success=true;
void check(bool v,const char *label){++count;qInfo().noquote()<<(v?"PASS":"FAIL")<<label;success&=v;}
struct ReplySpec { int code=200; QByteArray body; QUrl redirect; qint64 length=-1; bool hold=false; };
class MockReply final:public QNetworkReply {
public:
    MockReply(const QNetworkRequest &r,ReplySpec s,QObject *parent):QNetworkReply(parent),spec_(std::move(s)){
        setRequest(r);setUrl(r.url());setOperation(QNetworkAccessManager::GetOperation);open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        QTimer::singleShot(0,this,[this]{
            if(isFinished()||spec_.hold)return;
            setAttribute(QNetworkRequest::HttpStatusCodeAttribute,spec_.code);
            if(spec_.length>=0)setHeader(QNetworkRequest::ContentLengthHeader,spec_.length);
            if(!spec_.redirect.isEmpty())setAttribute(QNetworkRequest::RedirectionTargetAttribute,spec_.redirect);
            emit metaDataChanged();if(isFinished())return;
            if(!spec_.body.isEmpty())emit readyRead();
            if(isFinished())return;
            setFinished(true);emit finished();
        });
    }
    void abort() override {if(isFinished())return;setError(QNetworkReply::OperationCanceledError,QStringLiteral("mock abort"));setFinished(true);emit finished();}
    qint64 bytesAvailable()const override{return spec_.body.size()-pos_+QIODevice::bytesAvailable();}
protected:
    qint64 readData(char *ptr,qint64 max) override{const auto n=qMin(max,qint64(spec_.body.size()-pos_));if(n<=0)return -1;std::memcpy(ptr,spec_.body.constData()+pos_,size_t(n));pos_+=n;return n;}
private:ReplySpec spec_;qint64 pos_=0;
};
class MockManager final:public QNetworkAccessManager {
public:QQueue<ReplySpec> replies;QList<QUrl> urls;bool manualOnly=true;
    bool proxyCredentialsUntouched=false;
    void fakeProxyAuth(){QAuthenticator auth;emit proxyAuthenticationRequired(QNetworkProxy(QNetworkProxy::HttpProxy,QStringLiteral("proxy.invalid"),8080),&auth);
        proxyCredentialsUntouched=auth.user().isEmpty()&&auth.password().isEmpty();}

protected:QNetworkReply *createRequest(Operation op,const QNetworkRequest &r,QIODevice *) override{
    urls.append(r.url());manualOnly&=op==GetOperation&&r.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt()==QNetworkRequest::ManualRedirectPolicy&&
        (r.url()!=Releases||(r.rawHeader("Accept")=="application/vnd.github+json"&&r.rawHeader("X-GitHub-Api-Version")=="2022-11-28"))&&
        (r.url()!=ReleaseFeed||r.rawHeader("Accept")=="application/atom+xml")&&
        r.attribute(QNetworkRequest::AuthenticationReuseAttribute).toInt()==QNetworkRequest::Manual&&
        r.attribute(QNetworkRequest::CookieLoadControlAttribute).toInt()==QNetworkRequest::Manual&&
        r.attribute(QNetworkRequest::CookieSaveControlAttribute).toInt()==QNetworkRequest::Manual&&
        !r.hasRawHeader("Authorization")&&!r.hasRawHeader("Proxy-Authorization")&&!r.hasRawHeader("Cookie");
    if(replies.isEmpty())return new MockReply(r,{500,{}, {},0,false},this);
    return new MockReply(r,replies.dequeue(),this);
}
};
QString sha(const QByteArray &b){return QString::fromLatin1(QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex());}
Release release(const QByteArray &payload){const auto v=*version("0.10.6-preview");return {v,"v"+v.text,{}, {setupName(v),assetUrl(v,setupName(v)),payload.size(),sha(payload)}, {}};}
struct Outcome{bool done=false,ok=false;QByteArray bytes;QString error;};
Outcome waitFor(const std::function<void(Fetch::Done)> &call,Fetch *f=nullptr,bool cancel=false){Outcome out;QEventLoop loop;QTimer timeout;timeout.setSingleShot(true);QObject::connect(&timeout,&QTimer::timeout,&loop,&QEventLoop::quit);timeout.start(1500);
    call([&](bool ok,QByteArray bytes,QString error){out={true,ok,std::move(bytes),std::move(error)};loop.quit();});
    if(cancel&&f)QTimer::singleShot(1,&loop,[f]{f->cancel();});
    if(!out.done)loop.exec();
    if(!out.done&&f)f->cancel();
    return out;}
}
int main(int argc,char **argv){QCoreApplication app(argc,argv);
    const QByteArray bytes(130000,'a');const auto r=release(bytes);QTemporaryDir temp;check(temp.isValid(),"unique temporary test directory");
    if(!temp.isValid())return 1;
    auto run=[&](QList<ReplySpec> specs,const QString &filename){
        auto manager=std::make_unique<MockManager>();auto *mock=manager.get();for(const auto &s:specs)mock->replies.enqueue(s);Fetch f(nullptr,std::move(manager));
        const auto out=waitFor([&](Fetch::Done done){f.installer(r,temp.filePath(filename),std::move(done));},&f);
        return std::tuple{out,mock->urls,mock->manualOnly};
    };
    auto [out,urls,manual]=run({{302,"redirect",QUrl("https://release-assets.githubusercontent.com/signed?token=fake"),8,false},{200,bytes,{},bytes.size(),false}},"ok.exe");
    QFile okFile(temp.filePath("ok.exe"));check(out.done&&out.ok&&okFile.open(QIODevice::ReadOnly)&&okFile.readAll()==bytes&&urls.size()==2&&urls[0]==r.installer.url&&allowedRedirect(urls[1])&&manual,"actual streaming QSaveFile and allowed redirect, exact bytes");
    okFile.close();
    auto [bad,wrongUrls,wrongManual]=run({{302,{},QUrl("https://evil.invalid/file.exe"),0,false}},"redirect.exe");
    check(bad.done&&!bad.ok&&wrongUrls.size()==1&&wrongManual&&!QFileInfo::exists(temp.filePath("redirect.exe")),"reject wrong redirect, no output, no second request");
    auto [tampered,tamperUrls,tamperManual]=run({{200,QByteArray(bytes.size(),'b'),{},bytes.size(),false}},"tampered.exe");
    check(tampered.done&&!tampered.ok&&tamperUrls.size()==1&&tamperManual&&!QFileInfo::exists(temp.filePath("tampered.exe")),"reject digest mismatch after streamed payload");
    auto [truncated,truncatedUrls,truncatedManual]=run({{200,bytes.left(500),{},-1,false}},"truncated.exe");
    check(truncated.done&&!truncated.ok&&truncatedUrls.size()==1&&truncatedManual&&!QFileInfo::exists(temp.filePath("truncated.exe")),"reject truncated payload without Content-Length");
    auto [large,largeUrls,largeManual]=run({{200,bytes+"!",{},-1,false}},"large.exe");
    check(large.done&&!large.ok&&largeUrls.size()==1&&largeManual&&!QFileInfo::exists(temp.filePath("large.exe")),"reject stream beyond expected size");
    auto [header,headerUrls,headerManual]=run({{200,{}, {},bytes.size()+1,false}},"header.exe");
    check(header.done&&!header.ok&&headerUrls.size()==1&&headerManual&&!QFileInfo::exists(temp.filePath("header.exe")),"reject oversized declared response before body");
    {
        auto manager=std::make_unique<MockManager>();auto *mock=manager.get();mock->replies.enqueue({200,{}, {},-1,true});Fetch f(nullptr,std::move(manager));
        const auto cancel=waitFor([&](Fetch::Done done){f.installer(r,temp.filePath("cancel.exe"),std::move(done));},&f,true);
        check(cancel.done&&!cancel.ok&&!f.busy()&&!QFileInfo::exists(temp.filePath("cancel.exe"))&&mock->urls.size()==1,"cancel active stream removes temporary output");
    }
    {
        auto manager=std::make_unique<MockManager>();auto *mock=manager.get();mock->replies.enqueue({302,{},QUrl("https://release-assets.githubusercontent.com/anything"),0,false});Fetch f(nullptr,std::move(manager));
        auto query=[&](const QString &current="0.10.6-preview"){
            Check result;
            const auto completed=waitFor([&](Fetch::Done done){
                f.metadata(current,[&,done](Check reply){result=std::move(reply);done(result.parsed,{},result.error);});
            },&f);
            check(completed.done&&!f.busy(),"metadata completes without pending requests");
            return result;
        };
        check(!query().parsed&&mock->urls==QList<QUrl>{Releases},"metadata refuses even official asset redirects");
        // The observed public GitHub Atom shape, with synthetic notes and versions.
        const QByteArray feed=R"(<?xml version="1.0" encoding="UTF-8"?>
        <feed xmlns="http://www.w3.org/2005/Atom" xmlns:media="http://search.yahoo.com/mrss/" xml:lang="en-US">
            <id>tag:github.com,2008:https://github.com/lolRustyNail/RadarDesk/releases</id>
            <link type="text/html" rel="alternate" href="https://github.com/lolRustyNail/RadarDesk/releases"/>
            <link type="application/atom+xml" rel="self" href="https://github.com/lolRustyNail/RadarDesk/releases.atom"/>
            <entry><id>tag:github.com,2008:Repository/1512611596/v0.10.7-preview</id>
            <link rel="alternate" type="text/html" href="https://github.com/lolRustyNail/RadarDesk/releases/tag/v0.10.7-preview"/>
            <title>Synthetic release</title><content type="html">&lt;a href="https://evil.invalid/asset.exe"&gt;ignored notes&lt;/a&gt;</content>
            <author><name>fixture</name></author></entry></feed>)";
        mock->urls.clear();
        mock->replies.enqueue({403,"denied",{}});
        mock->replies.enqueue({200,feed,{}});
        const auto restricted=query();
        check(restricted.parsed&&!restricted.release&&restricted.advisory&&restricted.advisory->reason.contains("403")&&
              restricted.advisory->newer&&restricted.advisory->newer->text=="0.10.7-preview"&&
              mock->manualOnly&&mock->urls==QList<QUrl>{Releases,ReleaseFeed},
              "403 retries only the public feed and never creates downloadable assets");
        mock->replies.enqueue({429,{},{}});
        mock->replies.enqueue({200,feed,{}});
        const auto limited=query("0.10.6");
        check(limited.parsed&&limited.advisory&&!limited.advisory->newer&&!limited.release&&limited.advisory->reason.contains("429"),
              "rate-limited stable builds ignore previews");
        mock->replies.enqueue({200,"[]",{}});
        const auto recovered=query();
        check(recovered.parsed&&!recovered.advisory,"fresh API results after a fallback");
        const auto dtd=QByteArray(feed).replace("<feed ","<!DOCTYPE feed><feed ");
        const auto duplicateAlternate=QByteArray(feed).replace("<entry><id>", "<entry><link rel=\"alternate\" href=\"\"/><id>");
        const auto duplicateTag=QByteArray(feed).replace("</feed>","<entry><link rel=\"alternate\" href=\"https://github.com/lolRustyNail/RadarDesk/releases/tag/v0.10.7-preview\"/></entry></feed>");
        for(const auto &invalid:{QByteArray("[]"),QByteArray(feed).replace("github.com/","evil.invalid/"),
                                QByteArray(feed).replace("tag/v","tag/other/v"),feed+feed,dtd,
                                duplicateAlternate,duplicateTag,QByteArray(feed).replace("v0.10.7-preview\"/>","v0.10.7-preview?unsafe=1\"/>"),
                                QByteArray(MetadataLimit+1,'x')}){
            check(!selectFeed(invalid,"0.10.6-preview","403").parsed,"reject unrelated or malformed public records");
        }
        mock->urls.clear();
        mock->replies.enqueue({403,{},{}});
        mock->replies.enqueue({403,{},{}});
        const auto blocked=query();
        check(!blocked.parsed&&blocked.error.contains("403")&&mock->urls.size()==2,"second rejection stops without a loop");
        mock->replies.enqueue({403,{},{}});
        mock->replies.enqueue({302,{},QUrl("https://example.invalid")});
        check(!query().parsed&&mock->urls.size()==4,"feed redirects are forbidden");
        mock->urls.clear();
        mock->replies.enqueue({403,QByteArray(65537,'x'),{}});
        check(!query().parsed&&mock->urls==QList<QUrl>{Releases},"oversized error body stops before fallback");
        mock->urls.clear();
        mock->replies.enqueue({403,"not XML",{}});
        mock->replies.enqueue({200,QByteArray(MetadataLimit+1,'x'),{}});
        check(!query().parsed&&mock->urls==QList<QUrl>{Releases,ReleaseFeed},"fallback shares metadata size bounds");
        mock->urls.clear();
        mock->replies.enqueue({403,{},{}});mock->replies.enqueue({200,{}, {},-1,true});
        Check interrupted;
        const auto canceled=waitFor([&](Fetch::Done done){
            f.metadata("0.10.6-preview",[&interrupted,done](Check reply){interrupted=std::move(reply);done(interrupted.parsed,{},interrupted.error);});
            QTimer::singleShot(50,&f,[&f]{f.cancel();});
        },&f);
        check(canceled.done&&!interrupted.parsed&&!interrupted.release&&!interrupted.advisory&&!f.busy()&&
              mock->urls==QList<QUrl>{Releases,ReleaseFeed},"cancel during delayed feed terminates the same query without an advisory");
        mock->urls.clear();
        mock->replies.enqueue({403,{},{}});mock->replies.enqueue({200,{}, {},-1,true});
        Check auth;
        const auto refused=waitFor([&](Fetch::Done done){
            f.metadata("0.10.6-preview",[&auth,done](Check reply){auth=std::move(reply);done(auth.parsed,{},auth.error);});
            QTimer::singleShot(50,mock,[mock]{mock->fakeProxyAuth();});
        },&f);
        check(refused.done&&!auth.parsed&&!auth.release&&!auth.advisory&&!f.busy()&&mock->proxyCredentialsUntouched&&
              mock->manualOnly&&mock->urls==QList<QUrl>{Releases,ReleaseFeed},"feed refuses proxy authentication without credentials");
        mock->replies.enqueue({200,"[]",{}});
        check(query().parsed&&!f.busy(),"verified API path can recover after canceled/denied advisory");
    }
    auto [denied,deniedUrls,deniedManual]=run({{403,"denied",{}}},"denied.exe");
    check(!denied.ok&&deniedUrls.size()==1&&deniedManual&&!QFileInfo::exists(temp.filePath("denied.exe")),
          "installer 403 never falls back to a feed");
    {
        Release withManifest=r;const QByteArray manifestBytes="fixture";
        withManifest.manifest={manifestName(r.ver),assetUrl(r.ver,manifestName(r.ver)),manifestBytes.size(),sha(manifestBytes)};
        auto manager=std::make_unique<MockManager>();auto *mock=manager.get();
        mock->replies.enqueue({403,"denied",{}});
        Fetch f(nullptr,std::move(manager));
        const auto deniedManifest=waitFor([&](Fetch::Done done){f.manifest(withManifest,std::move(done));},&f);
        check(deniedManifest.done&&!deniedManifest.ok&&!f.busy()&&mock->manualOnly&&
              mock->urls==QList<QUrl>{withManifest.manifest.url},"manifest 403 never falls back to a feed");
    }
    {
        auto manager=std::make_unique<MockManager>();auto *mock=manager.get();mock->replies.enqueue({200,{}, {},-1,true});Fetch f(nullptr,std::move(manager));
        const auto refused=waitFor([&](Fetch::Done done){f.installer(r,temp.filePath("proxy.exe"),std::move(done));QTimer::singleShot(0,mock,[mock]{mock->fakeProxyAuth();});},&f);
        check(refused.done&&!refused.ok&&!f.busy()&&refused.error.contains(QStringLiteral("代理要求认证"))&&mock->proxyCredentialsUntouched&&mock->manualOnly&&mock->urls.size()==1&&!QFileInfo::exists(temp.filePath("proxy.exe")),"proxy authentication denied without credentials or output");
    }
    qInfo()<<"UPDATE FETCH checks"<<count<<(success?"ALL PASS":"FAIL");return success?0:1;
}
