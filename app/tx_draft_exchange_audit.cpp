// SPDX-License-Identifier: MIT
#include "app/tx_draft_exchange_audit.h"
#include "app/mainwindow.h"
#include "ui/tx_panel.h"
#include "tests/tx_draft_exchange_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
#include "tests/synthetic_update_transport.h"
#include <functional>
#include <QCryptographicHash>
#include <QLabel>
#include <QMessageBox>
#include <QTimer>
#endif
#include <QApplication>
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>

namespace rd {
namespace {
bool writeNew(const QString &path,const QByteArray &bytes) {
    QFile f(path);return f.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&f.write(bytes)==bytes.size()&&f.flush();
}
QByteArray readAll(const QString &path) {
    QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();
}
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
// Offline, non-executable fixture only. The exact product project writer
// runs from the real Save choice, but no installer launch or window exit.
bool updateSaveDrafts(MainWindow &w,const QStringList &protectedPaths,const QString &destination,
                      const QJsonArray &expectedJobs,const std::function<bool()> &sourcesUnchanged,
                      const std::function<bool()> &idle) {
    auto fake=std::make_unique<audit::SyntheticUpdateTransport>();
    auto *f=fake.get();
    QString target,saveError;
    int saves=0;
    updates::UpdateDialog dialog(&w,idle,[&](QWidget *){++saves;return w.saveProject(target,&saveError);},
                                 std::move(fake),false);
    dialog.show();qApp->processEvents();
    auto *query=dialog.findChild<QPushButton *>("updateCheck");
    auto *download=dialog.findChild<QPushButton *>("updateDownload");
    auto *install=dialog.findChild<QPushButton *>("updateInstall");
    auto *status=dialog.findChild<QLabel *>("updateStatus");
    if(!query||!download||!install||!status||updates::pendingInstall)return false;
    query->click();download->click();qApp->processEvents();
    if(!install->isEnabled()||f->downloads!=1||readAll(f->stagedPath)!=f->payload)return false;
    const auto confirmSave=[&]{
        bool chosen=false;
        QTimer poll;poll.setInterval(25);
        QObject::connect(&poll,&QTimer::timeout,&dialog,[&]{
            for(auto *widget:QApplication::topLevelWidgets())
                if(auto *box=qobject_cast<QMessageBox *>(widget);box&&box->isVisible()&&box->parentWidget()==&dialog)
                    if(auto *yes=box->button(QMessageBox::Save)){chosen=true;poll.stop();yes->click();return;}
        });
        QTimer fallback;fallback.setSingleShot(true);
        QObject::connect(&fallback,&QTimer::timeout,&dialog,[]{
            if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))box->reject();
        });
        poll.start();fallback.start(1800);install->click();poll.stop();fallback.stop();
        qApp->processEvents();return chosen;
    };
    for(const auto &path:protectedPaths){
        target=path;
        if(!confirmSave()||!dialog.isVisible()||dialog.result()==QDialog::Accepted||
           !status->text().contains(QStringLiteral("工程未保存"))||
           !saveError.contains(QStringLiteral("不得覆盖"))||!install->isEnabled()||
           readAll(f->stagedPath)!=f->payload||f->downloads!=1||updates::pendingInstall||dialog.take()||
           !sourcesUnchanged()||!idle()||w.txPanel()->config()["jobs"].toArray()!=expectedJobs)return false;
    }
    target=destination;
    if(!confirmSave()||saves!=protectedPaths.size()+1||dialog.result()!=QDialog::Accepted||
       updates::pendingInstall||f->downloads!=1||!sourcesUnchanged()||!idle())return false;
    auto handoff=dialog.take();
    const auto saved=QJsonDocument::fromJson(readAll(destination)).object();
    return handoff&&handoff->folder&&handoff->folder->isValid()&&!dialog.take()&&!updates::pendingInstall&&
        saved["tx"].toObject()["jobs"].toArray()==expectedJobs&&
        !saved["physicalCanAutoConnect"].toBool()&&!saved["txAuthorizationPersisted"].toBool()&&sourcesUnchanged();
}
#endif
}
int runTxDraftExchangeAudit(MainWindow &w,const QString &screenshots) {
    qApp->setAttribute(Qt::AA_DontUseNativeDialogs,true);
    int n=0;bool good=true;
    const auto check=[&](bool ok,const QString &label){++n;good&=ok;qInfo().noquote()<<(ok?"PASS":"FAIL")<<label;return ok;};
    int handoffs=0;
    QObject::connect(w.hub(),&EventHub::physicalCanTxRequested,&w,[&](quint64,const QString&,const CanPacket&){++handoffs;});
    const auto idle=[&]{auto *h=w.hub();return !h->mockAllowed()&&!h->isMockRunning()&&!h->externalCanActive()&&
        !h->externalSerialActive()&&!h->recording()&&!h->replayMode()&&!h->txArmed()&&!h->health().txDepth&&
        h->snapshot().isEmpty()&&handoffs==0;};
    QTemporaryDir tmp;
    QString error,device,view;
    if(!check(tmp.isValid()&&w.deviceWorkspaceMode()&&idle()&&
              w.addWorkspaceDevice(DeviceKind::Zlg200U,"Offline fixture",{},0,&device,&error)&&
              w.addWorkspaceView(ViewKind::Tx,"tx","离线草稿", &view,&error),
              "actual device-first project and disconnected CAN profile: "+error))return 1;
    QString endpoint;
    for(const auto &ep:w.workspaceRegistry().endpoints())
        if(ep.deviceId==device&&ep.channel=="CAN0") endpoint=ep.id;
    w.setWorkspaceFreeLayout(false);
    if(!check(!endpoint.isEmpty()&&w.bindWorkspaceView(view,endpoint,&error)&&idle(),
              "bind offline endpoint without opening device"))return 1;
    w.showWorkspaceView(view);qApp->processEvents();
    auto *tx=w.txPanel();
    auto *id=tx->findChild<QLineEdit *>("txId"),*hex=tx->findChild<QLineEdit *>("txRawHex"),*name=tx->findChild<QLineEdit *>("txJobName");
    auto *mode=tx->findChild<QComboBox *>("txMode");
    auto *add=tx->findChild<QPushButton *>("txAddJob"),*exchange=tx->findChild<QPushButton *>("txDraftExchange");
    auto *stop=tx->findChild<QPushButton *>("txStopAll");
    auto *menu=tx->findChild<QMenu *>("txDraftExchangeMenu");
    auto *import=tx->findChild<QAction *>("txImportDrafts");
    auto *exportAll=tx->findChild<QAction *>("txExportAllDrafts");
    if(!check(tx->isVisible()&&id&&hex&&name&&mode&&add&&menu&&import&&exportAll&&exchange&&stop,
              "actual central TX workbench and file menu"))return 1;
    check(exchange->isVisible()&&stop->isVisible()&&exchange->visibleRegion().boundingRect().width()>=exchange->width()-1&&
          exchange->fontMetrics().horizontalAdvance(exchange->text())+12<=exchange->width(),
          "draft exchange and emergency stop remain visible with actual interface font");
    const auto dbc=tmp.filePath("only-synthetic.dbc");
    const QByteArray dbcText="VERSION \"Draft exchange audit\"\nBU_: Demo\nBO_ 801 Fixture: 12 Demo\n"
        " SG_ Value : 0|8@1+ (1,0) [0|255] \"\" Demo\n";
    if(!check(writeNew(dbc,dbcText)&&tx->loadDbc("CAN1",dbc,&error)&&idle(),
              "explicit local CAN1 definition selected, no device or TX"))return 1;
    mode->setCurrentIndex(1);id->setText("0x456");hex->setText("01 23");name->setText("Original");
    add->click();
    const auto original=tx->config();
    if(!check(original["jobs"].toArray().size()==1,"original raw draft saved in actual workbench"))return 1;
    const auto raw=tmp.filePath("native-synthetic.jsonl");
    const auto rawBytes=bookmark_identity_fixture::sample(false,false);
    if(!check(writeNew(raw,rawBytes)&&w.openReplayAt(raw,&error)&&w.hub()->replayMode()&&handoffs==0,
              "load genuine offline raw archive before draft import: "+error))return 1;
    w.hub()->leaveReplay();qApp->processEvents();w.showWorkspaceView(view);qApp->processEvents();
    if(!check(idle()&&tx->config()==original&&readAll(raw)==rawBytes,
              "leave raw replay without changing source, original draft rows or authorization"))return 1;
    const auto before=tmp.filePath("before.rdp"),after=tmp.filePath("after.rdp");
    if(!check(w.saveProject(before,&error),"save original actual project: "+error))return 1;
    const auto beforeBytes=readAll(before);
    txdraft::Record a;a.name=QStringLiteral("扩展 FD 草稿");a.channel="CAN0";a.packet.id=0x123;
    a.packet.extended=true;a.packet.fd=true;a.packet.brs=true;a.packet.data=QByteArray::fromHex("0102030405060708090A0B0C");
    txdraft::Record b;b.name=QStringLiteral("CAN1 DBC 草稿");b.channel="CAN1";b.packet.id=801;
    b.packet.fd=true;b.packet.data=QByteArray(12,char(0));b.packet.data[0]=9;b.dbc=true;
    b.dbcRevision=tx->database("CAN1").fingerprint();
    QByteArray bytes;const auto input=tmp.filePath("drafts.rdtx.json");
    if(!check(txdraft::encode({a,b},&bytes,&error)&&writeNew(input,bytes),"isolated two-row own template"))return 1;
    if(!screenshots.isEmpty())QDir().mkpath(screenshots);
    // Use the real native menu action and file-selection/preview transaction.
    menu->popup(exchange->mapToGlobal(QPoint(0,exchange->height())));qApp->processEvents();menu->hide();
    draftfixture::Interaction cancelImport;cancelImport.path=input;cancelImport.run(import);
    if(!check(cancelImport.sawFile&&cancelImport.typedFile&&cancelImport.sawPreview&&cancelImport.defaultCancel&&
              cancelImport.previewRows==2&&cancelImport.warning.isEmpty()&&tx->config()==original&&idle(),
              "first actual filename edit and preview cancel leave original project unchanged"))return 1;
    // A second real picker must allow the same file to be selected normally,
    // including Qt 6.4; this is not the deterministic unit-test path helper.
    menu->popup(exchange->mapToGlobal(QPoint(0,exchange->height())));qApp->processEvents();menu->hide();
    draftfixture::Interaction interact;
    interact.path=input;interact.approve=true;
    bool captured=true;
    interact.onPreview=[&](QDialog *dialog){
        if(auto *table=dialog->findChild<QTableWidget *>("txDraftPreviewRows"))table->setCurrentCell(1,0);
        if(!screenshots.isEmpty())captured=dialog->grab().save(QDir(screenshots).filePath("import-preview.png"));
    };
    interact.run(import);
    const auto combined=tx->config();const auto jobs=combined["jobs"].toArray();
    if(!check(interact.sawFile&&interact.typedFile&&interact.sawPreview&&interact.previewRows==2&&interact.defaultCancel&&interact.warning.isEmpty()&&captured&&
              jobs.size()==3&&jobs[0]==original["jobs"].toArray()[0]&&idle(),
              "actual native preview appended RAW and DBC without changing prior draft or binding"))return 1;
    const auto unchanged=[&]{return readAll(before)==beforeBytes&&readAll(input)==bytes&&readAll(dbc)==dbcText&&readAll(raw)==rawBytes;};
    if(!check(!w.saveProject(dbc,&error)&&!w.saveProject(raw,&error)&&unchanged()&&idle(),
              "existing project writer rejects both original DBC and linked raw source paths"))return 1;
#if (defined(Q_OS_WIN) && QT_POINTER_SIZE == 8) || defined(RD_TEST_UPDATE_SAVE_COMBINATION)
    const auto updateDestination=tmp.filePath("update-save.rdp");
    if(!check(updateSaveDrafts(w,{raw,dbc},updateDestination,jobs,unchanged,idle),
              "actual UpdateDialog Save refuses raw/DBC collision; verified text fixture retained, retry persists imported draft bytes without launch"))return 1;
    if(!check(w.openProject(updateDestination,&error)&&w.txPanel()->config()==combined&&unchanged()&&idle(),
              "update-saved project reopens with exact RAW/DBC rows and offline source identity: "+error))return 1;
#endif
    if(!check(w.saveProject(after,&error)&&unchanged(),
              "save new actual .rdp without overwriting earlier project, template or definition: "+error))return 1;
    const auto afterBytes=readAll(after);
    const auto afterJson=QJsonDocument::fromJson(afterBytes).object();
    check(afterJson["tx"].toObject()["jobs"].toArray()==jobs&&
          !afterJson["physicalCanAutoConnect"].toBool()&&!afterJson["txAuthorizationPersisted"].toBool(),
          "actual .rdp records exact drafts and never persists authorization");
    if(!check(w.openProject(before,&error)&&w.txPanel()->config()==original&&idle(),
              "reopen original actual project unchanged and offline: "+error))return 1;
    if(!check(w.openProject(after,&error)&&w.txPanel()->config()==combined&&idle(),
              "reopen imported actual project preserving every byte, IDE, DLC, trigger, channel and DBC fingerprint"))return 1;
    w.showWorkspaceView(view);qApp->processEvents();
    if(!screenshots.isEmpty())
        check(w.grab().save(QDir(screenshots).filePath("workbench-imported.png")),"capture actual reopened TX workbench");
    tx=w.txPanel();menu=tx->findChild<QMenu *>("txDraftExchangeMenu");exportAll=tx->findChild<QAction *>("txExportAllDrafts");
    const auto output=tmp.filePath("reopened.rdtx.json");
    menu->popup(w.mapToGlobal(QPoint(20,80)));qApp->processEvents();menu->hide();
    draftfixture::Interaction exportDialog;exportDialog.path=output;exportDialog.run(exportAll);
    QVector<txdraft::Record> roundtrip;
    check(exportDialog.sawFile&&exportDialog.typedFile&&exportDialog.warning.isEmpty()&&txdraft::decode(readAll(output),&roundtrip,&error)&&
          roundtrip.size()==3&&txdraft::sameRecord(roundtrip[1],a)&&txdraft::sameRecord(roundtrip[2],b)&&idle(),
          "actual reopened project exports same independent drafts, without send");
    check(unchanged()&&readAll(after)==afterBytes,
          "both on-disk projects and original sources remain byte-identical");
    qInfo()<<"TX DRAFT PROJECT checks"<<n<<(good?"ALL PASS":"FAIL");
    return good?0:1;
}
}
