// SPDX-License-Identifier: MIT
#include "ui/tx_panel.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <chrono>
#include <cstdio>
using namespace rd;
namespace {
void spin(int ms) { QEventLoop loop; QTimer::singleShot(ms,&loop,&QEventLoop::quit); loop.exec(); }
}
int main(int argc,char **argv) {
    QApplication app(argc,argv); int failures=0;
    auto check=[&](bool ok,const char *what){std::fprintf(stderr,"%s %s\n",ok?"PASS":"FAIL",what); if(!ok)++failures; return ok;};
    QTemporaryDir temp;
    QFile file(temp.filePath("sources.dbc"));
    if (!check(file.open(QIODevice::WriteOnly),"create synthetic source fixture")) return 1;
    file.write("VERSION \"Synthetic\"\nBU_: Demo\nBO_ 801 SampleMsg: 12 Demo\n"
               " SG_ Sample : 0|8@1+ (1,0) [0|255] \"\" Demo\n"); file.close();
    EventHub hub; hub.setMockAllowed(false); TxPanel editor(&hub); editor.resize(900,520); editor.show();
    editor.setWorkspaceBinding("CAN0",false); QString error;
    if (!check(editor.loadDbc("CAN0",file.fileName(),&error),"load offline local DBC")) return 1;
    auto *mode=editor.findChild<QComboBox*>("txMode"), *frame=editor.findChild<QComboBox*>("txFrameFormat");
    auto *ide=editor.findChild<QComboBox*>("txIdFormat"), *message=editor.findChild<QComboBox*>("txDbcMessage");
    auto *id=editor.findChild<QLineEdit*>("txId"), *hex=editor.findChild<QLineEdit*>("txRawHex");
    auto *name=editor.findChild<QLineEdit*>("txJobName"); auto *brs=editor.findChild<QCheckBox*>("txBrs");
    auto *send=editor.findChild<QPushButton*>("txSendOnce"), *save=editor.findChild<QPushButton*>("txAddJob");
    auto *table=editor.findChild<QTableWidget*>("txJobs"), *signalsTable=editor.findChild<QTableWidget*>("txSignals");
    auto field=[&]{ return qobject_cast<QLineEdit*>(signalsTable->cellWidget(0,1)); };
    auto choose=[&](int target) {
        if(mode->currentIndex()!=target) {
            QKeyEvent press(QEvent::KeyPress,target==0 ? Qt::Key_Up : Qt::Key_Down,Qt::NoModifier);
            QApplication::sendEvent(mode,&press);
        }
        return mode->currentIndex()==target;
    };
    QVector<CanPacket> sent;
    QElapsedTimer clock; clock.start();
    int receipts=0, rejectedReceipts=0;
    auto dump=[&](const char *where){
        const auto h=hub.health();
        std::fprintf(stderr,"OBS t=%lldms [%s] sent=%lld receipt=%d rejectedReceipt=%d armed=%d queue=%d rejection=%llu mode=%d sendEnabled=%d saveEnabled=%d id=%s format=%d ide=%d BRS=%d name=%s field=%s\n",
            static_cast<long long>(clock.elapsed()),where,static_cast<long long>(sent.size()),receipts,rejectedReceipts,int(hub.txArmed()),h.txDepth,
            static_cast<unsigned long long>(h.txRejected),mode->currentIndex(),int(send->isEnabled()),int(save->isEnabled()),id->text().toUtf8().constData(),frame->currentIndex(),ide->currentIndex(),int(brs->isChecked()),name->text().toUtf8().constData(),field()?field()->text().toUtf8().constData():"<none>");
    };
    QObject::connect(&hub,&EventHub::physicalCanTxReceipt,&editor,[&](quint64 request,quint64 owner,quint64 generation,const QString&,const CanPacket&,bool accepted,const QString &detail){
        ++receipts;if(!accepted)++rejectedReceipts;
        std::fprintf(stderr,"OBS t=%lldms fake receipt token=%llu owner=%llu generation=%llu accepted=%d detail=%s\n",
            static_cast<long long>(clock.elapsed()),static_cast<unsigned long long>(request),static_cast<unsigned long long>(owner),static_cast<unsigned long long>(generation),int(accepted),detail.toUtf8().constData());
    });
    QObject::connect(&hub,&EventHub::physicalCanTxRequested,&editor,[&](quint64 token,const QString &ch,const CanPacket &packet){
        const QString channel=ch; const CanPacket copy=packet; sent.append(copy);
        std::fprintf(stderr,"OBS t=%lldms fake handoff token=%llu id=0x%X fd=%d ext=%d brs=%d bytes=%s\n",static_cast<long long>(clock.elapsed()),static_cast<unsigned long long>(token),copy.id,int(copy.fd),int(copy.extended),int(copy.brs),copy.data.toHex().constData());
        const auto now=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        hub.completeExternalCanTx(token,channel,copy,true,now,"synthetic only");
    });
    id->setText("0x10579"); ide->setCurrentIndex(1); frame->setCurrentIndex(1);
    hex->setText("01 02"); name->setText("raw-only");
    check(choose(0) && id->text()=="0x321" && ide->currentIndex()==0 && frame->currentIndex()==0 &&
          name->text().isEmpty(),"keyboard switch opens independent named DBC identity/format");
    if (!check(field()!=nullptr,"DBC physical-value cell exists")) return 1;
    field()->setText("27"); name->setText("dbc-only"); brs->setChecked(true);
    check(choose(1) && id->text()=="0x10579" && ide->currentIndex()==1 && frame->currentIndex()==1 &&
          !brs->isChecked() && hex->text()=="01 02" && name->text()=="raw-only",
          "RAW restores its exact ID, IDE, Classic/BRS, name and original bytes, not the DBC header");
    check(choose(0) && id->text()=="0x321" && ide->currentIndex()==0 && frame->currentIndex()==0 &&
          brs->isChecked() && name->text()=="dbc-only" && field() && field()->text()=="27",
          "physical edits, DBC name and FD/BRS survive round trip without rebuilding inputs");
    check(sent.isEmpty() && table->rowCount()==0 && !send->isEnabled() && !hub.health().txDepth,
          "switching sources alone never sends, saves, or grants permission");
    check(hub.beginExternalCan({"CAN0"},true,&error),"open in-process fake active session");
    editor.setWorkspaceBinding("CAN0",true,hub.externalCanGeneration()); hub.setExternalCanTxAuthorized(true);
    choose(1); hex->setText("0"); choose(0); choose(1);
    check(hex->text()=="0" && !send->isEnabled() && !save->isEnabled(),
          "incomplete RAW text is restored verbatim and remains invalid");
    hex->setText("01 02"); dump("RAW before click");send->click();dump("RAW after click");spin(100);dump("RAW after original spin");
    check(sent.size()==1 && sent[0].id==0x10579 && sent[0].extended && !sent[0].fd && !sent[0].brs &&
          sent[0].data==QByteArray::fromHex("0102"),"explicit single sends only the complete RAW source to the fake sink");
    const bool choseDbc=choose(0);
    std::fprintf(stderr,"OBS choose(0) returned %d\n",int(choseDbc));
    dump("DBC before click");send->click();dump("DBC after click");spin(100);dump("DBC after original spin");
    const bool originalDbcPassed=check(sent.size()==2 && sent[1].id==0x321 && !sent[1].extended && sent[1].fd && sent[1].brs &&
          sent[1].data==QByteArray::fromHex("1B0000000000000000000000"),
          "explicit DBC single encodes only its selected signal, ID and flags");
    if(!originalDbcPassed){
        // Observation only after the ORIGINAL assertion was counted as a failure.
        // This diagnostic executable never converts a failing check into a pass.
        spin(500);dump("additional diagnostic observation only, original assertion remains failed");
    }
    dump("before Save"); save->click();dump("after Save");
    check(table->rowCount()==1 && table->item(0,0)->text()=="dbc-only" && sent.size()==2,
          "Save persists only the currently visible validated source without transmitting");
    const auto project=editor.config(); editor.applyConfig(project);
    check(mode->currentIndex()==1 && id->text().isEmpty() && hex->text().isEmpty() && name->text().isEmpty() &&
          !send->isEnabled() && !hub.txArmed() && table->rowCount()==1,
          "same-channel project change retains only its saved rows, not RAW memory or permission");
    choose(0); check(message->currentIndex()==-1 && id->text().isEmpty() && !send->isEnabled(),
                      "old DBC selection and physical values are not restored across projects");
    choose(1); check(id->text().isEmpty() && sent.size()==2,"switching back cannot revive previous project RAW");
    hub.endExternalCan();
    check(hub.beginExternalCan({"CAN0"},false,&error),"open only an in-process listen-only session");
    editor.setWorkspaceBinding("CAN0",true,hub.externalCanGeneration());
    id->setText("0x579"); hex->setText("AA"); choose(0); message->setCurrentIndex(0);
    if (!check(field()!=nullptr,"fresh DBC input exists in read-only session")) return 1;
    field()->setText("2"); choose(1); send->click(); choose(0); send->click(); spin(60);
    check(!hub.txArmed() && !send->isEnabled() && sent.size()==2 && !hub.health().txDepth,
          "valid independent drafts remain non-transmittable in a listen-only session");
    hub.endExternalCan();
    { EventHub writer; writer.startMock(); const bool ok=writer.startRecording(temp.filePath("mock.rdl"),&error);
      spin(150); writer.stopRecording(); writer.stopMock(); if(!check(ok,"record local synthetic replay fixture")) return 1; }
    check(hub.loadReplay(temp.filePath("mock.rdl"),&error),"enter actual replay mode");
    choose(1); send->click(); choose(0); send->click(); spin(40);
    check(hub.replayMode() && !hub.txArmed() && !send->isEnabled() && sent.size()==2 && !hub.health().txDepth,
          "keyboard source changes and both single buttons cannot transmit during replay");
    return failures ? 1 : 0;
}
