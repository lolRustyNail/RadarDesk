// SPDX-License-Identifier: MIT
#include "app/update_dialog.h"
#include <QApplication>
#include <QAbstractButton>
#include <QDebug>
#include <QFile>
using namespace rd::updates;
namespace {
void dismissMessageBox(int response){
    QTimer::singleShot(25,qApp,[response]{
        for(auto *widget:QApplication::topLevelWidgets())if(auto *box=qobject_cast<QMessageBox *>(widget)){if(auto *button=box->button(static_cast<QMessageBox::StandardButton>(response))){button->click();return;}box->done(response);return;}
    });
}
int count=0;bool success=true;
void check(bool v,const char *label){++count;qInfo().noquote()<<(v?"PASS":"FAIL")<<label;success&=v;}
struct Fixture {
    const Version v=*version("0.10.7-preview"); const QByteArray payload="synthetic fixture, not an executable";
    Asset installer,manifest;QByteArray manifestBytes,metadataBytes;
    Fixture(){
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
}
int main(int argc,char **argv){QApplication app(argc,argv);app.setApplicationVersion("0.10.5-preview");app.setProperty("radarTestMode",true);
    bool idle=true;auto fake=std::make_unique<Fake>();auto *f=fake.get();
    QString written;
    {
       UpdateDialog d(nullptr,[&]{return idle;},std::move(fake),false);d.show();app.processEvents();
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
       dismissMessageBox(QMessageBox::No);installButton->click();check(d.result()!=QDialog::Accepted&&!pendingInstall,"explicit no leaves workspace and installer unmodified");
       d.close();check(f->cancelled&&!pendingInstall,"closing dialog cancels without installation");
    }
    check(!QFileInfo::exists(written),"cancel cleans the unique temporary download");
    {
       auto delayed=std::make_unique<Fake>();auto *pro=delayed.get();pro->defer=true;
       UpdateDialog d(nullptr,[]{return true;},std::move(delayed),false);d.show();app.processEvents();
       d.findChild<QPushButton*>("updateCheck")->click();check(pro->busy(),"pending mock request remains cancellable");d.close();check(pro->cancelled&&!pro->busy()&&!pendingInstall,"cancel aborts active request without launch");
    }
    {
       auto affirmative=std::make_unique<Fake>();
       UpdateDialog d(nullptr,[]{return true;},std::move(affirmative),false);d.show();app.processEvents();
       d.findChild<QPushButton*>("updateCheck")->click();d.findChild<QPushButton*>("updateDownload")->click();
       dismissMessageBox(QMessageBox::Yes);d.findChild<QPushButton*>("updateInstall")->click();
       auto handoff=d.take();qInfo()<<"handoff"<<d.result()<<bool(handoff);check(d.result()==QDialog::Accepted&&handoff&&handoff->folder&&handoff->folder->isValid()&&!pendingInstall,"explicit yes creates isolated handoff only; dialog never executes a file");
    }
    // Compile actual transport and exercise rejection of untrusted initial
    // asset before any network connection; no real HTTP in this test.
    Fetch real;Fixture fi;Release forged{fi.v,"v"+fi.v.text,{},fi.installer,fi.manifest};forged.installer.url=QUrl("https://example.invalid/invalid.exe");bool rejected=false;
    real.installer(forged,"invalid-local-output",[&](bool ok,QByteArray,QString){rejected=!ok;});check(rejected&&!real.busy(),"real transport rejects arbitrary initial URL before network");
    qInfo()<<"UPDATE DIALOG checks"<<count<<(success?"ALL PASS":"FAIL");return success?0:1;
}
