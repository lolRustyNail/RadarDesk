// SPDX-License-Identifier: MIT
#include "core/tx_draft_exchange.h"
#include "ui/tx_panel.h"
#include "ui/theme.h"
#include "tests/tx_draft_exchange_fixture.h"
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QPushButton>
#include <QThread>
#include <cstdio>

using namespace rd;
namespace {
QByteArray readFile(const QString &path) {QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();}
bool writeFile(const QString &path,const QByteArray &bytes) {
    QFile f(path);return f.open(QIODevice::WriteOnly|QIODevice::NewOnly)&&f.write(bytes)==bytes.size()&&f.flush();
}
QByteArray change(const QByteArray &bytes,const std::function<void(QJsonObject &)> &mutate,int row=0) {
    auto root=QJsonDocument::fromJson(bytes).object();auto rows=root["drafts"].toArray();
    auto item=rows[row].toObject();mutate(item);rows[row]=item;root["drafts"]=rows;
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}
void spin(int milliseconds) {
    QElapsedTimer timer;timer.start();
    while(timer.elapsed()<milliseconds) {QCoreApplication::processEvents();QThread::msleep(2);}
}
}
int main(int argc,char **argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);theme::apply(app,theme::Density::Compact,theme::Appearance::Dark);
    theme::setInterfacePointSize(app,11);
    int failures=0,count=0;
    auto check=[&](bool ok,const char *what){++count;std::fprintf(stderr,"%s %s\n",ok?"PASS":"FAIL",what);if(!ok)++failures;return ok;};
    QTemporaryDir temp;
    if(!check(temp.isValid(),"isolated synthetic file directory"))return 1;
    const auto dbc=temp.filePath("synthetic.dbc");
    const QByteArray dbcText="VERSION \"Template synthetic\"\nBU_: Demo\nBO_ 1110 DraftFrame: 12 Demo\n"
        " SG_ Level : 0|8@1+ (1,0) [0|255] \"\" Demo\n";
    if(!check(writeFile(dbc,dbcText),"write synthetic definition, no external source"))return 1;
    DbcDatabase db;QString why;
    if(!check(db.loadFile(dbc,&why),"parse synthetic definition"))return 1;
    txdraft::Record zero;
    zero.name=QStringLiteral("<img src=\"https://invalid.invalid/synthetic\">");zero.channel="CAN0";zero.packet.id=0x321;zero.packet.fd=false;
    txdraft::Record wide;
    wide.name=QStringLiteral("扩展 FD 草稿");wide.channel="CAN1";wide.packet.id=0x123;wide.packet.extended=true;
    wide.packet.fd=true;wide.packet.brs=true;wide.packet.data=QByteArray::fromHex("0102030405060708090A0B0C");
    wide.periodic=true;wide.interval=250;wide.offset=77;
    txdraft::Record sourced;
    sourced.name=QStringLiteral("DBC 来源");sourced.channel="CAN1";sourced.packet.id=0x456;
    sourced.packet.fd=true;sourced.packet.data=QByteArray(12,char(0));sourced.packet.data[0]=7;
    sourced.dbc=true;sourced.dbcRevision=db.fingerprint();sourced.sequence=true;sourced.offset=180;
    const QVector<txdraft::Record> records{zero,wide,sourced};
    QByteArray bytes;
    if(!check(txdraft::encode(records,&bytes,&why),"encode strict own schema, complete offline records"))return 1;
    QVector<txdraft::Record> read;
    check(txdraft::decode(bytes,&read,&why)&&read.size()==3&&txdraft::sameRecord(read[0],zero)&&
          txdraft::sameRecord(read[1],wide)&&txdraft::sameRecord(read[2],sourced),"exact zero length, extended low ID, FD/BRS, trigger and DBC fingerprint roundtrip");
    check(bytes.contains("\"0x00000123\"")&&bytes.contains("\"dlc\": 9")&&!bytes.contains(dbc.toUtf8())&&
          !bytes.contains("owner")&&!bytes.contains("authorized"),"portable canonical ID/DLC; no path, owner, permission or runtime data");
    const QVector<std::function<void(QJsonObject &)>> invalid={
        [](QJsonObject &o){o["channel"]="CAN2";},
        [](QJsonObject &o){o["id"]="0x800";},
        [](QJsonObject &o){o["id"]="0x321\n";},
        [](QJsonObject &o){o["hex"]="A";},
        [](QJsonObject &o){o["hex"]="01\n";o["length"]=1;o["dlc"]=1;},
        [](QJsonObject &o){o["hex"]="01";},
        [](QJsonObject &o){o["dlc"]=1;},
        [](QJsonObject &o){o["length"]=0.5;},
        [](QJsonObject &o){o["brs"]=true;},
        [](QJsonObject &o){o["fd"]=true;o["length"]=9;o["dlc"]=9;o["hex"]="01 02 03 04 05 06 07 08 09";},
        [](QJsonObject &o){o["source"]="unknown";},
        [](QJsonObject &o){o["source"]="DBC";},
        [](QJsonObject &o){o["dbcSha256"]=QString(64,'a');},
        [](QJsonObject &o){o["trigger"]="auto";},
        [](QJsonObject &o){o["intervalMs"]=49;},
        [](QJsonObject &o){o["offsetMs"]=600001;},
        [](QJsonObject &o){o["authorized"]=true;},
        [](QJsonObject &o){o.remove("extended");},
        [](QJsonObject &o){o["extended"]="false";},
        [](QJsonObject &o){o["name"]=QString(121,'X');},
        [](QJsonObject &o){o["name"]="line\nfeed";},
        [](QJsonObject &o){o["name"]=QString(QChar(0x202e));}
    };
    for (const auto &mutate : invalid) {
        read=records;
        check(!txdraft::decode(change(bytes,mutate),&read,&why)&&read.isEmpty()&&!why.isEmpty(),"malformed field rejects entire exchange");
    }
    auto duplicate=QJsonDocument::fromJson(bytes).object();auto dupRows=duplicate["drafts"].toArray();dupRows.append(dupRows[0]);duplicate["drafts"]=dupRows;
    check(!txdraft::decode(QJsonDocument(duplicate).toJson(),&read,&why)&&why.contains(QStringLiteral("重复"))&&read.isEmpty(),"duplicate in file rejects entire batch");
    auto repeated=QJsonDocument::fromJson(bytes).toJson(QJsonDocument::Compact);
    repeated.replace("\"schema\":1","\"schema\":1,\"sch\\u0065ma\":1");
    check(!txdraft::decode(repeated,&read,&why)&&why.contains(QStringLiteral("重复字段")),"escaped duplicate JSON key is rejected before interpretation");
    auto repeatRow=QJsonDocument::fromJson(bytes).toJson(QJsonDocument::Compact);
    repeatRow.replace("\"id\":\"0x321\"","\"id\":\"0x321\",\"i\\u0064\":\"0x322\"");
    check(!txdraft::decode(repeatRow,&read,&why)&&why.contains(QStringLiteral("重复字段")),"duplicate nested member cannot relabel an ID");
    auto wrongSchema=QJsonDocument::fromJson(bytes).object();wrongSchema["schema"]=2;
    check(!txdraft::decode(QJsonDocument(wrongSchema).toJson(),&read,&why),"unknown schema is rejected, not interpreted as legacy project");
    auto badUtf=bytes;badUtf.insert(3,char(0xff));
    check(!txdraft::decode(badUtf,&read,&why)&&read.isEmpty(),"invalid UTF-8 rejected");
    check(!txdraft::decode(QByteArray(txdraft::MaxBytes+1,' '),&read,&why)&&read.isEmpty(),"oversize input rejected before field parsing");
    auto tooMany=QJsonDocument::fromJson(bytes).object();QJsonArray many;
    for(int i=0;i<65;++i){auto item=dupRows[0].toObject();item["name"]=QString::number(i);many.append(item);}
    tooMany["drafts"]=many;
    check(!txdraft::decode(QJsonDocument(tooMany).toJson(QJsonDocument::Compact),&read,&why)&&read.isEmpty(),"65-row input rejected with no partial output");
    QVector<txdraft::Record> dupe{zero,zero};QByteArray rejected;
    check(!txdraft::encode(dupe,&rejected,&why)&&rejected.isEmpty(),"export never creates an ambiguous exactly duplicated file");

    EventHub hub;hub.setMockAllowed(false);
    TxPanel tx(&hub);tx.setWorkspaceBinding("CAN0",false);tx.resize(900,520);tx.show();app.processEvents();
    int physical=0;QObject::connect(&hub,&EventHub::physicalCanTxRequested,&tx,[&](quint64,const QString&,const CanPacket&){++physical;});
    if(!check(tx.loadDbc("CAN1",dbc,&why),"map explicit user-selected synthetic DBC on original channel offline"))return 1;
    auto *table=tx.findChild<QTableWidget *>("txJobs");
    auto *mode=tx.findChild<QComboBox *>("txMode");
    auto *id=tx.findChild<QLineEdit *>("txId"),*hex=tx.findChild<QLineEdit *>("txRawHex"),*name=tx.findChild<QLineEdit *>("txJobName");
    auto *add=tx.findChild<QPushButton *>("txAddJob"),*send=tx.findChild<QPushButton *>("txSendOnce");
    auto *notice=tx.findChild<QLabel *>("txNotice");
    auto *menu=tx.findChild<QMenu *>("txDraftExchangeMenu");
    auto *import=tx.findChild<QAction *>("txImportDrafts"),*expAll=tx.findChild<QAction *>("txExportAllDrafts"),
         *expOne=tx.findChild<QAction *>("txExportSelectedDraft");
    if(!check(table&&mode&&id&&hex&&name&&add&&send&&notice&&menu&&import&&expAll&&expOne,"real toolbar/file menu and editor controls available"))return 1;
    auto menuState=[&]{menu->popup(tx.mapToGlobal(QPoint(16,16)));app.processEvents();menu->hide();};
    auto invoke=[&](QAction *action,const QString &path,bool approve=false,
                    std::function<void(QDialog*)> onPreview={},bool usePicker=false) {
        draftfixture::Interaction i;i.path=path;i.approve=approve;i.onPreview=std::move(onPreview);
        if(usePicker){menuState();i.run(action);}
        else if(action==import){i.run([&]{draftfixture::Access::importPath(tx,path);});}
        else {i.run([&]{draftfixture::Access::exportPath(tx,action==expOne,path);});}
        return i;
    };
    const auto input=temp.filePath("valid.rdtx.json");
    if(!check(writeFile(input,bytes),"write strict own format file"))return 1;
    menuState();check(import->isEnabled()&&!expAll->isEnabled()&&!expOne->isEnabled(),"empty offline list permits import but not export");
    mode->setCurrentIndex(1);id->setText("0x321");hex->setText("01 02");name->setText("original");add->click();
    if(!check(table->rowCount()==1,"real editor saved original task"))return 1;
    id->setText("0x456");hex->setText("AA 55");name->setText(QStringLiteral("未保存编辑"));
    const auto original=tx.config();
    const QJsonValue originalRow=original["jobs"].toArray().at(0);
    const QString scratchId=id->text(),scratchHex=hex->text(),scratchName=name->text();
    bool escaped=false;
    auto canceled=invoke(import,input,false,[&](QDialog *d){
        auto *grid=d->findChild<QTableWidget *>("txDraftPreviewRows");
        escaped=grid&&grid->item(0,0)->text()==zero.name&&grid->item(0,0)->toolTip().contains("&lt;img")&&
            !grid->item(0,0)->toolTip().contains("<img");
    },true);
    check(canceled.sawFile&&canceled.typedFile&&canceled.sawPreview&&canceled.defaultCancel&&canceled.previewRows==3&&!canceled.timedOut&&tx.config()==original,
          "actual preview shows all 3 drafts, defaults Cancel, and cancellation changes nothing");
    check(id->text()==scratchId&&hex->text()==scratchHex&&name->text()==scratchName,"cancel leaves unfinished editor intact");
    check(canceled.sawPreview&&escaped&&tx.config()==original,"untrusted displayed names remain literal text in preview and tooltip");
    bool previewExact=false;
    auto imported=invoke(import,input,true,[&](QDialog *d){
        auto *grid=d->findChild<QTableWidget *>("txDraftPreviewRows");
        auto *detail=d->findChild<QPlainTextEdit *>("txDraftPreviewDetail");
        if(grid)grid->setCurrentCell(2,0);
        previewExact=grid&&grid->item(1,2)->text()=="0x00000123"&&grid->item(1,6)->text()==hexBytes(wide.packet.data)&&
            grid->item(2,5)->toolTip().contains(QString::fromLatin1(db.fingerprint().toHex()))&&detail&&
            detail->toPlainText().contains(hexBytes(sourced.packet.data))&&detail->toPlainText().contains(QString::fromLatin1(db.fingerprint().toHex()))&&
            grid->columnWidth(3)>=grid->fontMetrics().horizontalAdvance(grid->item(1,3)->text())+4;
    });
    const auto config=tx.config();auto saved=config["jobs"].toArray();
    if(!check(imported.sawPreview&&previewExact&&imported.warning.isEmpty()&&table->rowCount()==4&&saved.size()==4&&saved[0]==originalRow&&
          config["dbcPaths"]==original["dbcPaths"],"explicit append preserves original task and DBC mapping, exact preview content"))return 1;
    check(table->item(1,0)&&table->item(1,0)->text()==zero.name&&table->item(1,0)->toolTip().contains("&lt;img")&&
        !table->item(1,0)->toolTip().contains("<img"),"imported row also displays untrusted name as literal text");
    check(id->text()==scratchId&&hex->text()==scratchHex&&name->text()==scratchName&&
        saved[2].toObject()["channel"].toString()=="CAN1"&&saved[2].toObject()["extended"].toBool()&&
        saved[2].toObject()["brs"].toBool()&&saved[2].toObject()["data"].toString()==hexBytes(wide.packet.data)&&
        saved[3].toObject()["dbcDraft"].toBool()&&saved[3].toObject()["dbcRevision"].toString()==QString::fromLatin1(db.fingerprint().toHex())&&
        physical==0&&!hub.txArmed()&&!hub.health().txDepth&&!send->isEnabled(),"append preserves editor and all provenance; no authorization or physical/mock dispatch");
    auto duplicateImport=invoke(import,input,true);
    check(!duplicateImport.sawPreview&&duplicateImport.warning.contains(QStringLiteral("完全重复"))&&tx.config()==config,
          "repeat import rejects whole batch without duplicating old rows");
    auto other=zero;other.name="nonduplicate";
    QByteArray wrongDbcFile;
    auto wrong=sourced;wrong.name="wrong";wrong.dbcRevision=QByteArray(32,'x');
    check(txdraft::encode({other,wrong},&wrongDbcFile,&why),"fixture wrong DBC digest is syntactically valid");
    const auto wrongPath=temp.filePath("wrong-db.rdtx.json");writeFile(wrongPath,wrongDbcFile);
    auto mismatch=invoke(import,wrongPath,true);
    check(!mismatch.sawPreview&&mismatch.warning.contains(QStringLiteral("指纹不同"))&&tx.config()==config,
          "missing or different channel DBC rejects even preceding valid RAW row");
    wrong=sourced;wrong.name="unreproducible";wrong.packet.data[11]=1;
    txdraft::encode({other,wrong},&wrongDbcFile,&why);
    const auto payloadPath=temp.filePath("wrong-payload.rdtx.json");writeFile(payloadPath,wrongDbcFile);
    auto nonexact=invoke(import,payloadPath,true);
    check(!nonexact.sawPreview&&nonexact.warning.contains(QStringLiteral("不能精确重建"))&&tx.config()==config,
          "same DBC fingerprint but irreproducible bytes rejected, never converted RAW");
    const auto badPath=temp.filePath("bad.rdtx.json");writeFile(badPath,QByteArray(txdraft::MaxBytes+1,' '));
    auto tooLarge=invoke(import,badPath,true);
    check(!tooLarge.sawPreview&&!tooLarge.warning.isEmpty()&&tx.config()==config,"real oversize file rejected atomically");
    const auto corruptPath=temp.filePath("corrupt.rdtx.json");writeFile(corruptPath,bytes.left(bytes.size()/2));
    auto corrupt=invoke(import,corruptPath,true);
    check(!corrupt.sawPreview&&!corrupt.warning.isEmpty()&&tx.config()==config,"real truncated file rejected atomically");
    // Export all to a new file, followed by an attempt to replace it. The
    // generated template must contain all exact rows and no project paths.
    const auto output=temp.filePath("export.rdtx.json");
    auto all=invoke(expAll,output,false,{},true);
    const auto exported=readFile(output);
    check(all.sawFile&&all.typedFile&&all.warning.isEmpty()&&txdraft::decode(exported,&read,&why)&&read.size()==4&&
          txdraft::sameRecord(read[1],zero)&&txdraft::sameRecord(read[2],wide)&&txdraft::sameRecord(read[3],sourced)&&tx.config()==config,
          "actual export of all saved rows preserves complete definitions and original state");
    auto noClobber=invoke(expAll,output);
    check(noClobber.warning.contains(QStringLiteral("已存在"))&&readFile(output)==exported,"export never replaces an existing template");
    const auto protectedPath=temp.filePath("existing-user-file.rdtx.json");
    const QByteArray protectedBytes="synthetic unrelated original file";
    writeFile(protectedPath,protectedBytes);
    auto noOtherClobber=invoke(expAll,protectedPath);
    check(noOtherClobber.warning.contains(QStringLiteral("已存在"))&&readFile(protectedPath)==protectedBytes,
          "even a malformed or unrelated existing file is never replaced by export");
    table->setCurrentCell(3,0);
    const auto onePath=temp.filePath("one.rdtx.json");
    auto one=invoke(expOne,onePath);
    check(one.warning.isEmpty()&&txdraft::decode(readFile(onePath),&read,&why)&&read.size()==1&&txdraft::sameRecord(read[0],sourced),
          "selected export uses exact persisted row, not unfinished editor");
    auto staleDbc=config;auto staleRows=staleDbc["jobs"].toArray();auto staleRow=staleRows[3].toObject();
    staleRow["dbcRevision"]=QString(64,QLatin1Char('0'));staleRows[3]=staleRow;staleDbc["jobs"]=staleRows;
    tx.applyConfig(staleDbc);table->setCurrentCell(3,0);
    const auto forbiddenOutput=temp.filePath("unverified-source.rdtx.json");
    auto staleExport=invoke(expOne,forbiddenOutput);
    check(!staleExport.sawFile&&staleExport.warning.contains(QStringLiteral("DBC"))&&
          staleExport.warning.contains(QStringLiteral("精确复核"))&&!QFileInfo::exists(forbiddenOutput)&&tx.config()["jobs"].toArray()==staleRows,
          "unverified selected DBC row gives readable source error and never exports or edits it");
    tx.applyConfig(config);
    auto txSaved=temp.filePath("project-tx.json");
    check(writeFile(txSaved,QJsonDocument(config).toJson())&&readFile(input)==bytes&&readFile(output)==exported,"original template and previously exported file remain byte-identical");
    EventHub restoredHub;restoredHub.setMockAllowed(false);
    TxPanel restored(&restoredHub);
    restored.applyConfig(QJsonDocument::fromJson(readFile(txSaved)).object(),temp.path());
    check(restored.config()==config&&!restoredHub.txArmed()&&!restoredHub.health().txDepth,"actual TxPanel persisted config reload preserves all rows, channel mapping and source identity");
    // If the project changes while the preview is open, even an identical
    // model is a new context; confirm cannot apply into it.
    QByteArray uniqueBytes;txdraft::encode({other},&uniqueBytes,&why);
    const auto newPath=temp.filePath("new.rdtx.json");writeFile(newPath,uniqueBytes);
    auto stale=invoke(import,newPath,true,[&](QDialog *){tx.applyConfig(config);});
    check(stale.sawPreview&&stale.warning.contains(QStringLiteral("状态已变化"))&&tx.config()==config,"project reload during preview prevents applying stale file");
    // Capacity cannot silently truncate the file.
    auto full=config;QJsonArray sixtyThree;
    for(int i=0;i<63;++i){auto j=originalRow.toObject();j["name"]=QString("row-%1").arg(i);sixtyThree.append(j);}
    full["jobs"]=sixtyThree;tx.applyConfig(full);
    auto capacity=invoke(import,input,true);
    check(!capacity.sawPreview&&capacity.warning.contains(QStringLiteral("64"))&&tx.config()["jobs"].toArray().size()==63,
          "insufficient row capacity rejects all, rather than importing only the first row");
    tx.applyConfig(config);
    // Active state transitions are in-process fake only. No physical link is
    // opened, and the test never clicks a send command.
    auto changed=invoke(import,newPath,true,[&](QDialog *){hub.beginExternalCan({"CAN0"},false,&why);});
    check(changed.sawPreview&&!changed.warning.isEmpty()&&tx.config()==config&&physical==0&&!hub.txArmed(),"fake listen-only becoming active during preview blocks commit");
    menuState();check(!import->isEnabled()&&!expAll->isEnabled()&&!expOne->isEnabled(),"all exchange commands disabled for any active CAN session");
    auto guardedImport=invoke(import,newPath,true);
    auto guardedExport=invoke(expAll,temp.filePath("blocked-active.rdtx.json"));
    check(!guardedImport.sawPreview&&!guardedImport.warning.isEmpty()&&!guardedExport.warning.isEmpty()&&
          !QFileInfo::exists(temp.filePath("blocked-active.rdtx.json"))&&tx.config()==config&&physical==0,
          "even directly supplying the same production file path cannot bypass offline/authorization gates");
    hub.endExternalCan();tx.setWorkspaceBinding("CAN0",false);
    hub.beginExternalSerial("SERIAL:TEST",false);menuState();
    check(!import->isEnabled()&&!expAll->isEnabled(),"explicit fake serial lifecycle also blocks offline exchange");
    hub.endExternalSerial("SERIAL:TEST");menuState();
    check(import->isEnabled(),"menu recovers after normal offline transition");
    if(!check(hub.beginExternalCan({"CAN0"},true,&why),"fake active bench session only"))return 1;
    tx.setWorkspaceBinding("CAN0",true,hub.externalCanGeneration());hub.setExternalCanTxAuthorized(true);
    menuState();spin(100);
    check(!import->isEnabled()&&!expAll->isEnabled()&&physical==0&&hub.health().txDepth==0,
          "authorization never starts imported rows and exchange is blocked in an active fake session");
    check(!table->cellWidget(2,7)->findChild<QPushButton *>("txStartJob")->isEnabled()&&
          !table->cellWidget(3,7)->findChild<QPushButton *>("txStartJob")->isEnabled(),"imported other-channel scheduled rows stay ineligible for physical dispatch");
    tx.stopAll();hub.endExternalCan();tx.setWorkspaceBinding("CAN0",false);
    const auto capture=temp.filePath("offline-replay.jsonl");
    hub.setMockAllowed(true);hub.startMock();spin(80);
    const bool recording=hub.startRecording(capture,&why);spin(80);hub.stopRecording();hub.stopMock();
    if(check(recording&&hub.loadReplay(capture,&why),"create actual synthetic replay only")) {
        menuState();check(!import->isEnabled()&&!expAll->isEnabled()&&physical==0&&!hub.txArmed(),"replay blocks draft exchange and never arms");
        hub.leaveReplay();
    }
    check(readFile(input)==bytes&&readFile(output)==exported&&physical==0,"original input and output remain unchanged; zero physical handoffs in whole test");
    std::fprintf(stderr,"TX DRAFT EXCHANGE checks %d %s\n",count,failures?"FAIL":"ALL PASS");
    return failures?1:0;
}
