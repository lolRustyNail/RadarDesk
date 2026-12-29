// SPDX-License-Identifier: MIT
#include "app/update_dialog.h"
#include <QApplication>
#include <QAbstractButton>
#include <QDebug>
#include <QFile>
#include <QElapsedTimer>
#include <QPointer>
#include <QQueue>
#include <QThread>
#include <cstring>
using namespace rd::updates;
namespace {
void dismissMessageBox(int response,std::function<void(QMessageBox *)> inspect={}){
    QTimer::singleShot(25,qApp,[response,inspect=std::move(inspect)]{
        for(auto *widget:QApplication::topLevelWidgets())if(auto *box=qobject_cast<QMessageBox *>(widget);box&&box->isVisible()){
            if(inspect)inspect(box);
            if(auto *button=box->button(static_cast<QMessageBox::StandardButton>(response))){button->click();return;}box->done(response);return;}
    });
}
int count=0;bool success=true;
void check(bool v,const char *label){++count;qInfo().noquote()<<(v?"PASS":"FAIL")<<label;success&=v;}
struct Fixture {
    const Version v=*version("0.10.7-preview"); const QByteArray payload;
    Asset installer,manifest;QByteArray manifestBytes,metadataBytes;
    explicit Fixture(QByteArray bytes="synthetic fixture, not an executable"):payload(std::move(bytes)){
        const auto sha=[](const QByteArray &b){return QString::fromLatin1(QCryptographicHash::hash(b,QCryptographicHash::Sha256).toHex());};
        installer={setupName(v),assetUrl(v,setupName(v)),payload.size(),sha(payload)};
        const QJsonObject m{{"schema",1},{"productVersion",v.text},{"tag","v"+v.text},{"platform","windows"},{"architecture","x64"},{"asset",installer.name},{"size",double(installer.size)},{"sha256",installer.hash}};
        manifestBytes=QJsonDocument(m).toJson(QJsonDocument::Compact);
        manifest={manifestName(v),assetUrl(v,manifestName(v)),manifestBytes.size(),sha(manifestBytes)};
        const auto a=[](const Asset &x){return QJsonObject{{"name",x.name},{"state","uploaded"},{"size",double(x.size)},{"digest","sha256:"+x.hash},{"browser_download_url",x.url.toString(QUrl::FullyEncoded)}};};
        metadataBytes=QJsonDocument(QJsonArray{QJsonObject{{"tag_name","v"+v.text},{"draft",false},{"prerelease",true},{"body","<b>plain fixture</b>"},{"assets",QJsonArray{a(installer),a(manifest)}}}}).toJson(QJsonDocument::Compact);
    }
};
class Fake final:public Transport {
public:
    Fixture data;bool tampered=false,cancelled=false,defer=false,restricted=false;int downloaded=0,metadataCalls=0;Checked pending;QString saved;
    bool busy()const override{return bool(pending);}
    void metadata(const QString &current,Checked done) override{
        ++metadataCalls;
        if(defer)pending=std::move(done);
        else if(restricted)done({true,{},{},Advisory{"HTTP 403",data.v}});
        else done(select(data.metadataBytes,current));
    }
    void manifest(const Release &,Done done) override{done(true,tampered?data.manifestBytes+"!":data.manifestBytes,{});}
    void installer(const Release &r,const QString &path,Done done,Progress p={}) override{
        ++downloaded;saved=path;QFile f(path);if(!bytesMatch(data.payload,r.installer)||!f.open(QIODevice::WriteOnly)||f.write(data.payload)!=data.payload.size()){done(false,{},"synthetic fixture failure");return;}
        f.close();if(p)p(data.payload.size(),data.payload.size());done(true,{},{});
    }
    void cancel(const QString &why) override{cancelled=true;if(pending){auto cb=std::move(pending);pending={};cb({false,{},why});}}
};
// Production Fetch through a deterministic QNetworkAccessManager; no sockets,
// public URL requests, credentials or executable bytes enter this fixture.
struct WireSpec {
    int code;
    QByteArray bytes;
    qint64 first=-1; // when nonnegative, expose only these bytes and wait
    QNetworkReply::NetworkError error=QNetworkReply::NoError;
    bool silent=false;
};
class WireReply final : public QNetworkReply {
public:
    WireReply(const QNetworkRequest &request,WireSpec spec,QObject *parent):QNetworkReply(parent),spec_(std::move(spec)){
        setRequest(request);setUrl(request.url());setOperation(QNetworkAccessManager::GetOperation);
        open(QIODevice::ReadOnly|QIODevice::Unbuffered);
        QTimer::singleShot(0,this,[this]{
            if(isFinished()||spec_.silent)return;
            setAttribute(QNetworkRequest::HttpStatusCodeAttribute,spec_.code);
            setHeader(QNetworkRequest::ContentLengthHeader,spec_.bytes.size());emit metaDataChanged();
            if(isFinished())return;
            available_=spec_.first<0?spec_.bytes.size():qMin(spec_.first,qint64(spec_.bytes.size()));
            if(available_)emit readyRead();
            if(spec_.first<0)complete();
        });
    }
    void complete(){
        if(isFinished())return;
        available_=spec_.bytes.size();if(bytesAvailable()>0)emit readyRead();
        if(isFinished())return;
        if(spec_.error!=NoError)setError(spec_.error,QStringLiteral("synthetic reply error"));
        setFinished(true);emit finished();
    }
    void abort() override{
        if(isFinished())return;
        setError(OperationCanceledError,QStringLiteral("fixture cancelled"));setFinished(true);emit finished();
    }
    qint64 bytesAvailable() const override {return available_-pos_+QIODevice::bytesAvailable();}
protected:
    qint64 readData(char *dst,qint64 n) override {
        n=qMin(n,available_-pos_);if(n<=0)return -1;
        std::memcpy(dst,spec_.bytes.constData()+pos_,size_t(n));pos_+=n;return n;
    }
private:
    WireSpec spec_;qint64 available_=0,pos_=0;
};
class WireManager final : public QNetworkAccessManager {
public:
    QQueue<WireSpec> queue;
    QPointer<WireReply> last;
    QList<QUrl> urls;
    bool manual=true;
protected:
    QNetworkReply *createRequest(Operation op,const QNetworkRequest &req,QIODevice *) override {
        urls.append(req.url());
        manual&=op==GetOperation&&req.attribute(QNetworkRequest::RedirectPolicyAttribute).toInt()==QNetworkRequest::ManualRedirectPolicy&&
            req.attribute(QNetworkRequest::AuthenticationReuseAttribute).toInt()==QNetworkRequest::Manual&&
            req.attribute(QNetworkRequest::CookieLoadControlAttribute).toInt()==QNetworkRequest::Manual&&
            req.attribute(QNetworkRequest::CookieSaveControlAttribute).toInt()==QNetworkRequest::Manual&&
            !req.hasRawHeader("Authorization")&&!req.hasRawHeader("Cookie")&&!req.hasRawHeader("Proxy-Authorization");
        last=new WireReply(req,queue.isEmpty()?WireSpec{500,{}}:queue.dequeue(),this);return last;
    }
};
bool until(const std::function<bool()> &done){
    QElapsedTimer elapsed;elapsed.start();
    while(!done()&&elapsed.elapsed()<1500){QCoreApplication::processEvents();QThread::msleep(2);}
    QCoreApplication::processEvents();return done();
}
QStringList updateFolders(){
    return QDir(QDir::tempPath()).entryList({"RadarDesk-update-*"},QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name);
}
}
int main(int argc,char **argv){QApplication app(argc,argv);app.setApplicationVersion("0.10.5-preview");app.setProperty("radarTestMode",true);
    bool idle=true;auto fake=std::make_unique<Fake>();auto *f=fake.get();
    QString written;
    {
       int saveCalls=0;bool saveResult=false,goBusyOnSave=false;
       UpdateDialog d(nullptr,[&]{return idle;},[&](QWidget *parent){++saveCalls;if(goBusyOnSave)idle=false;return parent==&d&&saveResult;},std::move(fake),false);d.show();app.processEvents();
       auto *checkButton=d.findChild<QPushButton*>("updateCheck"),*downloadButton=d.findChild<QPushButton*>("updateDownload"),*installButton=d.findChild<QPushButton*>("updateInstall");
       auto *notes=d.findChild<QPlainTextEdit*>("updateNotes");auto *status=d.findChild<QLabel*>("updateStatus");
       check(checkButton&&downloadButton&&installButton&&notes&&status,"native dialog real controls present");
       if(!checkButton||!downloadButton||!installButton||!notes||!status)return 1;
       check(!downloadButton->isEnabled()&&!installButton->isEnabled()&&f->metadataCalls==0,"no startup network or install in offline fixture");
       checkButton->click();check(f->metadataCalls==1&&downloadButton->isEnabled()&&!installButton->isEnabled()&&notes->toPlainText()=="<b>plain fixture</b>","explicit check uses plain release notes, no download");
       auto *releases=d.findChild<QPushButton*>("updateReleases");
       f->restricted=true;checkButton->click();
       check(releases&&releases->isVisible()&&status->text().contains(f->data.v.text)&&notes->toPlainText().contains("403")&&
             !downloadButton->isEnabled()&&!installButton->isEnabled()&&checkButton->isEnabled(),
             "feed advisory clears any previous download and keeps retry available");
       f->restricted=false;checkButton->click();
       check(releases&&!releases->isVisible()&&downloadButton->isEnabled(),"API recovery restores verified update flow");
       idle=false;dismissMessageBox(QMessageBox::Ok);downloadButton->click();check(f->downloaded==0&&!installButton->isEnabled(),"active measurement blocks download before it begins");idle=true;
       f->tampered=true;downloadButton->click();check(f->downloaded==0&&!installButton->isEnabled()&&status->text().contains(QStringLiteral("不匹配")),"wrong manifest rejects installer download");
       f->tampered=false;downloadButton->click();written=f->saved;
       check(f->downloaded==1&&installButton->isEnabled()&&status->text().contains(QStringLiteral("不是数字签名")),"verified download enables explicit handoff only");
       check(QFileInfo::exists(written)&&!pendingInstall,"download is local and never executes/arms install");
       idle=false;dismissMessageBox(QMessageBox::Ok);installButton->click();check(d.result()!=QDialog::Accepted&&!pendingInstall,"active measurement blocks even verified installer");idle=true;
       bool safeDefault=false;
       dismissMessageBox(QMessageBox::Cancel,[&](QMessageBox *box){safeDefault=box->defaultButton()==box->button(QMessageBox::Cancel)&&box->escapeButton()==box->button(QMessageBox::Cancel);});installButton->click();
       check(safeDefault&&saveCalls==0&&d.result()!=QDialog::Accepted&&!pendingInstall,"cancel is the default and leaves workspace and installer unmodified");
       dismissMessageBox(QMessageBox::Save);installButton->click();
       check(saveCalls==1&&d.result()!=QDialog::Accepted&&d.isVisible()&&f->downloaded==1&&installButton->isEnabled()&&QFileInfo::exists(written)&&
             status->text().contains(QStringLiteral("工程未保存"))&&!pendingInstall,"failed or canceled save leaves validated package available without exiting or redownloading");
       dismissMessageBox(QMessageBox::Save,[&](QMessageBox *){idle=false;});installButton->click();
       check(saveCalls==1&&!idle&&d.result()!=QDialog::Accepted&&!pendingInstall,"workspace becoming active during confirmation blocks even the save callback");
       idle=true;
       saveResult=true;goBusyOnSave=true;dismissMessageBox(QMessageBox::Save);installButton->click();
       check(saveCalls==2&&!idle&&d.result()!=QDialog::Accepted&&!pendingInstall&&QFileInfo::exists(written),"workspace becoming active during successful save blocks handoff");
       idle=true;
       d.close();check(f->cancelled&&!pendingInstall,"closing dialog cancels without installation");
    }
    check(!QFileInfo::exists(written),"cancel cleans the unique temporary download");
    {
        QAction menu(QStringLiteral("检查更新…"),&app);
        // A packaged startup query is still pending when the user checks manually.
        Fake background;background.defer=true;
        const UpdateMenuCheck older(&menu);
        background.metadata(app.applicationVersion(),[older](Check result){older.present(result);});
        auto manual=std::make_unique<Fake>();auto *p=manual.get();int saves=0;
        UpdateDialog d(nullptr,[]{return true;},[&](QWidget *){++saves;return true;},std::move(manual),false);
        d.setUpdateMenuAction(&menu);
        d.show();app.processEvents();
        auto *query=d.findChild<QPushButton*>("updateCheck"),*cancel=d.findChild<QPushButton*>("updateCancelRequest");
        auto *download=d.findChild<QPushButton*>("updateDownload"),*install=d.findChild<QPushButton*>("updateInstall");
        auto *status=d.findChild<QLabel*>("updateStatus");
        if(!query||!cancel||!download||!install||!status||!background.pending)return 1;
        query->click();
        check(menu.text().contains(QStringLiteral("发现"))&&menu.text().contains(p->data.v.text)&&download->isEnabled()&&!install->isEnabled(),
              "verified manual metadata updates the real Help action without downloading");
        p->data.metadataBytes="[]";query->click();
        check(menu.text().contains(QStringLiteral("暂无新版"))&&!menu.text().contains(p->data.v.text)&&
              status->text().contains(QStringLiteral("没有更高"))&&!download->isEnabled(),
              "a withdrawn release is cleared from both the Help action and real dialog");
        auto late=std::move(background.pending);background.pending={};
        late(select(background.data.metadataBytes,app.applicationVersion()));
        check(menu.text().contains(QStringLiteral("暂无新版"))&&!menu.text().contains(p->data.v.text),
              "a delayed older startup result cannot overwrite the manual result");
        p->restricted=true;query->click();
        check(menu.text().contains(QStringLiteral("待核验"))&&menu.text().contains(p->data.v.text)&&
              status->text().contains(QStringLiteral("待核验"))&&!download->isEnabled()&&!install->isEnabled(),
              "the advisory version stays unverified in the action as well as the dialog");
        p->restricted=false;p->defer=true;query->click();
        auto feedOnly=std::move(p->pending);p->pending={};
        if(!feedOnly)return 1;
        feedOnly({true,{},{},Advisory{"HTTP 429",{}}});
        check(menu.text().contains(QStringLiteral("待核验"))&&!menu.text().contains(QStringLiteral("暂无新版"))&&
              !menu.text().contains(p->data.v.text)&&!download->isEnabled()&&!install->isEnabled(),
              "an advisory with no newer entry is not reported as a verified no-update");
        p->defer=false;p->data.metadataBytes="broken metadata";query->click();
        check(menu.text().contains(QStringLiteral("未能核验"))&&!menu.text().contains(p->data.v.text)&&
              status->text().contains(QStringLiteral("更新未完成"))&&!download->isEnabled()&&!install->isEnabled(),
              "failed metadata is distinct from an authoritative no-update in the Help action");
        p->defer=true;query->click();cancel->click();
        check(menu.text()==QStringLiteral("检查更新…")&&status->text().contains(QStringLiteral("已取消"))&&
              !download->isEnabled()&&!install->isEnabled()&&p->downloaded==0&&saves==0&&!d.take()&&!pendingInstall,
              "cancel keeps a neutral Help entry and does not save, download or arm an install");
    }
    {
       auto delayed=std::make_unique<Fake>();auto *pro=delayed.get();pro->defer=true;
       UpdateDialog d(nullptr,[]{return true;},{},std::move(delayed),false);d.show();app.processEvents();
       d.findChild<QPushButton*>("updateCheck")->click();check(pro->busy(),"pending mock request remains cancellable");d.close();check(pro->cancelled&&!pro->busy()&&!pendingInstall,"cancel aborts active request without launch");
    }
    {
       auto affirmative=std::make_unique<Fake>();
       int saves=0;
       UpdateDialog d(nullptr,[]{return true;},[&](QWidget *){++saves;return true;},std::move(affirmative),false);d.show();app.processEvents();
       d.findChild<QPushButton*>("updateCheck")->click();d.findChild<QPushButton*>("updateDownload")->click();
       dismissMessageBox(QMessageBox::Save);d.findChild<QPushButton*>("updateInstall")->click();
       auto handoff=d.take();qInfo()<<"handoff"<<d.result()<<bool(handoff);check(saves==1&&d.result()==QDialog::Accepted&&handoff&&handoff->folder&&handoff->folder->isValid()&&!pendingInstall&&!d.take(),"explicit successful save creates isolated single-use handoff only; dialog never executes a file");
    }
    {
       const Fixture wire(QByteArray(180000,'z'));const auto originalFolders=updateFolders();
       auto manager=std::make_unique<WireManager>();auto *net=manager.get();
       auto transport=std::make_unique<Fetch>(nullptr,std::move(manager));auto *fetch=transport.get();
       int saves=0;UpdateDialog d(nullptr,[]{return true;},[&](QWidget *){++saves;return true;},std::move(transport),false);
       d.show();app.processEvents();
       auto *query=d.findChild<QPushButton*>("updateCheck"),*download=d.findChild<QPushButton*>("updateDownload"),*install=d.findChild<QPushButton*>("updateInstall"),
            *cancel=d.findChild<QPushButton*>("updateCancelRequest"),*browser=d.findChild<QPushButton*>("updateReleases");
       auto *progress=d.findChild<QProgressBar*>("updateProgress");auto *status=d.findChild<QLabel*>("updateStatus");
       if(!query||!download||!install||!cancel||!progress||!status||!browser)return 1;
       net->queue.enqueue({200,{},-1,QNetworkReply::NoError,true});query->click();
       check(cancel->isVisible()&&progress->isVisible()&&progress->maximum()==0&&fetch->busy(),"real Fetch pending check shows cancellable indeterminate progress");
       cancel->click();
       check(d.isVisible()&&!fetch->busy()&&query->isEnabled()&&!download->isEnabled()&&!install->isEnabled()&&!browser->isVisible()&&!cancel->isVisible()&&!d.take()&&status->text().contains(QStringLiteral("已取消")),
             "cancel current check in place without fallback or install; stays ready to retry");
       net->queue.enqueue({200,{},-1,QNetworkReply::NoError,true});query->click();
       // Exercise the real entire-request deadline using an accelerated
       // test-local timer, not wall-clock waiting or a network connection.
       auto *deadline=fetch->findChild<QTimer*>();
       if(!deadline)return 1;
       deadline->start(20);
       check(until([&]{return !fetch->busy();})&&query->isEnabled()&&!install->isEnabled()&&status->text().contains(QStringLiteral("超时")),"actual request deadline shows timeout and allows retry");
       const QByteArray feed=R"(<feed xmlns="http://www.w3.org/2005/Atom"><id>tag:github.com,2008:https://github.com/lolRustyNail/RadarDesk/releases</id><entry><link rel="alternate" href="https://github.com/lolRustyNail/RadarDesk/releases/tag/v0.10.7-preview"/></entry></feed>)";
       net->queue.enqueue({403,"denied"});net->queue.enqueue({200,feed});query->click();
       check(until([&]{return !fetch->busy();})&&browser->isVisible()&&!download->isEnabled()&&!install->isEnabled()&&
             status->text().contains(QStringLiteral("待核验"))&&net->urls.last()==ReleaseFeed,"API 403 creates advisory only through actual Fetch and UI");
       net->queue.enqueue({200,wire.metadataBytes});query->click();
       check(until([&]{return !fetch->busy();})&&download->isEnabled()&&!install->isEnabled()&&!browser->isVisible(),"API recovery permits explicit download, not install");
       net->queue.enqueue({200,wire.manifestBytes+"!"});download->click();
       check(until([&]{return !fetch->busy();})&&download->isEnabled()&&!install->isEnabled()&&updateFolders()==originalFolders&&net->urls.last()==wire.manifest.url,
             "corrupt manifest never requests installer or creates temporary package");
       net->queue.enqueue({200,wire.manifestBytes});
       net->queue.enqueue({200,wire.payload,90000});download->click();
       check(until([&]{return progress->isVisible()&&progress->value()==50&&fetch->busy();})&&cancel->isVisible()&&!install->isEnabled()&&
             status->text().contains("50%")&&updateFolders()!=originalFolders&&!progress->isTextVisible()&&!progress->accessibleName().isEmpty(),
             "actual partial streamed download shows accurate byte progress without low-contrast duplicate text");
       cancel->click();
       check(d.isVisible()&&!fetch->busy()&&download->isEnabled()&&!install->isEnabled()&&updateFolders()==originalFolders&&!d.take()&&!pendingInstall,
             "cancel partial QSaveFile removes its isolated output, without closing the updater");
       net->queue.enqueue({200,wire.manifestBytes});
       net->queue.enqueue({200,QByteArray(wire.payload.size(),'x')});download->click();
       check(until([&]{return !fetch->busy();})&&download->isEnabled()&&!install->isEnabled()&&updateFolders()==originalFolders&&
             status->text().contains("SHA-256"),"wrong installer digest after retry deletes staged bytes");
       net->queue.enqueue({200,wire.manifestBytes});
       net->queue.enqueue({200,wire.payload,-1,QNetworkReply::TimeoutError});download->click();
       check(until([&]{return !fetch->busy();})&&download->isEnabled()&&!install->isEnabled()&&updateFolders()==originalFolders&&
             status->text().contains(QStringLiteral("超时")),"transfer timeout even with full body is a distinct failure with no installer");
       net->queue.enqueue({200,wire.manifestBytes});net->queue.enqueue({200,wire.payload,90000});download->click();
       check(until([&]{return progress->value()==50&&fetch->busy();}),"fresh retry starts an independent download");
       if(net->last)net->last->complete();
       check(until([&]{return !fetch->busy();})&&install->isEnabled()&&!progress->isVisible()&&status->text().contains(QStringLiteral("新版快捷方式")),
             "complete stream and digest exposes handoff with side-by-side notice");
       dismissMessageBox(QMessageBox::Discard);install->click();
       auto handoff=d.take();
       QFile payload(handoff?handoff->folder->filePath(handoff->release.installer.name):QString());
       check(saves==0&&handoff&&payload.open(QIODevice::ReadOnly)&&payload.readAll()==wire.payload&&net->manual&&!pendingInstall&&net->queue.isEmpty(),
             "only explicit discard creates validated single-use handoff, no save or executable launch, requests have no credentials");
       payload.close();
    }
    {
        // A second check must not silently discard a verified offline package.
        auto staged=std::make_unique<Fake>();auto *p=staged.get();
        UpdateDialog d(nullptr,[]{return true;},{},std::move(staged),false);d.show();app.processEvents();
        auto *query=d.findChild<QPushButton*>("updateCheck"),*download=d.findChild<QPushButton*>("updateDownload"),*install=d.findChild<QPushButton*>("updateInstall");
        auto *status=d.findChild<QLabel*>("updateStatus");
        auto *notes=d.findChild<QPlainTextEdit*>("updateNotes");
        if(!query||!download||!install||!status||!notes)return 1;
        query->click();download->click();const QString path=p->saved,state=status->text(),body=notes->toPlainText();
        p->restricted=true;
        // Use a scoped timer: on the old implementation the click returns
        // immediately without a prompt and no leftover timer enters later tests.
        auto choose=[&](QMessageBox::StandardButton response){
            bool labelledSafePrompt=false;QTimer timer;timer.setSingleShot(true);
            QObject::connect(&timer,&QTimer::timeout,&d,[&]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if(!box)return;
                auto *keep=box->button(QMessageBox::Cancel),*discard=box->button(QMessageBox::Discard);
                labelledSafePrompt=keep&&discard&&box->defaultButton()==keep&&box->escapeButton()==keep&&box->text().contains(p->data.v.text)
                    &&keep->text().contains(QStringLiteral("保留"))&&discard->text().contains(QStringLiteral("重新检查"));
                if(auto *button=box->button(response))button->click();else box->reject();
            });
            timer.start(25);query->click();return labelledSafePrompt;
        };
        const bool keepPrompt=choose(QMessageBox::Cancel);
        QFile verified(path);
        check(keepPrompt&&p->metadataCalls==1&&p->downloaded==1&&install->isEnabled()&&status->text()==state&&notes->toPlainText()==body&&
              verified.open(QIODevice::ReadOnly)&&verified.readAll()==p->data.payload&&!d.take()&&!pendingInstall,
              "keeping the verified package is the default: bytes, status and release survive without a new request or handoff");
        verified.close();
        const bool discardPrompt=choose(QMessageBox::Discard);
        check(discardPrompt&&p->metadataCalls==2&&p->downloaded==1&&!QFileInfo::exists(path)&&!download->isEnabled()&&!install->isEnabled()&&
              notes->toPlainText().contains("403")&&status->text().contains(QStringLiteral("待核验"))&&!d.take()&&!pendingInstall,
              "explicit discard cleans the staged installer before recheck; advisory cannot revive it or authorize installation");
    }
    // Compile actual transport and exercise rejection of untrusted initial
    // asset before any network connection; no real HTTP in this test.
    Fetch real;Fixture fi;Release forged{fi.v,"v"+fi.v.text,{},fi.installer,fi.manifest};forged.installer.url=QUrl("https://example.invalid/invalid.exe");bool rejected=false;
    real.installer(forged,"invalid-local-output",[&](bool ok,QByteArray,QString){rejected=!ok;});check(rejected&&!real.busy(),"real transport rejects arbitrary initial URL before network");
    {
        // The app's organization/name do not contain the version. Prove
        // actual QSettings finds preferences after applicationVersion changes,
        // without touching a developer's or user's real registry/settings.
        QTemporaryDir pref;
        if(!pref.isValid())return 1;
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,pref.path());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        app.setOrganizationName("RadarDesk");app.setApplicationName("RadarDesk");
        app.setApplicationVersion("0.10.12-preview");
        {QSettings old;old.setValue("ui/fontPt",11);old.setValue("ui/appearance","light");old.sync();}
        app.setApplicationVersion("0.10.13-preview");
        const QSettings next;
        check(next.value("ui/fontPt").toInt()==11&&next.value("ui/appearance").toString()=="light","actual version-independent QSettings preserve UI font and appearance");
    }
    qInfo()<<"UPDATE DIALOG checks"<<count<<(success?"ALL PASS":"FAIL");return success?0:1;
}
