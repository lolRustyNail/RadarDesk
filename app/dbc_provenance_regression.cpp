// SPDX-License-Identifier: MIT
#include "app/dbc_provenance_regression.h"
#include "app/mainwindow.h"
#include "dbc/dbc_start_provenance.h"
#include "ui/dbc_browser.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>

namespace rd {
namespace {
void settle(int ms = 100) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
    QApplication::processEvents();
}
bool writeFile(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size() && file.flush();
}
QByteArray bytesOfFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
QByteArray hashFile(const QString &path) {
    return QCryptographicHash::hash(bytesOfFile(path), QCryptographicHash::Sha256);
}
void inject(EventHub *hub, const QString &channel) {
    RawEvent event;
    event.channel = channel;
    event.can.id = 0x321;
    event.can.data = QByteArray(1, char(50));
    event.data = event.can.data;
    event.note = QStringLiteral("Synthetic DBC provenance fixture");
    hub->injectMock(event);
}
bool writeFixture(const QString &path, const QJsonObject &metadata, QString *error) {
    EventHub fixture;
    if (!fixture.startRecording(path, metadata, error)) return false;
    inject(&fixture, QStringLiteral("CAN0"));
    inject(&fixture, QStringLiteral("CAN1"));
    fixture.stopRecording();
    return fixture.health().recorded == 2 && fixture.health().recordDropped == 0 &&
           !fixture.txArmed();
}
} // namespace
int runDbcProvenanceRegression(MainWindow &w, const QString &screens) {
    int checks = 0;
    bool okay = true;
    const auto check = [&](bool good, const QString &name) {
        ++checks;
        okay &= good;
        qInfo().noquote() << (good ? "PASS" : "FAIL") << name;
        return good;
    };
    w.hub()->stopMock();
    settle();
    QTemporaryDir temp;
    if (!check(temp.isValid() && !w.deviceWorkspaceMode() && !w.hub()->isMockRunning() && !w.hub()->txArmed(),
               "isolated native Mock fixture stopped; no live hardware or TX")) return 1;
    const QByteArray sourceA = "BO_ 801 SyntheticLevel: 1 Demo\n SG_ Level : 0|8@1+ (0.5,0) [0|255] \"%\" Demo\n";
    auto sourceB = sourceA;
    sourceB.replace("(0.5,0)", "(1,0)");
    const auto pathA = temp.filePath("a/SameName.dbc"), pathB = temp.filePath("b/SameName.dbc");
    const auto pathC = temp.filePath("restored/SameName.dbc");
    if (!check(QDir().mkpath(temp.filePath("a")) && QDir().mkpath(temp.filePath("b")) &&
               QDir().mkpath(temp.filePath("restored")) &&
               writeFile(pathA, QByteArray::fromHex("EFBBBF") + sourceA) && writeFile(pathB, sourceB) &&
               writeFile(pathC, sourceA), "write independent same-name UTF-8 fixture definitions")) return 1;
    const auto hashA = QCryptographicHash::hash(sourceA, QCryptographicHash::Sha256);
    const auto hashB = QCryptographicHash::hash(sourceB, QCryptographicHash::Sha256);
    const auto fpA = DbcStartFingerprint{DbcStartState::Mapped, hashA};
    const auto fpB = DbcStartFingerprint{DbcStartState::Mapped, hashB};
    const auto absent = DbcStartFingerprint{DbcStartState::Unmapped, {}};
    const auto unknown = DbcStartFingerprint{};
    const auto canonical = writeDbcStartMappings({{fpA, absent}});
    const auto wrapped = QJsonObject{{"dbcProvenanceAtStart", canonical}};
    check(readDbcStartMappings(wrapped) == DbcStartMappings{{fpA, absent}}, "exact canonical channel fingerprints round trip");
    check(readDbcStartMappings({{"dbcChannels", QJsonObject{{"CAN0", "mapped"}}}}) == DbcStartMappings{},
          "old mapped markers alone do not establish provenance");
    auto unsupported = canonical; unsupported["algorithm"] = "other-hash-v2";
    check(readDbcStartMappings({{"dbcProvenanceAtStart", unsupported}}) == DbcStartMappings{}, "unsupported algorithm is unknown");
    auto bad = canonical;
    auto channels = bad["channels"].toObject();
    channels["CAN0"] = QJsonObject{{"state", "mapped"}, {"sha256", QString(64, 'Z')}};
    bad["channels"] = channels;
    check(readDbcStartMappings({{"dbcProvenanceAtStart", bad}}) == DbcStartMappings{{unknown, absent}},
          "invalid digest only invalidates affected channel");
    check(readDbcStartFingerprint(QJsonObject{{"state", "mapped"}, {"sha256", QString(63, 'a')}}) == unknown &&
          readDbcStartFingerprint(QJsonObject{{"state", "mapped"}, {"sha256", 42}}) == unknown &&
          readDbcStartFingerprint(QJsonObject{{"state", "unmapped"}, {"sha256", QString(64, 'a')}}) == unknown,
          "wrong length, type and contradictory state are unknown");
    check(readDbcStartFingerprint(QJsonObject{{"state", "mapped"}, {"sha256", QString::fromLatin1(hashA.toHex())},
                                              {"path", pathA}}) == unknown,
          "unknown content/path fields cannot be accepted as recognized provenance");
    check(compareDbcStart(fpA, fpA) == DbcStartComparison::SameDefinition &&
          compareDbcStart(fpA, fpB) == DbcStartComparison::Different &&
          compareDbcStart(fpA, absent) == DbcStartComparison::Different &&
          compareDbcStart(absent, absent) == DbcStartComparison::BothUnmapped &&
          compareDbcStart(unknown, unknown) == DbcStartComparison::Unknown,
          "exact comparison distinguishes match, mismatch, absence, unknown");
    QString why;
    auto *tx = w.txPanel();
    if (!check(tx->loadDbc("CAN0", pathA, &why) && tx->loadDbc("CAN1", pathC, &why),
               "explicitly load two current channel definitions: " + why)) return 1;
    check(tx->databaseForChannel("CAN0")->fingerprint() == hashA &&
          hashFile(pathA) != hashA && tx->databaseForChannel("CAN1")->fingerprint() == hashA,
          "fingerprint covers exact parser input, not BOM or file basename");
    auto *browser = w.findChild<DbcBrowser *>();
    auto *provenance = browser ? browser->findChild<QLabel *>("dbcStartProvenance") : nullptr;
    auto *replayBar = w.findChild<QWidget *>("replayTransport");
    auto *inspect = w.findChild<QTextBrowser *>("eventInspector");
    if (!check(browser && provenance && replayBar && inspect && provenance->isHidden(), "provenance row is replay-only")) return 1;
    const auto capture = temp.filePath("start-fingerprint.jsonl");
    if (!check(w.startRecordingAt(capture, &why), "real MainWindow opens local capture: " + why)) return 1;
    inject(w.hub(), "CAN0");
    settle(40);
    check(tx->loadDbc("CAN0", pathB, &why) && tx->databaseForChannel("CAN0")->fingerprint() == hashB,
          "legitimate current definition changes during recording");
    inject(w.hub(), "CAN0");
    inject(w.hub(), "CAN1");
    w.stopRecording();
    const auto raw = bytesOfFile(capture);
    const auto wholeHash = hashFile(capture);
    const auto header = QJsonDocument::fromJson(raw.left(raw.indexOf('\n'))).object();
    const auto metadata = header.value("config").toObject();
    const auto evidence = metadata.value("dbcProvenanceAtStart").toObject();
    const auto serialized = QJsonDocument(evidence).toJson(QJsonDocument::Compact);
    check(header.value("schema").toInt() == 2 &&
          readDbcStartMappings(metadata) == DbcStartMappings{{fpA, fpA}},
          "actual recording snapshot retained both original start fingerprints, unchanged schema");
    check(evidence == writeDbcStartMappings({{fpA, fpA}}) && !serialized.contains("SameName") &&
          !serialized.contains("SyntheticLevel") && !serialized.contains(temp.path().toUtf8()),
          "new provenance metadata contains hashes and states only, no file path/name or DBC text");
    check(QFile::remove(pathA) && !QFile::exists(pathA), "original DBC source removed; replay must not auto-load it");
    if (!check(w.openReplayAt(capture, &why) && w.hub()->totalCount() == 3 && !w.hub()->txArmed(),
               "actual strict replay of three original events, TX locked: " + why)) return 1;
    check(tx->dbcPathForChannel("CAN0") == pathB && tx->databaseForChannel("CAN0")->fingerprint() == hashB,
          "opening recording cannot replace the explicitly loaded current mapping");
    w.showTrace(); settle();
    const auto events = w.hub()->snapshot();
    const auto health = w.hub()->health();
    bool allExact = events.size() == 3 && health.ingressDropped == 0 && health.displayDropped == 0 && health.recordDropped == 0;
    for (int i = 0; i < events.size(); ++i) {
        const auto &e = events[i];
        allExact &= !e.tx && !e.serial && e.can.id == 0x321 && e.can.data == QByteArray(1, char(50)) &&
                    e.channel == (i < 2 ? QStringLiteral("CAN0") : QStringLiteral("CAN1"));
    }
    check(allExact, "all replay events preserve fixture channels and raw bytes exactly, zero ingress/display/record loss and TX");
    auto *table = w.trace()->findChild<QTableView *>("traceTable");
    quint64 first = 0;
    for (const auto &e : events)
        if (e.channel == "CAN0") {first = e.seq; break;}
    QModelIndex firstIndex;
    if (table && first)
        for (int r = 0; r < table->model()->rowCount(); ++r) {
            const auto idx = table->model()->index(r, 0);
            if (idx.data(Qt::UserRole + 1).toULongLong() == first) {firstIndex = idx; break;}
        }
    if (firstIndex.isValid()) table->setCurrentIndex(firstIndex);
    // Actual native selection slot, even if the view already selected this row on reset.
    if (first && w.selectedSeq() != first)
        QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection, Q_ARG(quint64, first));
    settle();
    check(firstIndex.isValid() && w.selectedSeq() == first && inspect->toPlainText().contains("不匹配") &&
          inspect->toPlainText().contains("回放解码使用当前映射") && inspect->toPlainText().contains("50 %"),
          "native Inspector compares start, decodes actual current factor and explains scope");
    w.showDbcBrowser(); browser->setChannel("CAN0"); settle();
    check(provenance->isVisible() && provenance->text().contains("不匹配") &&
          provenance->toolTip().contains(QString::fromLatin1(hashA.toHex())) &&
          provenance->toolTip().contains(QString::fromLatin1(hashB.toHex())) &&
          provenance->toolTip().contains("非全程版本证明"), "native DBC browser mismatch, exact digests and scope");
    check(replayBar->toolTip().contains("CAN0") && replayBar->toolTip().contains("CAN1") &&
          replayBar->toolTip().contains("不匹配") && replayBar->toolTip().contains("非全程版本证明"),
          "replay transport tooltip exposes both channel states");
    if (!screens.isEmpty()) {
        QDir().mkpath(screens);
        check(w.grab().save(QDir(screens).filePath("dbc-start-provenance-mismatch.png")), "actual mismatch screenshot");
    }
    browser->setChannel("CAN1");
    check(provenance->text().contains("（匹配）"), "CAN1 unaffected by CAN0 change");
    browser->setChannel("CAN0");
    check(tx->loadDbc("CAN0", pathC, &why) && provenance->text().contains("（匹配）") &&
          inspect->toPlainText().contains("25 %") && !inspect->toPlainText().contains("（不匹配）"),
          "explicit identical parser input from a new file restores match and exact 25% decode immediately");
    check(w.seekReplayAt(w.hub()->replayDurationNs(), &why) && provenance->text().contains("（匹配）") &&
          hashFile(capture) == wholeHash, "seek keeps comparison and capture bytes immutable");
    w.hub()->leaveReplay(); settle();
    check(provenance->isHidden() && !w.hub()->replayMode() && !w.hub()->txArmed(), "replay exit clears provenance row only");
    const auto legacy = temp.filePath("legacy.jsonl");
    const auto malformed = temp.filePath("malformed.jsonl");
    const auto unsupportedFile = temp.filePath("unsupported.jsonl");
    // A readable synthetic path is deliberately included in unrecognized
    // historical metadata. It must never become a project definition.
    auto unrecognized = unsupported;
    auto unrecognizedChannels = unrecognized["channels"].toObject();
    auto unrecognizedCan0 = unrecognizedChannels["CAN0"].toObject();
    unrecognizedCan0["path"] = pathB;
    unrecognizedChannels["CAN0"] = unrecognizedCan0;
    unrecognized["channels"] = unrecognizedChannels;
    check(writeFixture(legacy, {{"dbcChannels", QJsonObject{{"CAN0", "mapped"}}}}, &why) &&
          writeFixture(malformed, {{"dbcProvenanceAtStart", bad}}, &why) &&
          writeFixture(unsupportedFile, {{"dbcProvenanceAtStart", unrecognized}}, &why),
          "legacy, malformed and unsupported optional metadata fixtures preserve valid raw capture");
    check(w.openReplayAt(legacy, &why) && w.hub()->totalCount() == 2, "legacy fixture still strictly opens");
    w.showDbcBrowser(); browser->setChannel("CAN0"); settle();
    check(provenance->isVisible() && provenance->text().contains("未知") && !provenance->text().contains("（匹配）") &&
          tx->dbcPathForChannel("CAN0") == pathC, "legacy metadata unknown; no automatic replacement");
    w.hub()->leaveReplay(); settle();
    check(w.openReplayAt(malformed, &why) && w.hub()->totalCount() == 2 && !w.hub()->txArmed(),
          "malformed optional field does not corrupt strict raw replay");
    w.showDbcBrowser(); browser->setChannel("CAN0"); settle();
    check(provenance->text().contains("未知") && provenance->text().contains("无法比较"), "malformed CAN0 digest reported unknown");
    browser->setChannel("CAN1");
    check(provenance->text().contains("未映射") && provenance->text().contains("不匹配"),
          "explicit historical absence distinct from malformed/unknown other channel");
    w.hub()->leaveReplay(); settle();
    MainWindow normal(nullptr, false, false);
    normal.resize(w.size()); normal.show(); settle();
    check(normal.deviceWorkspaceMode() && !normal.txPanel()->databaseForChannel("CAN0") &&
          !normal.txPanel()->databaseForChannel("CAN1") && !normal.hub()->mockAllowed(),
          "actual clean normal workspace does not fabricate mappings");
    check(normal.openReplayAt(malformed, &why) && !normal.hub()->txArmed(), "normal workspace read-only replay without explicit DBC");
    normal.showDbcBrowser(); settle();
    auto *normalBrowser = normal.findChild<DbcBrowser *>();
    auto *normalInfo = normalBrowser ? normalBrowser->findChild<QLabel *>("dbcStartProvenance") : nullptr;
    if (normalBrowser) normalBrowser->setChannel("CAN1");
    check(normalInfo && normalInfo->text().contains("均未映射") && !normal.txPanel()->databaseForChannel("CAN1"),
          "normal workspace distinguishes both-unmapped from matched definition");
    const auto malformedArchive = normal.hub()->replayArchive();
    normal.hub()->rejectPreparedReplayRead(malformedArchive, "Synthetic archive invalidation");
    settle();
    check(normal.hub()->replayMode() && !normal.hub()->replayArchive() && normalInfo &&
          normalInfo->text().contains("未知") && normalInfo->text().contains("无法比较") &&
          !normal.txPanel()->databaseForChannel("CAN0") && !normal.txPanel()->databaseForChannel("CAN1") &&
          !normal.hub()->txArmed(), "archive invalidation cannot retain stale start evidence or authorize TX");
    check(normal.openReplayAt(unsupportedFile, &why) && normal.hub()->totalCount() == 2 &&
          !normal.hub()->txArmed(), "unknown algorithm with an embedded readable synthetic path still opens valid raw capture");
    normal.showDbcBrowser();
    settle();
    if (normalBrowser) normalBrowser->setChannel("CAN0");
    check(normalInfo && normalInfo->text().contains("未知") && normalInfo->text().contains("无法比较") &&
          !normal.txPanel()->databaseForChannel("CAN0") && !normal.txPanel()->databaseForChannel("CAN1") &&
          QFile::exists(pathB), "unknown algorithm/path fields never auto-load a definition or inherit old start mapping");
    check(hashFile(capture) == wholeHash && !normal.hub()->txArmed() && !normal.hub()->externalCanActive() &&
          !w.hub()->txArmed() && !w.hub()->externalCanActive(), "all source captures immutable, no physical acquisition or TX");
    normal.hub()->leaveReplay();
    qInfo().noquote() << "DBC START PROVENANCE" << (okay ? "PASS" : "FAIL") << checks << "checks";
    return okay ? 0 : 1;
}
} // namespace rd
