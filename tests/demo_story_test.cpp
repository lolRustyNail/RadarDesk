// SPDX-License-Identifier: MIT
#include "core/demo_story.h"
#include "dbc/dbc.h"
#include <QCoreApplication>
#include <QDebug>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>

using namespace rd;
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    bool pass = true;
    auto check = [&](bool ok, const char *label) {
        pass &= ok;
        qInfo() << (ok ? "PASS" : "FAIL") << label;
    };
    const auto token = DemoStory::makeToken();
    const auto steps = DemoStory::create(token);
    check(steps.size() == 18 && DemoStory::create("bad/token").isEmpty(),
          "Named deterministic fixture and invalid token rejected");
    EventHub hub;
    hub.stopMock();
    hub.stopAllTx();
    QTemporaryDir tmp;
    QString error;
    const QString path = tmp.filePath("acceptance.jsonl");
    check(tmp.isValid() && hub.startRecording(path, &error), "Real JSONL recorder opened");
    if (!hub.recording())
        return 1;
    int last = 0;
    for (const auto &s : steps) {
        const int delay = s.offsetMs - last;
        if (delay) {
            QEventLoop wait;
            QTimer::singleShot(delay, Qt::PreciseTimer, &wait, &QEventLoop::quit);
            wait.exec();
        }
        hub.injectMock(s.event);
        last = s.offsetMs;
    }
    hub.stopRecording();
    const auto live = hub.snapshot();
    const auto result = DemoStory::verify(live, token);
    check(result.valid && result.matched == steps.size() && live.size() == steps.size(),
          "Clean actual hub recorded exactly 18 fixture events, passive");
    if (!result.valid)
        qWarning() << result.error;
    check(result.can0Seq && result.can1Seq && result.warnFinalSeq && result.logFinalSeq &&
              result.consoleFinalSeq,
          "Stable role sequence references");
    check(result.warnToCan0Ns >= 100000000LL && result.near100to200ms == (result.warnToCan0Ns <= 200000000LL),
          "Actual WARN to CAN0 host clock delta, not forced timestamp");
    qInfo() << "Measured host delta ms:" << double(result.warnToCan0Ns) / 1e6;
    auto bySeq = [&](quint64 seq) {
        for (const auto &e : live)
            if (e.seq == seq)
                return e;
        return RawEvent{};
    };
    const auto can0 = bySeq(result.can0Seq), can1 = bySeq(result.can1Seq);
    check(can0.channel == "CAN0" && can1.channel == "CAN1" && can0.can.id == 0x321 && can1.can.id == 0x321 &&
              can0.can.fd && can1.can.fd && dlcForLen(can0.can.data.size()) == 9 &&
              dlcForLen(can1.can.data.size()) == 9 && can0.can.data != can1.can.data,
          "Same ID different channel, valid FD/DLC9 distinct payload");
    LineAssembler log, console, warn;
    QStringList l, c, w;
    for (const auto &e : live) {
        if (e.serial)
            w += warn.feed(e.data);
        else if (e.can.id == 0x100)
            l += log.feed(e.can.data);
        else if (e.can.id == 0x580)
            c += console.feed(e.can.data);
    }
    check(l == QStringList{"[INFO] bench OK"} && c == QStringList{"ACCEPT READY"} &&
              w == QStringList{"[WARN] sensor"},
          "Actual CRLF split reassembly exact across raw terminal fragments");
    DbcDatabase db;
    QMap<QString, double> v0, v1;
    check(db.loadText(DemoStory::dbcText(), &error), "Generic acceptance DBC loads");
    const auto *msg = db.find(0x321);
    check(msg && db.decode(*msg, can0.can.data, &v0, &error) && db.decode(*msg, can1.can.data, &v1, &error) &&
              v0.value("DemoLevel") == 25 && v0.value("Mode") == 1 && v0.value("DemoValue") == 1000 &&
              v1.value("DemoLevel") == 50 && v1.value("Mode") == 2 && v1.value("DemoValue") == 4660,
          "DBC golden physical values independent across channels");
    const auto trend = [&](const QStringList &roles, const QVector<double> &values) {
        for (int i = 0; i < roles.size(); ++i) {
            QMap<QString, double> decoded;
            const auto e = bySeq(result.roleSeq.value(roles[i]));
            if (!msg || !db.decode(*msg, e.can.data, &decoded, &error) ||
                decoded.value("DemoLevel") != values[i])
                return false;
        }
        return true;
    };
    check(trend({"sensor_can0_before", "sensor_can0", "sensor_can0_after", "sensor_can0_later"},
                {10, 25, 45, 30}) &&
              trend({"sensor_can1_before", "sensor_can1", "sensor_can1_after", "sensor_can1_later"},
                    {35, 50, 70, 55}),
          "Four distinct engineering trend points per channel");
    auto wrong = live;
    for (auto &e : wrong)
        if (e.seq == result.can1Seq) {
            e.channel = "CAN0";
            break;
        }
    check(!DemoStory::verify(wrong, token).valid, "Strict verifier rejects channel substitution");
    wrong = live;
    wrong.append(live.last());
    check(!DemoStory::verify(wrong, token).valid, "Strict verifier rejects duplicate");
    wrong = live;
    for (auto &e : wrong)
        if (e.seq == result.can1Seq) {
            e.can.data[0] = char(0x31);
            e.data = e.can.data;
            break;
        }
    check(!DemoStory::verify(wrong, token).valid, "Strict verifier rejects payload substitution");
    wrong = live;
    for (auto &e : wrong)
        if (e.seq == result.can0Seq) {
            e.can.id = 0x322;
            break;
        }
    check(!DemoStory::verify(wrong, token).valid, "Strict verifier rejects CAN identity substitution");
    check(hub.loadReplay(path, &error) && hub.replayMode(), "Strict JSONL replay opened");
    const auto replay = DemoStory::verify(hub.snapshot(), token);
    check(replay.valid && hub.snapshot().size() == steps.size() && replay.roleSeq == result.roleSeq &&
              replay.warnToCan0Ns == result.warnToCan0Ns && !hub.txArmed(),
          "Replay exact identity, sequence, host delta and TX locked");
    return pass ? 0 : 1;
}
