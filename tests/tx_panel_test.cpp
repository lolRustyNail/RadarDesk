// SPDX-License-Identifier: MIT
#include "ui/tx_panel.h"
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QApplication>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QSplitter>
#include <QComboBox>
#include <QTableWidget>
#include <QHeaderView>
#include <QFontMetrics>
#include <QJsonArray>
#include <QMessageBox>
#include <QTemporaryDir>
#include <QFile>
#include <QEventLoop>
#include <QTimer>
#include <cstdio>

using namespace rd;
namespace {
int failures = 0;
void check(bool okay, const char *name) {
    std::fprintf(stderr, "%s %s\n", okay ? "PASS" : "FAIL", name);
    if (!okay)
        ++failures;
}
void waitMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
void approveDialog() {
    QTimer::singleShot(0, []() {
        for (auto *w : QApplication::topLevelWidgets())
            if (auto *box = qobject_cast<QMessageBox *>(w)) {
                if (auto *yes = box->button(QMessageBox::Yes)) {
                    yes->click();
                    return;
                }
            }
    });
}
QJsonObject job(QString channel, QString id, int offset) {
    return {{"name", QStringLiteral("Synthetic sequence")},
            {"channel", channel},
            {"id", id},
            {"fd", true},
            {"extended", false},
            {"brs", true},
            {"data", QStringLiteral("01 02")},
            {"periodic", false},
            {"interval", 100},
            {"sequence", true},
            {"offset", offset}};
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app);
    EventHub hub;
    hub.startMock();
    TxPanel panel(&hub, nullptr, true); // explicit legacy/demo fixture only
    panel.resize(780, 610);
    panel.show();
    QApplication::processEvents();
    check(panel.width() <= 810 && panel.height() <= 650 && panel.findChild<QSplitter *>("txWorkbenchSplit"),
          "compact workbench fits central dock at 780 x 610 with splitter");
    if (qEnvironmentVariableIsSet("RD_TX_SCREENSHOT"))
        panel.grab().save(qEnvironmentVariable("RD_TX_SCREENSHOT"));

    auto *preview = panel.findChild<QLabel *>("txHexPreview");
    auto *table = panel.findChild<QTableWidget *>("txJobs");
    auto *mode = panel.findChild<QComboBox *>("txMode");
    auto *channel = panel.findChild<QComboBox *>("txChannel");
    auto *startSequence = panel.findChild<QPushButton *>("txRunSequence");
    auto *stopSequence = panel.findChild<QPushButton *>("txStopSequence");
    auto *send = panel.findChild<QPushButton *>("txSendOnce");
    const auto initialHex = preview->text();
    const auto lightSurface = theme::tokens().surfaceAlt;
    theme::setAppearance(app, theme::Appearance::Dark);
    QApplication::processEvents();
    panel.refreshTheme();
    check(theme::currentAppearance() == theme::Appearance::Dark &&
              theme::tokens().surfaceAlt != lightSurface &&
              preview->styleSheet().contains(theme::tokens().surfaceAlt.name()) &&
              preview->text() == initialHex && !hub.txArmed() && send->isEnabled(),
          "dark appearance recolors preview without changing DBC draft or TX authorization");
    if (qEnvironmentVariableIsSet("RD_TX_DARK_SCREENSHOT"))
        panel.grab().save(qEnvironmentVariable("RD_TX_DARK_SCREENSHOT"));
    theme::setAppearance(app, theme::Appearance::Light);
    QApplication::processEvents();
    panel.refreshTheme();
    check(preview->styleSheet().contains(theme::tokens().surfaceAlt.name()) && preview->text() == initialHex,
          "light appearance restores token colors without draft changes");
    check(preview && preview->text().contains("32 01 03 E8"),
          "synthetic DBC physical values encode to initial preview");
    check(table && table->rowCount() >= 2 && !hub.txArmed(), "initial rows are drafts only");
    check(send->isEnabled() && !hub.health().txDepth, "running simulation permits a manual send without queuing on open");
    if (table->rowCount() > 1) {
        table->cellWidget(1, 7)->findChild<QPushButton *>("txEditJob")->click();
        check(mode->currentIndex() == 0 && preview->text().contains("32 01 03 E8"),
              "DBC draft edit losslessly restores physical values");
        panel.findChild<QPushButton *>("txCancelEdit")->click();
    }

    check(panel.databaseForChannel("CAN0") && !panel.databaseForChannel("CAN1"),
          "independent default DBC mappings");
    auto original = panel.config();
    auto changedDrafts = original.value("jobs").toArray();
    auto stale = changedDrafts.at(1).toObject();
    stale["dbcRevision"] = QString(64, '0');
    changedDrafts.replace(1, stale);
    auto staleCfg = original;
    staleCfg["jobs"] = changedDrafts;
    panel.applyConfig(staleCfg);
    hub.setTxArmed(true);
    auto *staleStart = table->cellWidget(1, 7)->findChild<QPushButton *>("txStartJob");
    check(!staleStart->isEnabled() && table->item(1, 6)->text().contains(QStringLiteral("待复核")),
          "Stale DBC draft is blocked even after explicit arm");
    panel.applyConfig(original);
    hub.setTxArmed(true);
    check(table->cellWidget(1, 7)->findChild<QPushButton *>("txStartJob")->isEnabled(),
          "Original DBC fingerprint and exact encoded draft restored");
    auto altered = original.value("jobs").toArray();
    auto modified = altered.at(1).toObject();
    modified["data"] = QStringLiteral("32 01 03 E8 00 00 00 00 00 00 00 01");
    altered.replace(1, modified);
    auto modifiedCfg = original;
    modifiedCfg["jobs"] = altered;
    panel.applyConfig(modifiedCfg);
    hub.setTxArmed(true);
    check(!table->cellWidget(1, 7)->findChild<QPushButton *>("txStartJob")->isEnabled(),
          "Edited undefined payload bits require explicit raw draft, never implicit DBC TX");
    panel.applyConfig(original);
    QTemporaryDir temp;
    const QString path = temp.filePath("synthetic.dbc");
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write("VERSION \"synthetic\"\nBU_: Demo\nBO_ 777 Synthetic: 2 Demo\n SG_ DemoSignal : 0|8@1+ (1,0) "
            "[0|255] \"\" Demo\n");
    f.close();
    QString error;
    check(panel.loadDbc("CAN1", path, &error) && panel.databaseForChannel("CAN1"), "CAN1 import independent");
    channel->setCurrentText("CAN1");
    check(panel.databaseForChannel("CAN0")->messages().first().id == 0x321 &&
              panel.databaseForChannel("CAN1")->messages().first().id == 777,
          "CAN0 mapping unchanged after CAN1 import");
    mode->setCurrentIndex(1);
    QJsonObject cfg = panel.config();
    check(cfg.value("dbcPaths").toObject().value("CAN1").toString() == path, "persisted per-channel mapping");
    cfg["jobs"] = QJsonArray{job("CAN0", "0x222", 0), job("CAN1", "0x223", 500), job("CAN0", "0xZZ", 0)};
    hub.setTxArmed(true);
    panel.applyConfig(cfg);
    check(!hub.txArmed() && table->rowCount() == 2, "restore disarms and rejects invalid saved job");
    hub.setTxArmed(true);
    check(startSequence->isEnabled(), "sequence ready after explicit arm");
    approveDialog();
    startSequence->click();
    waitMs(100);
    stopSequence->click();
    waitMs(550);
    bool first = false, second = false;
    for (const auto &e : hub.snapshot())
        if (e.tx) {
            first |= e.can.id == 0x222;
            second |= e.can.id == 0x223;
        }
    check(first && !second, "sequence first step sent, later canceled before its offset");
    check(!stopSequence->isEnabled(), "sequence stop state cleared");
    auto *duplicate = table->cellWidget(0, 7)->findChild<QPushButton *>("txCopyJob");
    duplicate->click();
    check(table->rowCount() == 3, "row copy makes a new draft");
    auto *edit = table->cellWidget(2, 7)->findChild<QPushButton *>("txEditJob");
    edit->click();
    check(panel.findChild<QPushButton *>("txCancelEdit")->isVisible(), "row edit opens draft");
    panel.findChild<QPushButton *>("txCancelEdit")->click();
    auto *remove = table->cellWidget(2, 7)->findChild<QPushButton *>("txDeleteJob");
    remove->click();
    check(table->rowCount() == 2, "row delete removes draft");
    auto singleDraft = job("CAN0", "0x224", 0);
    singleDraft["sequence"] = false;
    auto periodicDraft = job("CAN0", "0x225", 0);
    periodicDraft["sequence"] = false;
    periodicDraft["periodic"] = true;
    periodicDraft["interval"] = 100;
    cfg["jobs"] = QJsonArray{singleDraft, periodicDraft};
    panel.applyConfig(cfg);
    auto *selectedStart = panel.findChild<QPushButton *>("txStartSelected");
    auto *selectedStop = panel.findChild<QPushButton *>("txStopSelected");
    table->setCurrentCell(0, 0);
    check(selectedStart->isEnabled() && !hub.txArmed(), "selected Mock task needs no separate unlock");
    selectedStart->click();
    waitMs(100);
    bool accepted = false;
    for (const auto &e : hub.snapshot())
        if (e.tx && e.can.id == 0x224)
            accepted = true;
    check(accepted && table->item(0, 5)->text().contains("1 / 1"),
          "selected single task accepted and mock publication observed");
    table->setCurrentCell(1, 0);
    approveDialog();
    selectedStart->click();
    waitMs(160);
    check(selectedStop->isEnabled(), "selected stop enabled for active periodic task");
    selectedStop->click();
    waitMs(60);
    int before = 0, after = 0;
    for (const auto &e : hub.snapshot())
        if (e.tx && e.can.id == 0x225)
            ++before;
    waitMs(220);
    for (const auto &e : hub.snapshot())
        if (e.tx && e.can.id == 0x225)
            ++after;
    check(before >= 1 && after == before && !selectedStop->isEnabled(),
          "selected stop cancels periodic future work");
    panel.findChild<QPushButton *>("txNewDraft")->click();
    mode->setCurrentIndex(1);
    auto *raw = panel.findChild<QLineEdit *>("txRawHex");
    raw->setText("ZZ");
    check(!send->isEnabled() && !panel.findChild<QPushButton *>("txAddJob")->isEnabled(),
          "invalid raw draft disables immediate send and save");
    raw->setText("11 22");
    check(panel.findChild<QLineEdit *>("txId")->text().isEmpty() &&
          !panel.findChild<QPushButton *>("txAddJob")->isEnabled(),
          "new raw draft does not inherit an old CAN ID, including in the demo workspace");
    panel.findChild<QLineEdit *>("txId")->setText("0x226");
    check(panel.findChild<QPushButton *>("txAddJob")->isEnabled(),
          "valid raw draft may be saved without dispatch");
    auto *name = panel.findChild<QLineEdit *>("txJobName");
    name->setText("Synthetic named draft");
    const int saved = table->rowCount();
    panel.findChild<QPushButton *>("txAddJob")->click();
    check(table->rowCount() == saved + 1 && table->item(saved, 0)->text() == "Synthetic named draft",
          "named draft saved in plan");
    panel.stopAll();
    check(!hub.txArmed(), "global stop revokes permission");
    // Story fixture: identical synthetic dictionaries mapped independently to both channels.
    const QString fixture = temp.filePath("story_demo.dbc");
    QFile fixtureFile(fixture);
    fixtureFile.open(QIODevice::WriteOnly);
    fixtureFile.write("VERSION \"Synthetic story\"\nBU_: Demo\nBO_ 801 Demo_Status: 12 Demo\n"
                      " SG_ DemoLevel : 0|8@1+ (0.5,0) [0|100] \"%\" Demo\n"
                      " SG_ Mode : 8|8@1+ (1,0) [0|2] \"\" Demo\n"
                      " SG_ DemoValue : 23|16@0+ (1,0) [0|65535] \"\" Demo\n"
                      "VAL_ 801 Mode 0 \"IDLE\" 1 \"ACTIVE\" 2 \"TEST\" ;\n");
    fixtureFile.close();
    check(panel.loadDbc("CAN0", fixture, &error) && panel.loadDbc("CAN1", fixture, &error),
          "generic story fixture mapped independently on both buses");
    const QMap<QString, double> storyValues{{"DemoLevel", 25}, {"Mode", 1}, {"DemoValue", 1000}};
    const QByteArray expected = QByteArray::fromHex("320103E80000000000000000");
    const auto oldConfig = panel.config();
    const auto txCount = [&hub] {
        int n = 0;
        for (const auto &e : hub.snapshot())
            if (e.tx)
                ++n;
        return n;
    };
    const int oldTx = txCount();
    const int oldDepth = hub.health().txDepth;
    CanPacket prepared;
    table->setCurrentCell(0, 0);
    panel.findChild<QPushButton *>("txEditSelected")->click();
    check(panel.prepareDbcDraft("CAN1", 0x321, false, true, true, storyValues, "Story draft", &error,
                                &prepared),
          "actual CAN1 DBC editor draft prepared from signal values");
    check(prepared.id == 0x321 && prepared.fd && prepared.brs && !prepared.extended &&
              prepared.data == expected && prepared.data.size() == 12 && dlcForLen(prepared.data.size()) == 9,
          "prepared packet flags, exact payload, actual 12B and DLC9");
    auto *encoded=panel.findChild<QTableWidget *>("txEncodedBytes");
    check(encoded && encoded->rowCount()==2 && encoded->columnCount()==8 && encoded->item(0,0) &&
          encoded->item(0,0)->text()=="32" && encoded->item(1,3) && encoded->item(1,3)->text()=="00" &&
          encoded->item(1,4) && encoded->item(1,4)->text()==QStringLiteral("·"),
          "DBC preview shows 12 encoded bytes and distinguishes unused slots");
    auto *liveSignals=panel.findChild<QTableWidget *>("txSignals");
    const auto *liveLevel=qobject_cast<QLineEdit *>(liveSignals->cellWidget(0,1));
    const auto *liveMode=qobject_cast<QComboBox *>(liveSignals->cellWidget(1,1));
    const auto *liveValue=qobject_cast<QLineEdit *>(liveSignals->cellWidget(2,1));
    check(channel->currentText() == "CAN1" && mode->currentIndex() == 0 &&
              liveLevel && liveLevel->text() == "25" && liveMode && liveMode->currentText() == "ACTIVE" &&
              liveValue && liveValue->text() == "1000" &&
              preview->text() == "32 01 03 E8 00 00 00 00 00 00 00 00" &&
              panel.findChild<QLabel *>("txValidation")->text().contains("DLC 9"),
          "real editor controls and pinned validation/preview reflect CAN1 DBC");
    check(panel.config() == oldConfig && !panel.findChild<QPushButton *>("txCancelEdit")->isVisible() &&
              !hub.txArmed() && send->isEnabled() && hub.health().txDepth == oldDepth && txCount() == oldTx,
          "prefill exits saved-task edit without changing plan, authorization or queue");
    auto invalid = storyValues;
    invalid["DemoLevel"] = 500;
    check(!panel.prepareDbcDraft("CAN1", 0x321, false, true, true, invalid, "Invalid", &error, &prepared) &&
              !error.isEmpty() && channel->currentText() == "CAN1" && preview->text() == hexBytes(expected),
          "invalid range preflight rejected, prior valid editor unchanged");
    check(!panel.prepareDbcDraft("CAN9", 0x321, false, true, true, storyValues, {}, &error) &&
              !panel.prepareDbcDraft("CAN1", 0x321, true, true, true, storyValues, {}, &error) &&
              !panel.prepareDbcDraft("CAN1", 0x321, false, false, false, storyValues, {}, &error) &&
              preview->text() == hexBytes(expected),
          "invalid mapping, frame format and classic oversize rejected");
    hub.setTxArmed(true);
    check(panel.prepareDbcDraft("CAN0", 0x321, false, true, false, storyValues, {}, &error, &prepared) &&
              !prepared.brs && hub.txArmed() && hub.health().txDepth == oldDepth && txCount() == oldTx,
          "armed prefill preserves permission but does not emit or enqueue");
    panel.stopAll();
    hub.stopMock();
    check(panel.prepareDbcDraft("CAN1", 0x321, false, true, true, storyValues, {}, &error, &prepared) &&
              !hub.txArmed() && !send->isEnabled(),
          "offline Mock stopped permits safe editor preview only");
    hub.startMock();
    const QString capture = temp.filePath("story_capture.rdl");
    const bool recorded = hub.startRecording(capture, &error);
    waitMs(150);
    hub.stopRecording();
    check(recorded && hub.loadReplay(capture, &error), "create and enter actual mock replay");
    check(panel.prepareDbcDraft("CAN1", 0x321, false, true, true, storyValues, {}, &error, &prepared) &&
              hub.replayMode() && !hub.txArmed() && !send->isEnabled() && hub.health().txDepth == 0 &&
              preview->text() == hexBytes(expected),
          "DBC editor prefill while replay remains locked, no transmission");
    hub.leaveReplay();
    // No actual hardware: exercise the GUI against an in-process fake acceptance callback.
    hub.stopMock();
    cfg["jobs"] = QJsonArray{singleDraft, periodicDraft, job("CAN0", "0x226", 20)};
    panel.applyConfig(cfg);
    auto *arm = panel.findChild<QPushButton *>("txMockEnable");
    check(hub.beginExternalCan({"CAN0"}, false, &error) && !arm && !send->isEnabled(),
          "physical listen-only UI cannot arm or send");
    hub.endExternalCan();
    check(hub.beginExternalCan({"CAN0"}, true, &error) && !arm && !send->isEnabled(),
          "active bench UI cannot independently authorize physical TX");
    QVector<CanPacket> observed;
    QObject::connect(&hub, &EventHub::physicalCanTxRequested, &panel,
        [&](quint64 request, const QString &ch, const CanPacket &pkt) {
            const auto channelCopy = ch;
            const auto packetCopy = pkt;
            observed.append(packetCopy);
            const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            hub.completeExternalCanTx(request, channelCopy, packetCopy, true, now, QStringLiteral("synthetic callback"));
        });
    hub.setExternalCanTxAuthorized(true);
    table->setCurrentCell(1, 0);
    check(!selectedStart->isEnabled() && !table->cellWidget(1, 7)->findChild<QPushButton *>("txStartJob")->isEnabled() && !startSequence->isEnabled(),
          "active physical periodic and sequence controls locked even after authorization");
    table->setCurrentCell(0, 0);
    check(selectedStart->isEnabled() && !arm, "active single draft is enabled without an unlock button");
    int confirmations = 0;
    QTimer dialogGuard;
    QObject::connect(&dialogGuard,&QTimer::timeout,&panel,[&]{
        if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget())){
            ++confirmations;
            box->reject();
        }
    });
    dialogGuard.start(10);
    check(table->item(0,9)->text()=="01 02" && table->item(0,8)->text().contains("FD") &&
          observed.isEmpty(), "list shows encoded bytes and frame type without sending");
    selectedStart->click();
    waitMs(150);
    check(observed.size() == 1 && observed.first().id == 0x224 && observed.first().data == QByteArray::fromHex("0102") && table->item(0, 6)->text() == QStringLiteral("SDK 已接受"), "explicit fake physical single requested exactly once and SDK acceptance labeled");
    TerminalPanel console(&hub, TerminalPanel::Kind::Console);
    console.setChannel("CAN0");
    auto *cmd = console.findChild<QLineEdit *>("consoleCommand");
    auto *consoleSend = console.findChild<QPushButton *>("consoleSend");
    cmd->setText("HELLO1234");
    check(consoleSend->isEnabled(), "authorized Console physical button enabled");
    consoleSend->click();
    waitMs(180);
    check(confirmations == 0 && observed.size() == 3 && observed[1].id == 0x581 && observed[1].data == QByteArray("HELLO123") && observed[2].data == QByteArray("4\r\n"), "fake Console sends two exact fragments without a modal, final length without padding");
    panel.stopAll();
    check(!hub.txArmed() && !consoleSend->isEnabled() && !selectedStart->isEnabled() && observed.size()==3,
          "stop latches both TX surfaces until an explicit new session grant");
    selectedStart->click(); waitMs(90);
    check(observed.size()==3 && !confirmations,"a blocked second click cannot send");
    hub.setExternalCanTxAuthorized(true);
    selectedStart->click(); panel.stopAll(); waitMs(90);
    check(!hub.txArmed() && observed.size()==3 && hub.health().txDepth==0 && !selectedStart->isEnabled(),
          "immediate stop revokes and cancels a queued row before handoff");
    hub.endExternalCan();

    // Managed normal workspace: no synthetic state and no implicit alias or send.
    {
        EventHub normal;
        normal.setMockAllowed(false);
        normal.seedDemo();
        normal.startMock();
        RawEvent synthetic;
        synthetic.channel = "CAN0";
        synthetic.can.id = 0x123;
        synthetic.can.data = QByteArray::fromHex("0102");
        normal.injectMock(synthetic);
        normal.setTxArmed(true);
        QString reason;
        check(!normal.mockAllowed() && !normal.isMockRunning() && !normal.txArmed() && normal.snapshot().isEmpty() &&
              !normal.enqueueCan("CAN0", synthetic.can, &reason) && !normal.enqueueConsole("CAN0", 0x123, "TEST", true, false, false, &reason),
              "normal hub rejects all synthetic start/seed/injection/arm/send paths");
        check(!normal.injectExternalSerial("SERIAL:TEST", "legacy", &reason) && normal.externalSerialEpoch("SERIAL:TEST") == 0,
              "normal hub rejects unregistered legacy UART injection");
        check(normal.beginExternalSerial("SERIAL:TEST") && normal.externalSerialEpoch("SERIAL:TEST") > 0 && normal.injectExternalSerial("SERIAL:TEST", "explicit", &reason),
              "explicit UART lifecycle remains usable with mock disabled");
        normal.endExternalSerial("SERIAL:TEST");
        check(normal.externalSerialEpoch("SERIAL:TEST") == 0, "closed UART lifecycle epoch hidden");
        TxPanel managed(&normal);
        auto *mc = managed.findChild<QComboBox *>("txChannel");
        auto *mid = managed.findChild<QLineEdit *>("txId");
        auto *mhex = managed.findChild<QLineEdit *>("txRawHex");
        auto *ma = managed.findChild<QPushButton *>("txAddJob");
        auto *ms = managed.findChild<QPushButton *>("txSendOnce");
        auto *mt = managed.findChild<QTableWidget *>("txJobs");
        auto *mstart = managed.findChild<QPushButton *>("txStartSelected");
        auto *msequence = managed.findChild<QPushButton *>("txRunSequence");
        auto *marm = managed.findChild<QPushButton *>("txArm");
        check(!managed.databaseForChannel("CAN0") && mt->rowCount() == 0 && mid->text().isEmpty() && mhex->text().isEmpty() && !mc->isEnabled() && !ma->isEnabled() && !ms->isEnabled() && !marm,
              "fresh managed TX empty, unbound, locked even without explicit setup call");
        const auto initialInspector=managed.inspectorBinding();
        check(initialInspector.managed && initialInspector.channel.isEmpty() &&
              !initialInspector.sourceAvailable && !initialInspector.channelAuthorized,
              "Inspector reads native managed unbound state without altering the panel");
        managed.applyConfig(QJsonObject{});
        check(!managed.databaseForChannel("CAN0") && mt->rowCount() == 0, "normal empty project restore does not synthesize DBC or jobs");
        managed.setWorkspaceBinding("CAN0", false);
        mid->setText("0x321"); mhex->setText("01 02");
        check(mc->currentText() == "CAN0" && !mc->isEnabled() && mc->count() == 1 && ma->isEnabled() && !ms->isEnabled(),
              "explicit disconnected endpoint permits editor draft but never sends or switches alias");
        const auto offlineInspector=managed.inspectorBinding();
        check(offlineInspector.channel=="CAN0" && !offlineInspector.sourceAvailable &&
              !offlineInspector.channelAuthorized, "Inspector differentiates configured alias from available source");
        ma->click();
        check(mt->rowCount() == 1 && mt->item(0,1)->text() == "CAN0", "disconnected configured draft saved for exact bound channel");
        const auto oneDraft = managed.config();
        mid->setText("0x322");
        ma->click();
        auto *up = managed.findChild<QPushButton *>("txMoveUp");
        auto *down = managed.findChild<QPushButton *>("txMoveDown");
        check(mt->rowCount()==2 && up && down && up->isEnabled() && !down->isEnabled(),
              "newly appended draft has one legal move");
        if (mt->rowCount()==2 && up && down) {
            const auto secondId = mt->item(1,2)->text();
            up->click();
            check(mt->currentRow()==0 && mt->item(0,2)->text()==secondId && !up->isEnabled() &&
                  down->isEnabled() && !normal.health().txDepth, "moving a draft preserves selection and never queues it");
            down->click();
            check(mt->currentRow()==1 && mt->item(1,2)->text()==secondId, "draft moves back with the same ID");
        }
        managed.applyConfig(oneDraft);
        mid->setText("0x321"); mhex->setText("01 02");
        QVector<CanPacket> actual;
        bool rejectFake = false;
        QObject::connect(&normal,&EventHub::physicalCanTxRequested,&managed,[&](quint64 token,const QString &ch,const CanPacket &pkt){
            const auto cc=ch; const auto pp=pkt; actual.append(pp);
            const auto now=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            normal.completeExternalCanTx(token,cc,pp,!rejectFake,now,rejectFake ? "simulated adapter refusal" : "fake only");
        });
        check(normal.beginExternalCan({"CAN0"},true,&reason), "fake physical open remains possible with mock disabled");
        const auto gen=normal.externalCanGeneration();
        normal.setExternalCanTxAuthorized(true);
        check(normal.txArmed() && !ms->isEnabled() && !marm, "actual arm never implicitly binds a disconnected view");
        managed.setWorkspaceBinding("CAN1", true, gen);
        normal.setExternalCanTxAuthorized(true);
        check(!ms->isEnabled() && !marm, "wrong physical alias never sends even with forged online flag and arm");
        check(!managed.findChild<QLabel *>("txGateState")->text().contains(QStringLiteral("已授权")),
              "unavailable endpoint never displays another channel's permission");
        const auto wrongInspector=managed.inspectorBinding();
        check(wrongInspector.channel=="CAN1" && !wrongInspector.sourceAvailable && !wrongInspector.channelAuthorized,
              "Inspector rejects unavailable alias despite unrelated global authorization");
        managed.setWorkspaceBinding("CAN0",true,gen);
        check(!normal.txArmed() && !ms->isEnabled() && !marm,"new binding locks TX and clears stale authorization");
        const auto lockedInspector=managed.inspectorBinding();
        check(lockedInspector.channel=="CAN0" && lockedInspector.sourceAvailable && !lockedInspector.channelAuthorized,
              "Inspector distinguishes connected and authorized");
        mid->setText("0x321"); mhex->setText("01 02");
        normal.setExternalCanTxAuthorized(true);
        mt->setCurrentCell(0,0);
        const auto permittedInspector=managed.inspectorBinding();
        check(permittedInspector.channel=="CAN0" && permittedInspector.sourceAvailable && permittedInspector.channelAuthorized,
              "Inspector reflects the existing gate without sending in the simulated controller fixture");
        check(ms->isEnabled() && mstart->isEnabled() && !msequence->isEnabled(), "bound online active connection enables only single real request");
        auto *grid=managed.findChild<QTableWidget *>("txByteGrid");
        auto *length=managed.findChild<QComboBox *>("txLength");
        auto *format=managed.findChild<QComboBox *>("txFrameFormat");
        auto *validation=managed.findChild<QLabel *>("txValidation");
        check(grid && length && format && validation && grid->item(0,1)->text()=="02" &&
              length->currentData().toInt()==2,"editor and byte grid agree");
        mhex->setText("001122334455667788");
        check(!ms->isEnabled() && !ma->isEnabled() && length->currentIndex()==-1 &&
              mhex->text()=="001122334455667788","invalid FD length is never silently padded or sent");
        auto setLength=[&](int bytes){
            const int i=length->findData(bytes);
            length->setCurrentIndex(i);
            QMetaObject::invokeMethod(length,"activated",Qt::DirectConnection,Q_ARG(int,i));
        };
        setLength(12);
        check(mhex->text()=="00 11 22 33 44 55 66 77 88 00 00 00" && grid->rowCount()==2 &&
              validation->text().contains("DLC 9") && ms->isEnabled(),"explicit length edit zero-extends and maps DLC");
        grid->item(1,3)->setText("ab");
        check(mhex->text().endsWith(" AB") && grid->item(1,3)->text()=="AB","editing the last byte updates canonical HEX");
        setLength(64);
        check(grid->rowCount()==8 && grid->item(7,7)->text()=="00" &&
              validation->text().contains("DLC 15"),"64-byte CAN FD grid");
        format->setCurrentIndex(1);
        check(!ms->isEnabled() && length->findData(12)==-1 && grid->rowCount()==8,
              "classic mode rejects an oversized payload without truncating");
        setLength(3);
        check(mhex->text()=="00 11 22" && ms->isEnabled() && actual.isEmpty(),"explicit truncation and edits send nothing");
        format->setCurrentIndex(0);
        mid->setText("0x011"); mhex->setText("121212");
        check(ms->isEnabled() && validation->text().contains("0x011") && validation->text().contains("DLC 3"),
              "exact three-byte FD preview");
        // Capture the actual normal workspace editor; this fixture has only an in-memory fake sink.
        const auto screen=qEnvironmentVariable("RD_MANAGED_TX_SCREENSHOT");
        if (!screen.isEmpty()) {
            managed.resize(940,550); managed.show();
            // Let replaced cell widgets retire and the deferred payload sizing finish.
            waitMs(50);
            check(managed.grab().save(screen),"render managed editor (synthetic fixture)");
            const auto clickArea=[&](QWidget *w){return w && managed.rect().contains(QRect(w->mapTo(&managed,QPoint()),w->size()).center())
                                                       && w->isVisibleTo(&managed);};
            check(clickArea(ms)&&clickArea(grid)&&clickArea(managed.findChild<QPushButton*>("txStopAll")),
                  "manual send, bytes and STOP visible in normal editor");
            const QFont oldHeader=mt->horizontalHeader()->font();
            QFont larger=oldHeader; larger.setPointSize(13); mt->horizontalHeader()->setFont(larger);
            for (int w : {900, 660, 1200}) {
                managed.resize(w,520); app.processEvents(); app.processEvents();
                const auto *counter=managed.findChild<QLabel*>("txPlanSummary");
                const auto headerText=mt->horizontalHeaderItem(9)->text();
                check(mt->columnWidth(9)>=QFontMetrics(larger).horizontalAdvance(headerText)+8 &&
                      counter->fontMetrics().horizontalAdvance(counter->text())<=counter->contentsRect().width() &&
                      counter->toolTip().contains(QStringLiteral("SDK")) && clickArea(ms) &&
                      clickArea(managed.findChild<QPushButton*>("txStopAll")),
                      "HEX heading and summary remain readable without shrinking text or covering actions");
            }
            mt->horizontalHeader()->setFont(oldHeader); managed.resize(940,550); app.processEvents();
        }
        ms->click(); waitMs(140);
        check(!confirmations && actual.size()==1 && actual.first().id==0x011 && actual.first().fd &&
              actual.first().data==QByteArray::fromHex("121212") &&
              managed.findChild<QLabel*>("txNotice")->text().contains(QStringLiteral("SDK 已接受")),
              "single click sends one exact editor frame without a dialog and shows the SDK result");
        auto *rowSend=mt->cellWidget(0,7)->findChild<QPushButton*>("txStartJob");
        rowSend->click();waitMs(125);
        check(actual.size()==2 && actual.last().id==0x321 && actual.last().data==QByteArray::fromHex("0102") &&
              !confirmations, "row click sends saved bytes independently of the current draft");
        ms->click();
        managed.setWorkspaceBinding(QString(),false);waitMs(90);
        check(actual.size()==2 && !normal.txArmed() && !ms->isEnabled() && normal.health().txDepth==0,
              "changing binding cancels the unsubmitted request and blocks the stale draft");
        managed.setWorkspaceBinding("CAN0", true, gen);
        mid->setText("0x321");mhex->setText("01 02");
        normal.endExternalCan();
        check(normal.externalCanGeneration()==0&&!ms->isEnabled(), "physical disconnect invalidates generation and send");
        check(normal.beginExternalCan({"CAN0"},true,&reason)&&normal.externalCanGeneration()!=gen, "same alias reconnect gets new monotonic generation");
        normal.setExternalCanTxAuthorized(true);
        check(!ms->isEnabled()&&!mstart->isEnabled()&&actual.size()==2, "stale alias generation cannot send after new device arm");
        const auto staleInspector=managed.inspectorBinding();
        check(staleInspector.channel=="CAN0" && !staleInspector.sourceAvailable && !staleInspector.channelAuthorized,
              "Inspector never treats same-name stale generation as a current source despite the new global grant");
        managed.setWorkspaceBinding("CAN0",true,normal.externalCanGeneration());
        check(!normal.txArmed()&&!managed.inspectorBinding().channelAuthorized&&actual.size()==2, "rebinding a new generation needs a fresh grant");
        // All operations below use the existing in-process fake CAN sink.
        normal.setExternalCanTxAuthorized(true);
        mt->setCurrentCell(0,0);
        auto *editSelection=managed.findChild<QPushButton *>("txEditSelected");
        auto *cancel=managed.findChild<QPushButton *>("txCancelEdit");
        auto *copy=managed.findChild<QPushButton *>("txCopySelected");
        auto *name=managed.findChild<QLineEdit *>("txJobName");
        auto rowButton=[&](int row){ return mt->cellWidget(row,7)->findChild<QPushButton *>("txStartJob"); };
        copy->click();
        check(mt->rowCount()==2 && mt->currentRow()==1 && mt->item(1,0)->text().endsWith(QStringLiteral("副本")),
              "copy selects the new saved draft, not the source");
        editSelection->click(); mhex->setText("AA BB"); name->setText("Copy edit");
        const auto *snapshot=managed.findChild<QLabel *>("txSelectedTask");
        check(!snapshot->isHidden() && snapshot->text().contains("01 02") && !snapshot->text().contains("AA BB") &&
              mhex->text()=="AA BB", "saved selection preview is distinct from unsaved editor bytes");
        check(mt->item(1,6)->text()==QStringLiteral("编辑中") && !rowButton(1)->isEnabled() &&
              !mstart->isEnabled() && rowButton(0)->isEnabled() && ms->isEnabled(),
              "edited saved row is marked and cannot transmit stale saved bytes; other rows are unaffected");
        rowButton(1)->click(); mstart->click(); waitMs(80);
        check(actual.size()==2 && normal.health().txDepth==0, "neither saved-row action sends while editing");
        ma->click();
        check(mt->item(0,9)->text()=="01 02" && mt->item(1,9)->text()=="AA BB" && rowButton(1)->isEnabled() &&
              actual.size()==2, "saving updates only the copy and does not transmit");
        editSelection->click(); mhex->setText("DE AD"); cancel->click();
        check(mid->text().isEmpty() && mhex->text().isEmpty() && !ms->isEnabled() &&
              mt->item(1,9)->text()=="AA BB" && rowButton(1)->isEnabled(),
              "cancel discards unsaved editor bytes and keeps original saved row");
        mid->setText("0x456"); mhex->setText("DE AD"); name->setText("Previous project");
        auto nextProject=managed.config();
        managed.applyConfig(nextProject);
        check(mt->rowCount()==2 && mt->currentRow()==-1 && mid->text().isEmpty() && mhex->text().isEmpty() &&
              name->text().isEmpty() && !normal.txArmed() && !ms->isEnabled() && actual.size()==2,
              "loading another project forgets editor, selection and permission even on same live fake channel");
        normal.setExternalCanTxAuthorized(true);
        check(!ms->isEnabled() && rowButton(1)->isEnabled() && actual.size()==2,
              "subsequent explicit permission never makes the previous project's unsaved payload sendable");
        auto rows=nextProject.value("jobs").toArray();
        const auto valid=rows.at(0).toObject();
        auto badSequence=valid; badSequence["sequence"]="true";
        auto badOffset=valid; badOffset["offset"]="40";
        auto badDbc=valid; badDbc["dbcDraft"]=1;
        auto lostDbcMarker=valid; lostDbcMarker.remove("dbcDraft"); lostDbcMarker["dbcRevision"]=QString(64,'0');
        auto legacy=valid; legacy.remove("sequence"); legacy.remove("offset"); legacy.remove("dbcDraft"); legacy.remove("dbcRevision");
        nextProject["jobs"]=QJsonArray{badSequence,badOffset,badDbc,lostDbcMarker,legacy};
        managed.applyConfig(nextProject);
        check(mt->rowCount()==1 && managed.findChild<QLabel *>("txNotice")->text().contains(QStringLiteral("忽略 4 条")) &&
              !normal.txArmed() && actual.size()==2, "ignore mistyped plan metadata, preserve legitimate legacy rows");
        rejectFake=true;
        normal.setExternalCanTxAuthorized(true);
        rowButton(0)->click(); waitMs(140);
        auto *feedback=managed.findChild<QLabel *>("txNotice");
        check(actual.size()==3 && !normal.txArmed() && normal.health().txDepth==0 &&
              mt->item(0,6)->text()==QStringLiteral("未确认") && mt->item(0,5)->text()=="1 / 0" &&
              feedback->text().contains("simulated adapter refusal") && !rowButton(0)->isEnabled(),
              "fake SDK rejection marks just the saved row unconfirmed, never accepted or retried");
        normal.setExternalCanTxAuthorized(true);
        mid->setText("0x654"); mhex->setText("12"); ms->click(); waitMs(140);
        bool acceptedRefusal=false;
        for (const auto &ev : normal.snapshot()) acceptedRefusal |= ev.tx && ev.can.id==0x654;
        check(actual.size()==4 && !acceptedRefusal && !normal.txArmed() && !ms->isEnabled() &&
              feedback->text().contains("0x654") && feedback->text().contains(QStringLiteral("未确认")) &&
              feedback->text().contains("simulated adapter refusal") && !feedback->text().contains(QStringLiteral("等待 SDK")),
              "editor exposes fake SDK rejection and does not leave a pending/success label");
        normal.endExternalCan();
    }
    {
        EventHub mock;
        mock.startMock();mock.setTxArmed(true);
        CanPacket p;p.id=0x123;p.data=QByteArray::fromHex("0102");
        check(mock.enqueueCan("CAN0",p), "explicit legacy mock request staged");
        mock.setMockAllowed(false);
        check(!mock.isMockRunning()&&!mock.txArmed()&&mock.health().txDepth==0&&!mock.enqueueCan("CAN0",p), "disabling mock safely stops producer, revokes grant and cancels pending synthetic TX");
    }
    // Stress the hub boundary in process: never touch a real CAN or UART device.
    {
        EventHub guarded;
        guarded.setMockAllowed(false);
        CanPacket p;
        p.id = 0x123;
        p.data = QByteArray::fromHex("0102");
        QString reason;
        const auto steady = [] {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
        };
        quint64 lastEpoch = 0;
        qint64 previousCapture = steady() - 1;
        bool allCycles = true;
        for (int i = 0; i < 128; ++i) {
            const bool active = (i % 2) == 0;
            if (!guarded.beginExternalCan({"CAN0"}, active, &reason) ||
                guarded.externalCanGeneration() <= lastEpoch || guarded.txArmed() ||
                guarded.beginExternalCan({"CAN0"}, true, &reason) ||
                guarded.injectExternalCan("CAN0", p, -1, previousCapture, &reason)) {
                allCycles = false;
                break;
            }
            lastEpoch = guarded.externalCanGeneration();
            previousCapture = steady();
            if (!guarded.injectExternalCan("CAN0", p, -1, previousCapture, &reason) ||
                guarded.snapshot().size() != 1 ||
                guarded.snapshot().last().epoch != lastEpoch ||
                guarded.snapshot().last().sourceSeq != 2 ||
                guarded.health().externalCanDropped != 1) {
                allCycles = false;
                break;
            }
            guarded.setExternalCanTxAuthorized(true);
            if (guarded.txArmed() != active || guarded.enqueueCan("CAN0", p, &reason) != active ||
                guarded.enqueueCan("CAN1", p, &reason)) {
                allCycles = false;
                break;
            }
            guarded.endExternalCan(); // no event loop, all staged frames must be discarded.
            if (guarded.txArmed() || guarded.externalCanGeneration() != 0 || guarded.health().txDepth != 0 ||
                guarded.injectExternalCan("CAN0", p, -1, steady(), &reason) ||
                guarded.enqueueConsole("CAN0", 0x581, "TEST", true, false, false, &reason)) {
                allCycles = false;
                break;
            }
        }
        check(allCycles && lastEpoch == 128, "128 fake CAN lifecycle cycles reject old RX timestamp, wrong aliases, duplicate open, listen-only TX and cancel queue on close");
        guarded.endExternalCan();
        check(guarded.beginExternalCan({"CAN0"}, true, &reason), "new fake active session reserved");
        quint64 request = 0;
        int handoffs = 0;
        bool reentrantClosed = true;
        QObject::connect(&guarded, &EventHub::physicalCanTxRequested, &guarded,
            [&](quint64 token, const QString &, const CanPacket &) { request = token; ++handoffs; });
        QObject::connect(&guarded, &EventHub::physicalTxStopRequested, &guarded, [&] {
            reentrantClosed = reentrantClosed && !guarded.txArmed() && !guarded.enqueueCan("CAN0", p);
        });
        guarded.setExternalCanTxAuthorized(true);
        check(guarded.enqueueCan("CAN0", p) && guarded.enqueueCan("CAN0", p), "two fake active frames queued");
        waitMs(80);
        const auto firstToken = request;
        const auto oldTime = steady();
        check(firstToken != 0 && handoffs == 1 && guarded.health().txDepth == 2,
              "one physical handoff in flight, second waiting; no speculative SDK success");
        guarded.setTxArmed(false);
        check(reentrantClosed && !guarded.txArmed() && guarded.health().txDepth == 1,
              "stop callback sees already closed gate, cancels only not-yet-handed frame");
        guarded.completeExternalCanTx(firstToken, "CAN0", p, true, steady(), "synthetic acknowledgement");
        check(guarded.snapshot().size() == 1 && guarded.snapshot().last().tx && guarded.health().txDepth == 0 &&
              !guarded.txArmed(), "accepted in-flight result after stop truthfully retained without reopening gate");
        guarded.endExternalCan();
        check(guarded.beginExternalCan({"CAN0"}, true, &reason), "reopen fake active same alias");
        guarded.setExternalCanTxAuthorized(true);
        check(guarded.enqueueCan("CAN0", p), "new fake session frame queued");
        waitMs(80);
        const auto secondToken = request;
        guarded.completeExternalCanTx(firstToken, "CAN0", p, true, steady(), "old callback");
        check(secondToken > firstToken && handoffs == 2 && guarded.snapshot().isEmpty() &&
              guarded.health().txDepth == 1 && guarded.txArmed(), "old request token ignored without modifying new in-flight request");
        guarded.completeExternalCanTx(secondToken, "CAN0", p, true, oldTime, "stale timestamp");
        check(guarded.snapshot().isEmpty() && guarded.health().txDepth == 0 && !guarded.txArmed(),
              "current token with capture predating handoff cannot become false TX evidence");
        guarded.setExternalCanTxAuthorized(true);
        check(guarded.enqueueCan("CAN0", p), "fake active queue staged again");
        guarded.stopMock();
        check(reentrantClosed && !guarded.txArmed() && guarded.health().txDepth == 0, "shared stopMock fails closed in real mode and revokes controller gate");
        guarded.endExternalCan();
        const QString port = "SERIAL:SYNTH";
        check(guarded.beginExternalSerial(port, false), "explicit fake UART passive lifecycle open");
        const auto serialEpoch = guarded.externalSerialEpoch(port);
        check(!guarded.beginExternalSerial(port, true) && guarded.externalSerialEpoch(port) == serialEpoch &&
              !guarded.injectExternalSerialTx(port, "synthetic"), "duplicate open cannot replace a live UART epoch or promote its TX capability");
        guarded.endExternalSerial(port);
        check(guarded.beginExternalSerial(port, true) && guarded.externalSerialEpoch(port) > serialEpoch &&
              guarded.injectExternalSerialTx(port, "synthetic"), "closed then explicit new UART TX-capable lifecycle only");
        check(guarded.loadReplay(capture, &reason) && guarded.replayMode() && !guarded.txArmed() &&
              !guarded.externalSerialEpoch(port) && !guarded.injectExternalSerialTx(port, "synthetic") &&
              !guarded.beginExternalSerial(port, true) && !guarded.beginExternalCan({"CAN0"}, true),
              "replay invalidates live fake sessions and denies attempted reopen or TX");
        guarded.leaveReplay();
        guarded.startMock();
        check(!guarded.replayMode() && !guarded.isMockRunning() && !guarded.txArmed() &&
              !guarded.injectExternalSerial(port, "stale") && !guarded.injectExternalSerialTx(port, "stale") &&
              !guarded.enqueueCan("CAN0", p), "leaving replay never restores old grants or Mock fallback");
        TxPanel normal(&guarded);
        auto malicious = QJsonObject{{"armed", true}, {"mock", true}, {"running", true},
                                     {"jobs", QJsonArray{singleDraft, periodicDraft}}, {"dbcPaths", "invalid"}};
        normal.applyConfig(malicious);
        check(!guarded.isMockRunning() && !guarded.txArmed() && guarded.health().txDepth == 0 &&
              !normal.databaseForChannel("CAN0") &&
              !normal.findChild<QPushButton *>("txSendOnce")->isEnabled() &&
              !normal.findChild<QPushButton *>("txRunSequence")->isEnabled(),
              "malformed persisted runtime fields are never restored as authorization, mock or live mapping");
        const auto mapped = normal.loadDbc("CAN0", fixture, &reason) &&
                            normal.loadDbc("CAN1", fixture, &reason);
        normal.setWorkspaceBinding("CAN0", false);
        auto *draftId = normal.findChild<QLineEdit *>("txId");
        auto *draftHex = normal.findChild<QLineEdit *>("txRawHex");
        draftId->setText("0x321");
        draftHex->setText("01 02");
        normal.findChild<QPushButton *>("txAddJob")->click();
        check(mapped && normal.findChild<QTableWidget *>("txJobs")->rowCount() > 0,
              "mapped project has explicit saved task and editor draft before control removal");
        if (guarded.beginExternalCan({"CAN0"}, true, &reason)) {
            normal.setWorkspaceBinding("CAN0", true, guarded.externalCanGeneration());
            guarded.setExternalCanTxAuthorized(true);
        }
        normal.clearWorkspaceDrafts();
        check(normal.findChild<QTableWidget *>("txJobs")->rowCount() == 0 && draftId->text().isEmpty() &&
              draftHex->text().isEmpty() && normal.databaseForChannel("CAN0") &&
              normal.databaseForChannel("CAN1") && normal.dbcPath("CAN0") == fixture &&
              normal.dbcPath("CAN1") == fixture && !guarded.txArmed() && guarded.health().txDepth == 0 &&
              !normal.findChild<QPushButton *>("txSendOnce")->isEnabled(),
              "explicit TX control removal clears task/editor, preserves both DBC mappings and revokes TX");
        guarded.endExternalCan();

    }
    {
        EventHub offline;
        offline.setMockAllowed(false);
        TxPanel editor(&offline);
        editor.setWorkspaceBinding("CAN0",false);
        QString err;
        check(editor.loadDbc("CAN0",fixture,&err),"offline transition fixture has a 12-byte DBC message");
        auto *modeBox=editor.findChild<QComboBox *>("txMode");
        auto *formatBox=editor.findChild<QComboBox *>("txFrameFormat");
        auto *lengthBox=editor.findChild<QComboBox *>("txLength");
        auto *payload=editor.findChild<QLineEdit *>("txRawHex");
        modeBox->setCurrentIndex(1); formatBox->setCurrentIndex(1); payload->setText("01 02");
        check(lengthBox->findData(64)<0,"classic editor offers only valid short lengths");
        modeBox->setCurrentIndex(0);
        check(formatBox->currentIndex()==0 && lengthBox->findData(64)>=0,
              "long DBC switches to FD and refreshes permitted DLC lengths");
        modeBox->setCurrentIndex(1);
        check(formatBox->currentIndex()==1 && lengthBox->findData(64)<0 && lengthBox->currentData().toInt()==2 &&
              payload->text()=="01 02" && !offline.txArmed() && offline.health().txDepth==0,
              "RAW restores its original Classic format, matching DLC options and untouched bytes");
    }
    dialogGuard.stop();
    check(confirmations==0,"no editor, saved row or CAN CLI send confirmation dialogs");
    return failures ? 1 : 0;
}
