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
    TxPanel panel(&hub);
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
              preview->text() == initialHex && !hub.txArmed() && !send->isEnabled(),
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
    check(!send->isEnabled(), "unarmed direct send disabled");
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
    check(!selectedStart->isEnabled(), "selected task cannot start without explicit arm");
    hub.setTxArmed(true);
    check(selectedStart->isEnabled(), "selected start reflects current safe single draft");
    approveDialog();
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
    check(channel->currentText() == "CAN1" && mode->currentIndex() == 0 &&
              panel.findChild<QLineEdit *>("signal_DemoLevel")->text() == "25" &&
              panel.findChild<QComboBox *>("signal_Mode")->currentText() == "ACTIVE" &&
              panel.findChild<QLineEdit *>("signal_DemoValue")->text() == "1000" &&
              preview->text() == "32 01 03 E8 00 00 00 00 00 00 00 00" &&
              panel.findChild<QLabel *>("txValidation")->text().contains("DLC 9"),
          "real editor controls and pinned validation/preview reflect CAN1 DBC");
    check(panel.config() == oldConfig && !panel.findChild<QPushButton *>("txCancelEdit")->isVisible() &&
              !hub.txArmed() && !send->isEnabled() && hub.health().txDepth == oldDepth && txCount() == oldTx,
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
    auto *arm = panel.findChild<QPushButton *>("txArm");
    check(hub.beginExternalCan({"CAN0"}, false, &error) && !arm->isEnabled() && !send->isEnabled(),
          "physical listen-only UI cannot arm or send");
    hub.endExternalCan();
    check(hub.beginExternalCan({"CAN0"}, true, &error) && !arm->isEnabled() && !send->isEnabled() &&
              arm->text().contains(QStringLiteral("设备页授权")),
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
    check(selectedStart->isEnabled() && arm->isEnabled(), "authorized physical single draft enabled; revoke accessible");
    bool dialogExact = false;
    QTimer::singleShot(0, [&] {
        for (auto *w : QApplication::topLevelWidgets())
            if (auto *box = qobject_cast<QMessageBox *>(w)) {
                dialogExact = box->defaultButton() == box->button(QMessageBox::No) && box->text().contains("CAN0") && box->text().contains("0x224", Qt::CaseInsensitive) && box->text().contains("01 02") && box->text().contains("DLC 2");
                box->button(QMessageBox::No)->click();
                return;
            }
    });
    selectedStart->click();
    check(dialogExact && observed.isEmpty() && hub.health().txDepth == 0, "physical single confirmation default No and exact bytes; decline never queued");
    approveDialog();
    selectedStart->click();
    waitMs(150);
    check(observed.size() == 1 && observed.first().id == 0x224 && observed.first().data == QByteArray::fromHex("0102") && table->item(0, 6)->text() == QStringLiteral("SDK 已接受"), "explicit fake physical single requested exactly once and SDK acceptance labeled");
    TerminalPanel console(&hub, TerminalPanel::Kind::Console);
    console.setChannel("CAN0");
    auto *cmd = console.findChild<QLineEdit *>("consoleCommand");
    auto *consoleSend = console.findChild<QPushButton *>("consoleSend");
    cmd->setText("HELLO1234");
    bool exactConsole = false;
    QTimer::singleShot(0, [&] {
        for (auto *w : QApplication::topLevelWidgets())
            if (auto *box = qobject_cast<QMessageBox *>(w)) {
                exactConsole = box->defaultButton() == box->button(QMessageBox::No) && box->text().contains("48 45 4C 4C 4F 31 32 33") && box->text().contains("34 0D 0A") && box->text().contains(QStringLiteral("2 帧"));
                box->button(QMessageBox::Yes)->click();
                return;
            }
    });
    check(consoleSend->isEnabled(), "authorized Console physical button enabled");
    consoleSend->click();
    waitMs(180);
    check(exactConsole && observed.size() == 3 && observed[1].id == 0x581 && observed[1].data == QByteArray("HELLO123") && observed[2].data == QByteArray("4\r\n"), "explicit fake Console confirms exact two fragments, final length without padding");
    arm->click();
    check(!hub.txArmed() && !consoleSend->isEnabled() && !selectedStart->isEnabled(), "physical revoke immediately disables both TX surfaces");
    hub.endExternalCan();
    return failures ? 1 : 0;
}
