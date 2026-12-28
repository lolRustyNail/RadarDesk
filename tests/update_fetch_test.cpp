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
        r.attribute(QNetworkRequest::AuthenticationReuseAttribute).toInt()==QNetworkRequest::Manual&&
        r.attribute(QNetworkRequest::CookieLoadControlAttribute).toInt()==QNetworkRequest::Manual&&
        r.attribute(QNetworkRequest::CookieSaveControlAttribute).toInt()==QNetworkRequest::Manual&&
        !r.hasRawHeader("Authorization")&&!r.hasRawHeader("Proxy-Authorization");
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
        const auto metadata=waitFor([&](Fetch::Done done){f.metadata(std::move(done));},&f);
        check(metadata.done&&!metadata.ok&&mock->urls.size()==1&&mock->urls[0]==Releases,"metadata refuses even official asset redirects");
    }
    {
        auto manager=std::make_unique<MockManager>();auto *mock=manager.get();mock->replies.enqueue({200,{}, {},-1,true});Fetch f(nullptr,std::move(manager));
        const auto refused=waitFor([&](Fetch::Done done){f.installer(r,temp.filePath("proxy.exe"),std::move(done));QTimer::singleShot(0,mock,[mock]{mock->fakeProxyAuth();});},&f);
        check(refused.done&&!refused.ok&&!f.busy()&&refused.error.contains(QStringLiteral("代理要求认证"))&&mock->proxyCredentialsUntouched&&mock->manualOnly&&mock->urls.size()==1&&!QFileInfo::exists(temp.filePath("proxy.exe")),"proxy authentication denied without credentials or output");
    }
    qInfo()<<"UPDATE FETCH checks"<<count<<(success?"ALL PASS":"FAIL");return success?0:1;
}
