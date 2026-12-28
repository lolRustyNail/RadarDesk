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
    struct Handoff {
        quint64 token = 0;
        QString channel;
        CanPacket packet;
    };
    struct Receipt {
        quint64 token = 0, owner = 0, generation = 0;
        QString channel;
        CanPacket packet;
        bool accepted = false;
    };
    QVector<CanPacket> sent;
    QVector<Handoff> handoffs;
    QVector<Receipt> receipts;
    QObject::connect(&hub, &EventHub::physicalCanTxReceipt, &editor,
                     [&](quint64 token, quint64 owner, quint64 generation, const QString &channel,
                         const CanPacket &packet, bool accepted, const QString &) {
                         receipts.append({token, owner, generation, channel, packet, accepted});
                     });
    QObject::connect(&hub, &EventHub::physicalCanTxRequested, &editor,
                     [&](quint64 token, const QString &ch, const CanPacket &packet) {
                         const QString channel = ch;
                         const CanPacket copy = packet;
                         sent.append(copy);
                         handoffs.append({token, channel, copy});
                         const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                              std::chrono::steady_clock::now().time_since_epoch())
                                              .count();
                         hub.completeExternalCanTx(token, channel, copy, true, now, "synthetic only");
                     });
    auto equalsPacket = [](const CanPacket &a, const CanPacket &b) {
        return a.id == b.id && a.extended == b.extended && a.fd == b.fd && a.brs == b.brs && a.esi == b.esi &&
               a.data == b.data;
    };
    // Wait for the actual fake SDK completion signal, not an assumption that a
    // GUI timer always runs inside a fixed sleep. All exact assertions remain;
    // a real rejected/missing/wrong/duplicate receipt is still a failure.
    auto sendAndAwait = [&](int expected, const CanPacket &wanted, quint64 generation, const char *stage) {
        constexpr int DeadlineMs = 2500;
        QElapsedTimer elapsed;
        elapsed.start();
        send->click();
        if (receipts.size() < expected && elapsed.elapsed() < DeadlineMs) {
            QEventLoop loop;
            QTimer deadline;
            deadline.setSingleShot(true);
            deadline.setTimerType(Qt::PreciseTimer);
            QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
            QObject::connect(&hub, &EventHub::physicalCanTxReceipt, &loop, [&] {
                if (receipts.size() >= expected)
                    loop.quit();
            });
            deadline.start(qMax(1, DeadlineMs - int(elapsed.elapsed())));
            loop.exec();
        }
        const auto waitMs = elapsed.elapsed();
        const bool countExact =
            sent.size() == expected && handoffs.size() == expected && receipts.size() == expected;
        bool exactReceipt = false;
        if (countExact) {
            const auto &h = handoffs[expected - 1];
            const auto &r = receipts[expected - 1];
            int matchingPublished = 0;
            for (const auto &event : hub.snapshot())
                if (event.tx && event.channel == "CAN0" && event.epoch == generation &&
                    event.txOwner == r.owner && equalsPacket(event.can, wanted))
                    ++matchingPublished;
            bool unique = true;
            for (int i = 0; i < expected - 1; ++i)
                unique &= handoffs[i].token != h.token && receipts[i].owner != r.owner;
            exactReceipt = h.token && r.token == h.token && r.owner && r.generation == generation &&
                           h.channel == "CAN0" && r.channel == h.channel && equalsPacket(h.packet, wanted) &&
                           equalsPacket(r.packet, wanted) && r.accepted && matchingPublished == 1 && unique &&
                           hub.health().txDepth == 0 && hub.health().txRejected == 0 && hub.txArmed() &&
                           waitMs <= DeadlineMs;
        }
        if (!exactReceipt)
            std::fprintf(stderr,
                         "Fake %s completion not exact inside %dms: elapsed=%lldms sent=%lld handoffs=%lld "
                         "receipts=%lld queue=%d armed=%d rejected=%llu\n",
                         stage, DeadlineMs, static_cast<long long>(waitMs),
                         static_cast<long long>(sent.size()), static_cast<long long>(handoffs.size()),
                         static_cast<long long>(receipts.size()), hub.health().txDepth, int(hub.txArmed()),
                         static_cast<unsigned long long>(hub.health().txRejected));
        // Preserve the original quiet interval even if fake completion arrived
        // promptly. No extra packet, unsolicited receipt or delayed queue is accepted.
        spin(100);
        return exactReceipt && sent.size() == expected && handoffs.size() == expected &&
               receipts.size() == expected && hub.health().txDepth == 0 && hub.health().txRejected == 0 &&
               hub.txArmed();
    };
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
    const auto activeGeneration = hub.externalCanGeneration();
    choose(1); hex->setText("0"); choose(0); choose(1);
    check(hex->text()=="0" && !send->isEnabled() && !save->isEnabled(),
          "incomplete RAW text is restored verbatim and remains invalid");
    hex->setText("01 02");
    CanPacket rawExpected;
    rawExpected.id = 0x10579;
    rawExpected.extended = true;
    rawExpected.fd = false;
    rawExpected.brs = false;
    rawExpected.esi = false;
    rawExpected.data = QByteArray::fromHex("0102");
    const bool readyRaw =
        check(mode->currentIndex() == 1 && hub.txArmed() && send->isEnabled() && activeGeneration &&
                  hub.health().txDepth == 0 && sent.isEmpty() && receipts.isEmpty(),
              "only explicit valid RAW mode is armed and ready for the fake single send");
    const bool rawAckVerified = readyRaw && sendAndAwait(1, rawExpected, activeGeneration, "RAW");
    check(rawAckVerified,
          "RAW exact accepted fake receipt, owner/generation, raw event and queue confirmed; no extra "
          "after quiet interval");
    check(sent.size() == 1 && sent[0].id == 0x10579 && sent[0].extended && !sent[0].fd && !sent[0].brs &&
              sent[0].data == QByteArray::fromHex("0102"),
          "explicit single sends only the complete RAW source to the fake sink");
    CanPacket dbcExpected;
    dbcExpected.id = 0x321;
    dbcExpected.extended = false;
    dbcExpected.fd = true;
    dbcExpected.brs = true;
    dbcExpected.esi = false;
    dbcExpected.data = QByteArray::fromHex("1B0000000000000000000000");
    const bool readyDbc = check(
        choose(0) && rawAckVerified && mode->currentIndex() == 0 && hub.txArmed() && send->isEnabled() && sent.size() == 1 &&
            receipts.size() == 1 && receipts.first().accepted && hub.health().txDepth == 0,
        "only explicit valid DBC mode is selected, armed and ready after acknowledged RAW");
    check(readyDbc && sendAndAwait(2, dbcExpected, activeGeneration, "DBC"),
          "DBC exact accepted fake receipt, owner/generation, raw event and queue confirmed; no extra "
          "after quiet interval");
    check(sent.size() == 2 && sent[1].id == 0x321 && !sent[1].extended && sent[1].fd && sent[1].brs &&
              sent[1].data == QByteArray::fromHex("1B0000000000000000000000"),
          "explicit DBC single encodes only its selected signal, ID and flags");
    save->click();
    check(table->rowCount()==1 && table->item(0,0)->text()=="dbc-only" && sent.size()==2 && receipts.size()==2,
          "Save persists only the currently visible validated source without transmitting");
    const auto project=editor.config(); editor.applyConfig(project);
    check(mode->currentIndex()==1 && id->text().isEmpty() && hex->text().isEmpty() && name->text().isEmpty() &&
          !send->isEnabled() && !hub.txArmed() && table->rowCount()==1,
          "same-channel project change retains only its saved rows, not RAW memory or permission");
    choose(0); check(message->currentIndex()==-1 && id->text().isEmpty() && !send->isEnabled(),
                      "old DBC selection and physical values are not restored across projects");
    choose(1); check(id->text().isEmpty() && sent.size()==2 && receipts.size()==2,"switching back cannot revive previous project RAW");
    hub.endExternalCan();
    check(hub.beginExternalCan({"CAN0"},false,&error),"open only an in-process listen-only session");
    editor.setWorkspaceBinding("CAN0",true,hub.externalCanGeneration());
    id->setText("0x579"); hex->setText("AA"); choose(0); message->setCurrentIndex(0);
    if (!check(field()!=nullptr,"fresh DBC input exists in read-only session")) return 1;
    field()->setText("2"); choose(1); send->click(); choose(0); send->click(); spin(60);
    check(!hub.txArmed() && !send->isEnabled() && sent.size()==2 && receipts.size()==2 && !hub.health().txDepth,
          "valid independent drafts remain non-transmittable in a listen-only session");
    hub.endExternalCan();
    { EventHub writer; writer.startMock(); const bool ok=writer.startRecording(temp.filePath("mock.rdl"),&error);
      spin(150); writer.stopRecording(); writer.stopMock(); if(!check(ok,"record local synthetic replay fixture")) return 1; }
    check(hub.loadReplay(temp.filePath("mock.rdl"),&error),"enter actual replay mode");
    choose(1); send->click(); choose(0); send->click(); spin(40);
    check(hub.replayMode() && !hub.txArmed() && !send->isEnabled() && sent.size()==2 && receipts.size()==2 && !hub.health().txDepth,
          "keyboard source changes and both single buttons cannot transmit during replay");
    return failures ? 1 : 0;
}
