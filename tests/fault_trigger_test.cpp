// SPDX-License-Identifier: MIT
#include "core/fault_trigger.h"
#include "ui/fault_trigger_panel.h"
#include "ui/theme.h"
#include <QLabel>
#include <QFileInfo>
#include <QApplication>
#include <QPushButton>
#include <QDebug>
#include <QTableWidget>
using namespace rd;
namespace {
int failures = 0;
void check(bool v, const char *name) {
    qInfo().noquote() << (v ? "PASS" : "FAIL") << name;
    if (!v)
        ++failures;
}
TriggerObservation obs(quint64 seq, qint64 t, QString text = QStringLiteral("[WARN] synthetic")) {
    TriggerObservation o;
    o.role = TriggerRole::CanLog;
    o.channel = "CAN0";
    o.sourceKey = "mock/CAN0/rx";
    o.epoch = 1;
    o.firstSeq = seq;
    o.lastSeq = seq;
    o.firstMonoNs = t;
    o.lastMonoNs = t;
    o.complete = true;
    o.text = text;
    return o;
}
} // namespace
int main(int argc, char **argv) {
    QApplication a(argc, argv);
    theme::apply(a, theme::Density::Compact, theme::Appearance::Light);
    FaultTriggerEngine e;
    QString error;
    TriggerRule rule{"warn", "warn", TriggerRole::CanLog, "CAN0", false, 1000};
    check(e.setRules({rule}, &error) && !e.armed(), "Rules loaded but not armed");
    check(e.observe(obs(1, 100)).isEmpty(), "Unarmed never triggers");
    check(e.arm(true), "Explicit arm");
    auto h = e.observe(obs(1, 100));
    check(h.size() == 1 && h[0].lastSeq == 1 && h[0].firstMonoNs == 100, "Hit carries exact raw identity");
    check(e.observe(obs(1, 100)).isEmpty(), "Duplicate overlapping observation suppressed");
    check(e.observe(obs(2, 500000100)).isEmpty(), "Rule cooldown enforced");
    check(e.observe(obs(3, 1000000100)).size() == 1, "Cooldown expiration");
    auto wrong = obs(4, 2000000100);
    wrong.channel = "CAN1";
    check(e.observe(wrong).isEmpty(), "Independent exact channel");
    wrong = obs(5, 2000000100);
    wrong.role = TriggerRole::Uart;
    check(e.observe(wrong).isEmpty(), "Source role filter");
    wrong = obs(6, 2000000100);
    wrong.complete = false;
    check(e.observe(wrong).isEmpty(), "Reject incomplete fragment");
    wrong = obs(7, 2000000100);
    wrong.uncertain = true;
    check(e.observe(wrong).isEmpty(), "Reject uncertain text");
    wrong = obs(8, 2000000100);
    wrong.tx = true;
    check(e.observe(wrong).isEmpty(), "Never triggers on TX");
    wrong = obs(9, 2000000100);
    wrong.replay = true;
    check(e.observe(wrong).isEmpty(), "Never triggers replay observation");
    e.setReplayMode(true);
    check(!e.armed() && !e.arm(true), "Replay hard disarm");
    e.setReplayMode(false);
    check(!e.armed(), "Leave replay remains locked");
    auto cfg = e.config();
    check(e.applyConfig(cfg, &error) && !e.armed() && e.rules().size() == 1,
          "Config persists rule but not authorization");
    check(!e.setRules({TriggerRule{"bad", "", TriggerRole::Any, "", false, 1000}}, &error),
          "Empty wildcard rule rejected");
    FaultTriggerPanel panel;
    check(panel.applyConfig(cfg, &error), "Native panel loads rule draft");
    auto *arm = panel.findChild<QPushButton *>("faultTriggerArm");
    auto *hits = panel.findChild<QTableWidget *>("faultHitsTable");
    quint64 out = 0, navigate = 0;
    QObject::connect(&panel, &FaultTriggerPanel::bookmarkRequested, &panel,
                     [&](const TriggerHit &h) { out = h.lastSeq; });
    QObject::connect(&panel, &FaultTriggerPanel::eventRequested, &panel, [&](quint64 s) { navigate = s; });
    arm->click();
    panel.observe(obs(10, 5000000000));
    check(panel.armed() && out == 10 && hits->rowCount() == 1,
          "Native explicit arm creates passive bookmark");
    hits->setCurrentCell(0, 0);
    panel.findChild<QPushButton *>("faultGoHit")->click();
    check(navigate == 10, "Native hit selection locates original sequence");
    panel.resize(250, 550);
    panel.show();
    a.processEvents();
    auto *status = panel.findChild<QLabel *>("faultTriggerStatus");
    check(status && status->property("rdState").toString() == "success",
          "Armed passive rule semantic status");
    if (argc > 1)
        check(panel.grab().save(QString::fromLocal8Bit(argv[1])), "Light fault panel screenshot");
    theme::setAppearance(a, theme::Appearance::Dark);
    a.processEvents();
    check(panel.armed() && hits->rowCount() == 1 && status->property("rdState").toString() == "success",
          "Dark switch preserves passive rule and observed hit");
    if (argc > 1) {
        const QFileInfo file(QString::fromLocal8Bit(argv[1]));
        check(panel.grab().save(file.absolutePath() + "/" + file.completeBaseName() + "-dark.png"),
              "Dark fault panel screenshot");
    }

    panel.setReplayMode(true);
    panel.observe(obs(11, 7000000000));
    check(!panel.armed() && out == 10, "Native replay forbids auto bookmarks");
    check(status->property("rdState").toString() == "muted" && !arm->isEnabled(),
          "Replay status stays distinct in dark mode");
    panel.resetScene();
    check(hits->rowCount() == 0 && !panel.armed(), "Reset clears transient UI");
    return failures ? 1 : 0;
}
