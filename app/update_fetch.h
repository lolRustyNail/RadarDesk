#pragma once
// SPDX-License-Identifier: MIT
#include "core/update_release.h"
#include <QNetworkAccessManager>
#include <QAuthenticator>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QNetworkProxy>
#include <QSslSocket>
#include <QSaveFile>
#include <QTimer>
#include <QFileInfo>
#include <functional>
#include <memory>
#include <utility>

namespace rd::updates {
// The Windows package explicitly contains the Qt Base Schannel backend.
// No dependency on an ambient OpenSSL installation or alternate backend.
inline bool nativeTlsReady(){
#ifdef Q_OS_WIN
    const auto name=QStringLiteral("schannel");
    if(!QSslSocket::availableBackends().contains(name))return false;
    if(QSslSocket::activeBackend()!=name&&!QSslSocket::setActiveBackend(name))return false;
    return QSslSocket::activeBackend()==name&&QSslSocket::supportsSsl();
#else
    return QSslSocket::supportsSsl();
#endif
}
// The only public network entry points construct URLs from a fixed public
// repository or an already validated release. No user-supplied URL or token.
class Transport {
public:
    using Done=std::function<void(bool,QByteArray,QString)>;
    using Checked=std::function<void(Check)>;
    using Progress=std::function<void(qint64,qint64)>;
    virtual ~Transport()=default;
    virtual bool busy()const=0;
    virtual void metadata(const QString &current,Checked done)=0;
    virtual void manifest(const Release &r,Done done)=0;
    virtual void installer(const Release &r,const QString &trustedOutput,Done done,Progress progress={})=0;
    virtual void cancel(const QString &why=QStringLiteral("已取消更新请求"))=0;
};
class Fetch final : public QObject, public Transport {
public:
    explicit Fetch(QObject *parent=nullptr,std::unique_ptr<QNetworkAccessManager> manager={})
        :QObject(parent),fixtureTransport_(bool(manager)),nam_(manager?std::move(manager):std::make_unique<QNetworkAccessManager>()),timer_(this),hash_(QCryptographicHash::Sha256){
        timer_.setSingleShot(true);
        connect(&timer_,&QTimer::timeout,this,[this]{cancel(QStringLiteral("更新下载超时"));});
        // Do not reuse any cookies, credentials, or authorization headers.
        connect(nam_.get(),&QNetworkAccessManager::authenticationRequired,this,[this](QNetworkReply *reply,QAuthenticator *){
            if(reply==reply_)finish(false,QStringLiteral("更新服务器要求认证，已拒绝"));
        });
        connect(nam_.get(),&QNetworkAccessManager::proxyAuthenticationRequired,this,[this](const QNetworkProxy &,QAuthenticator *){
            if(reply_)finish(false,QStringLiteral("更新代理要求认证，已拒绝"));
        });
    }
    ~Fetch() override {done_={};stopReply();if(file_)file_->cancelWriting();}
    bool busy()const override{return bool(done_);}
    void metadata(const QString &current,Checked done) override{
        if(!tlsReady()){done({false,{},QStringLiteral("Windows Schannel TLS 后端不可用")});return;}
        startRaw(Releases,MetadataLimit,false,[this,current,done=std::move(done)](bool ok,QByteArray bytes,QString error){
            if(!ok){done({false,{},error});return;}
            done(feedReason_.isEmpty()?select(bytes,current):selectFeed(bytes,current,feedReason_));
        });
    }
    void manifest(const Release &r,Done done) override{
        if(!validAsset(r,r.manifest,false)||!tlsReady()){done(false,{},QStringLiteral("非法更新清单资产"));return;}
        startRaw(r.manifest.url,ManifestLimit,true,std::move(done),{},r.manifest.size,r.manifest.hash);
    }
    void installer(const Release &r,const QString &trustedOutput,Done done,Progress progress={}) override{
        if(!validAsset(r,r.installer,true)||trustedOutput.isEmpty()||!tlsReady()){done(false,{},QStringLiteral("非法安装包资产"));return;}
        startRaw(r.installer.url,InstallerLimit,true,std::move(done),trustedOutput,r.installer.size,r.installer.hash,std::move(progress));
    }
    void cancel(const QString &why=QStringLiteral("已取消更新请求")) override{if(busy())finish(false,why);}
private:
    const bool fixtureTransport_;
    QString feedReason_;
    bool tlsReady()const{return fixtureTransport_||nativeTlsReady();}
    std::unique_ptr<QNetworkAccessManager> nam_;QTimer timer_;QNetworkReply *reply_=nullptr;std::unique_ptr<QSaveFile> file_;
    QCryptographicHash hash_;QByteArray data_;QString output_,expectedHash_;Done done_;Progress progress_;
    qint64 limit_=0,expected_=-1,received_=0,redirectBytes_=0;int hops_=0;bool redirect_=false;
    void startRaw(const QUrl &u,qint64 limit,bool redirect,Done done,const QString &output={},qint64 expected=-1,const QString &expectedHash={},Progress progress={}){
        if(busy()){done(false,{},QStringLiteral("已有更新请求"));return;}
        if(limit<1||limit>InstallerLimit||expected>limit||(expected>0&&!validSha(expectedHash))||
           (!output.isEmpty()&&(expected<=0||QFileInfo::exists(output)||!QFileInfo(output).isAbsolute()))){
            done(false,{},QStringLiteral("更新下载参数无效"));return;
        }
        feedReason_.clear();
        redirect_=redirect;limit_=limit;expected_=expected;expectedHash_=expectedHash;hops_=0;received_=0;redirectBytes_=0;
        data_.clear();hash_.reset();output_=output;done_=std::move(done);progress_=std::move(progress);
        if(!output.isEmpty()){
            file_=std::make_unique<QSaveFile>(output);file_->setDirectWriteFallback(false);
            if(!file_->open(QIODevice::WriteOnly)){finish(false,QStringLiteral("无法创建独立临时安装包"));return;}
        }
        timer_.start(output_.isEmpty()?60000:10*60*1000);request(u);
    }
    void stopReply(){if(reply_){auto *r=reply_;reply_=nullptr;disconnect(r,nullptr,this,nullptr);if(r->isRunning())r->abort();r->deleteLater();}}
    void finish(bool ok,const QString &err){
        timer_.stop();stopReply();if(file_){if(!ok)file_->cancelWriting();file_.reset();}
        auto cb=std::move(done_);done_={};progress_={};auto data=std::move(data_);
        if(cb)cb(ok,ok?std::move(data):QByteArray{},err);
    }
    void request(const QUrl &u){
        QNetworkRequest q(u);q.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        q.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,QNetworkRequest::Manual);
        q.setAttribute(QNetworkRequest::CookieLoadControlAttribute,QNetworkRequest::Manual);
        q.setAttribute(QNetworkRequest::CookieSaveControlAttribute,QNetworkRequest::Manual);
        q.setRawHeader("User-Agent","RadarDesk-update");q.setRawHeader("Accept-Encoding","identity");q.setTransferTimeout(20000);
        if(u==Releases){
            q.setRawHeader("Accept","application/vnd.github+json");
            q.setRawHeader("X-GitHub-Api-Version","2022-11-28");
        }else if(u==ReleaseFeed)q.setRawHeader("Accept","application/atom+xml");
        reply_=nam_->get(q);reply_->setReadBufferSize(64*1024);auto *r=reply_;
        connect(r,&QNetworkReply::metaDataChanged,this,[this,r]{
            if(r!=reply_)return;
            if(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()!=200)return;
            bool valid=false;const auto bytes=r->header(QNetworkRequest::ContentLengthHeader).toLongLong(&valid);
            if(valid&&(bytes<0||bytes>limit_||(expected_>0&&bytes!=expected_)))finish(false,QStringLiteral("服务器声明的更新大小不符"));
        });
        connect(r,&QNetworkReply::readyRead,this,[this,r]{if(r==reply_)drain(r);});
        connect(r,&QNetworkReply::finished,this,[this,r]{
            if(r!=reply_)return;
            drain(r);
            if(r!=reply_)return;
            const int code=r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // One repository-specific, read-only fallback within the same deadline.
            // A failed installer or manifest must never take this route.
            if(!redirect_&&r->url()==Releases&&(code==403||code==429)){
                const bool limited=code==429||r->rawHeader("X-RateLimit-Remaining")=="0"||r->hasRawHeader("Retry-After");
                feedReason_=(limited?QStringLiteral("GitHub API 请求次数受限（HTTP %1）"):
                                     QStringLiteral("GitHub API 拒绝访问（HTTP %1）")).arg(code);
                // No failed API body may become part of the advisory feed.
                // Deliberately do not restart timer_: both requests share the deadline.
                stopReply();data_.clear();hash_.reset();received_=0;redirectBytes_=0;
                request(ReleaseFeed);return;
            }
            if(code>=300&&code<400){
                const auto target=r->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();const QUrl next=r->url().resolved(target);
                if(!redirect_||target.isEmpty()||!allowedRedirect(next)||++hops_>4||received_!=0){finish(false,QStringLiteral("拒绝非授权重定向"));return;}
                stopReply();redirectBytes_=0;request(next);return;
            }
            if(code!=200||r->error()!=QNetworkReply::NoError){
                const QString issue=r->error()==QNetworkReply::TimeoutError?QStringLiteral("连接或下载超时"):
                    code>0&&code!=200?QStringLiteral("请求失败（HTTP %1）").arg(code):QStringLiteral("网络连接失败");
                finish(false,feedReason_.isEmpty()?QStringLiteral("更新服务器")+issue:feedReason_+QStringLiteral("，公开发布记录")+issue);
                return;
            }
            if(received_<1||(expected_>0&&(received_!=expected_||QString::fromLatin1(hash_.result().toHex())!=expectedHash_))){finish(false,QStringLiteral("下载长度或 SHA-256 不匹配"));return;}
            if(file_&&!file_->commit()){finish(false,QStringLiteral("无法保存已校验的安装包"));return;}
            finish(true,{});
        });
    }
    void drain(QNetworkReply *r){
        const int code=r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(code==0)return; // HTTP metadata precedes a body; never discard successful payload while waiting.
        while(r==reply_&&r->bytesAvailable()>0){
            const QByteArray chunk=r->read(64*1024);if(chunk.isEmpty())break;
            if(code!=200){redirectBytes_+=chunk.size();if(redirectBytes_>64*1024){finish(false,QStringLiteral("服务器异常应答过大"));return;}continue;}
            if(chunk.size()>limit_-received_||(expected_>0&&chunk.size()>expected_-received_)){finish(false,QStringLiteral("更新文件超出允许大小"));return;}
            received_+=chunk.size();hash_.addData(chunk);
            if(file_){if(file_->write(chunk)!=chunk.size()){finish(false,QStringLiteral("安装包写入失败"));return;}}
            else data_.append(chunk);
        }
        if(progress_&&r==reply_)progress_(received_,expected_);
    }
};
} // namespace rd::updates
