// SPDX-License-Identifier: MIT
#include "../core/session_catalog.h"
#include "../ui/session_manager.h"
#include "ui/theme.h"
#include <QColor>
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>
#ifdef Q_OS_LINUX
#include <sys/inotify.h>
#include <unistd.h>
#endif

namespace {
int failures = 0, checks = 0;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        ++checks;                                                                                            \
        if (!(x)) {                                                                                          \
            qCritical().noquote() << "FAIL" << __LINE__ << #x;                                               \
            ++failures;                                                                                      \
        }                                                                                                    \
    } while (false)
bool addFile(const QString &p, const QByteArray &bytes) {
    QFile f(p);
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(bytes) == bytes.size() && f.flush();
}
QByteArray json(const QJsonObject &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}
QByteArray header(int schema, const QString &created = "2026-12-25T01:00:00.000Z",
                  const QString &workspace = "Bench Alpha") {
    QJsonObject h;
    h["type"] = "radardesk";
    h["schema"] = schema;
    h["source"] = schema == 2 ? "mixed" : "mock";
    if (schema == 2)
        h["canMode"] = "mock";
    h["createdUtc"] = created;
    h["metadataKind"] = "user-supplied";
    QJsonObject config;
    config["workspace"] = workspace;
    config["project"] = "Project Radar";
    h["config"] = config;
    return json(h);
}
QByteArray validEvent() {
    QJsonObject e;
    e["type"] = "event";
    e["seq"] = "1";
    e["monoNs"] = "10";
    e["channel"] = "CAN0";
    e["serial"] = false;
    e["tx"] = false;
    e["id"] = 256;
    e["fd"] = true;
    e["extended"] = false;
    e["brs"] = false;
    e["data64"] = "AQI=";
    e["note"] = "test";
    e["sourceKey"] = "mock/CAN0/rx";
    e["sourceSeq"] = "1";
    e["deviceTimestampNs"] = "-1";
    e["captureMonoNs"] = "9";
    e["epoch"] = "1";
    e["txOwner"] = "0";
    return json(e);
}
QByteArray complete(const QString &created = "2026-12-25T01:00:00.000Z", const QString &ws = "Bench Alpha",
                    const QByteArray &body = validEvent()) {
    QJsonObject f;
    f["type"] = "footer";
    f["count"] = "1";
    f["dropped"] = "3";
    f["ingressDropped"] = "4";
    f["displayDropped"] = "7";
    f["sha256"] = QString::fromLatin1(QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex());
    return header(2, created, ws) + body + json(f);
}
const rd::SessionInfo *find(const QVector<rd::SessionInfo> &rows, const QString &name) {
    for (const auto &r : rows)
        if (QFileInfo(r.path).fileName() == name)
            return &r;
    return nullptr;
}
// Editing only this generated fixture body preserves the bounded quick
// summary but invalidates the real schema-2 content checksum.
bool replaceFixturePayload(const QString &path, const QByteArray &from, const QByteArray &to, bool keepTime) {
    if (from.size() != to.size())
        return false;
    const QDateTime modified = QFileInfo(path).lastModified();
    QFile f(path);
    if (!f.open(QIODevice::ReadWrite))
        return false;
    const auto bytes = f.readAll();
    const auto offset = bytes.indexOf(from);
    if (offset < 0 || !f.seek(offset) || f.write(to) != to.size() || !f.flush())
        return false;
    const auto expected = keepTime ? modified : modified.addSecs(3);
    if (!f.setFileTime(expected, QFileDevice::FileModificationTime))
        return false;
    f.close();
    return QFileInfo(path).lastModified() == expected;
}
bool nativeClick(QWidget *w) {
    if (!w || !w->isVisible() || !w->isEnabled())
        return false;
    const QPointF local(w->rect().center()), global(w->mapToGlobal(local));
    QMouseEvent press(QEvent::MouseButtonPress, local, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, local, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    QApplication::sendEvent(w, &release);
    QApplication::processEvents();
    return true;
}
bool equalsQuickSummary(const rd::SessionInfo &a, const rd::SessionInfo &b) {
    return a.path == b.path && a.schema == b.schema && a.bytes == b.bytes &&
           a.modifiedUtc == b.modifiedUtc && a.checksum == b.checksum && b.canAttemptReplay();
}
void testLastReplayEvidence() {
    using namespace rd;
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    const auto mutablePath = tmp.filePath("mutable-valid.jsonl");
    const auto original = complete();
    CHECK(addFile(mutablePath, original));
    SessionCatalog catalog;
    QString why;
    CHECK(catalog.setDirectory(tmp.path(), &why));
    const auto before = SessionCatalog::inspect(mutablePath);
    EventHub strict;
    CHECK(strict.loadReplay(mutablePath, &why) && strict.replayMode() && !strict.txArmed());
    CHECK(catalog.markValidated(mutablePath, &before));
    auto evidence = catalog.sessions();
    CHECK(evidence.size() == 1);
    if (evidence.size() != 1)
        return;
    CHECK(evidence.first().replayOpened && evidence.first().replayFailure.isEmpty());
    CHECK(sessionStatusText(evidence.first()).contains(QStringLiteral("曾成功回放")));
    strict.leaveReplay();
    CHECK(replaceFixturePayload(mutablePath, "AQI=", "AQM=", true));
    const auto collision = SessionCatalog::inspect(mutablePath);
    CHECK(equalsQuickSummary(before, collision)); // actual same quick identity
    catalog.refresh();
    // The quick scan has deliberately *not* inspected the whole body.
    CHECK(catalog.sessions().first().replayOpened);
    EventHub retry;
    CHECK(!retry.loadReplay(mutablePath, &why) && why.contains("checksum", Qt::CaseInsensitive));
    CHECK(!retry.replayMode() && !retry.txArmed());
    CHECK(catalog.markReplayFailed(mutablePath, why, &collision));
    evidence = catalog.sessions();
    CHECK(!evidence.first().replayOpened && !evidence.first().replayFailure.isEmpty() &&
          evidence.first().canAttemptReplay()); // failure isn't an automatic invalidation of retry
    CHECK(sessionStatusText(evidence.first()).contains(QStringLiteral("可重试")) &&
          !sessionStatusText(evidence.first()).contains(QStringLiteral("成功")));
    CHECK(catalog.search("checksum").size() == 1);
    catalog.refresh();
    CHECK(catalog.sessions().first().replayFailure.contains("checksum", Qt::CaseInsensitive));
    // A cancelled preparation isn't reported as a completed attempt.
    const auto cancelled = EventHub::prepareReplay(mutablePath, &why, [] { return true; });
    CHECK(!cancelled && catalog.sessions().first().replayFailure.contains("checksum", Qt::CaseInsensitive));
    CHECK(replaceFixturePayload(mutablePath, "AQM=", "AQI=", false));
    const auto repaired = SessionCatalog::inspect(mutablePath);
    catalog.refresh();
    CHECK(!catalog.sessions().first().replayOpened && catalog.sessions().first().replayFailure.isEmpty());
    // An attempt result doesn't attach to a newer/different quick summary.
    CHECK(!catalog.markValidated(mutablePath, &collision));
    CHECK(!catalog.sessions().first().replayOpened);
    CHECK(retry.loadReplay(mutablePath, &why) && catalog.markValidated(mutablePath, &repaired));
    CHECK(catalog.sessions().first().replayOpened && catalog.sessions().first().replayFailure.isEmpty());
    retry.leaveReplay();

    // Native SessionManager row/button/filter workflow backed by the real
    // strict loader. No direct fabricated "success" at the UI boundary.
    SessionManager widget;
    widget.resize(1100, 650);
    widget.show();
    if (qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI"))
        CHECK(widget.devicePixelRatioF() > 1.1);
    CHECK(widget.setDirectory(tmp.path()));
    auto *search = widget.findChild<QLineEdit *>("sessionSearch");
    auto *table = widget.findChild<QTableView *>("sessionTable");
    auto *open = widget.findChild<QPushButton *>("sessionOpen");
    auto *status = widget.findChild<QComboBox *>("sessionStatusFilter");
    auto *detail = widget.findChild<QLabel *>("sessionDetail");
    CHECK(search && table && open && status && detail);
    if (!search || !table || !open || !status || !detail)
        return;
    EventHub realLoader;
    int attempts = 0, successes = 0;
    QObject::connect(&widget, &SessionManager::openRequested, [&](const QString &path) {
        ++attempts;
        const auto summary = SessionCatalog::inspect(path);
        QString error;
        if (realLoader.loadReplay(path, &error)) {
            ++successes;
            widget.markValidated(path, &summary);
            realLoader.leaveReplay();
        } else
            widget.markReplayFailed(path, error, &summary);
    });
    search->setText("mutable-valid");
    QApplication::processEvents();
    table->selectRow(0);
    QApplication::processEvents();
    CHECK(attempts == 0 && nativeClick(open) && attempts == 1 && successes == 1);
    table->selectRow(0);
    CHECK(table->model()->index(0, 1).data().toString().contains(QStringLiteral("曾成功回放")) &&
          detail->text().contains(QStringLiteral("不是全文重新校验")));
    CHECK(replaceFixturePayload(mutablePath, "AQI=", "AQM=", true));
    widget.refresh();
    table->selectRow(0);
    CHECK(open->isEnabled() && nativeClick(open) && attempts == 2 && successes == 1);
    table->selectRow(0);
    CHECK(table->model()->index(0, 1).data().toString().contains(QStringLiteral("上次回放失败")) &&
          table->model()->index(0, 1).data(Qt::ForegroundRole).value<QColor>() == theme::color(theme::Tone::Warning) &&
          detail->text().contains("checksum", Qt::CaseInsensitive) && open->isEnabled());
    status->setCurrentIndex(status->findData(100)); // prior successes no longer includes this file
    QApplication::processEvents();
    CHECK(table->model()->rowCount() == 0 && !open->isEnabled());
    status->setCurrentIndex(status->findData(102));
    QApplication::processEvents();
    CHECK(table->model()->rowCount() == 1);
    table->selectRow(0);
    CHECK(open->isEnabled() && nativeClick(open) && attempts == 3 && successes == 1);
    CHECK(replaceFixturePayload(mutablePath, "AQM=", "AQI=", false));
    widget.refresh();
    CHECK(table->model()->rowCount() == 0);
    status->setCurrentIndex(status->findData(-1));
    QApplication::processEvents();
    table->selectRow(0);
    CHECK(table->model()->index(0, 1).data().toString().contains(QStringLiteral("未校验")));
    CHECK(nativeClick(open) && attempts == 4 && successes == 2);
    status->setCurrentIndex(status->findData(100));
    QApplication::processEvents();
    CHECK(table->model()->rowCount() == 1);
    QFile proof(mutablePath);
    CHECK(proof.open(QIODevice::ReadOnly) && proof.readAll() == original); // only our test edit changed the fixture
    CHECK(!realLoader.replayMode() && !realLoader.txArmed() && !realLoader.externalCanActive());
}
// An explicit attempt may originate outside the selected directory. One action
// must still pick up unrelated additions/deletions and reject stale file identity.
void testCombinedRefresh() {
    using namespace rd;
    QTemporaryDir dir, external;
    const auto disappearing = dir.filePath("disappearing.jsonl");
    const auto arriving = dir.filePath("arriving.jsonl");
    const auto outside = external.filePath("pinned.jsonl");
    CHECK(dir.isValid() && external.isValid());
    CHECK(addFile(disappearing, complete()) && addFile(outside, complete()));
    SessionManager page;
    CHECK(page.setDirectory(dir.path()));
    auto *table = page.findChild<QTableView *>("sessionTable");
    CHECK(table && table->model()->rowCount() == 1);
    if (!table) return;
    QObject lifetime;
    int resets = 0;
    QObject::connect(table->model(), &QAbstractItemModel::modelReset, &lifetime, [&] { ++resets; });
    EventHub strict;
    QString why;
    const auto before = SessionCatalog::inspect(outside);
    CHECK(strict.loadReplay(outside, &why) && !strict.txArmed());
    CHECK(QFile::remove(disappearing) && addFile(arriving, complete("2026-12-26T00:00:00.000Z")));
#ifdef Q_OS_LINUX
    // Model reset count alone cannot detect a second hidden catalog scan.
    // Observe an unrelated input actually being read, not a production counter.
    const int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    const auto watch = fd >= 0 ? inotify_add_watch(fd, QFile::encodeName(dir.path()).constData(),
                                                   IN_OPEN | IN_CLOSE_NOWRITE) : -1;
    CHECK(watch >= 0);
#endif
    page.setValidatedActiveSession(outside, before);
#ifdef Q_OS_LINUX
    if (fd >= 0) {
        int opens = 0;
        alignas(inotify_event) char events[4096];
        ssize_t bytes;
        while ((bytes = ::read(fd, events, sizeof(events))) > 0) {
            for (size_t i = 0; i < size_t(bytes);) {
                const auto *e = reinterpret_cast<const inotify_event *>(events + i);
                if ((e->mask & IN_OPEN) && e->len && QByteArray(e->name) == "arriving.jsonl")
                    ++opens;
                i += sizeof(inotify_event) + e->len;
            }
        }
        CHECK(opens == 1);
        ::close(fd);
    }
#endif
    CHECK(resets == 1 && table->model()->rowCount() == 2);
    const auto name = [&](int row) {return table->model()->index(row, 0).data().toString();};
    const auto status = [&](int row) {return table->model()->index(row, 1).data().toString();};
    const int pin = name(0).contains("pinned") ? 0 : 1;
    CHECK(pin == 1 && name(0) == "arriving.jsonl" && name(1) == "pinned.jsonl"); // newest first
    CHECK(status(pin).contains(QStringLiteral("曾成功回放")));
    table->selectRow(pin);
    strict.leaveReplay();
    CHECK(replaceFixturePayload(outside, "AQI=", "AQM=", false));
    resets = 0;
    page.markValidated(outside, &before); // prior observation must not bless replacement at same path
    CHECK(resets == 1 && !status(pin).contains(QStringLiteral("成功回放")));
    CHECK(table->selectionModel()->hasSelection() && table->selectionModel()->selectedRows().first().row() == pin);
    const auto after = SessionCatalog::inspect(outside);
    CHECK(!strict.loadReplay(outside, &why) && !why.isEmpty());
    resets = 0;
    page.markReplayFailed(outside, why, &after);
    CHECK(resets == 1 && status(pin).contains(QStringLiteral("上次回放失败")));
    resets = 0;
    page.setActiveSession(outside, false);
    CHECK(resets == 1 && status(pin).contains(QStringLiteral("上次回放失败")));
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    using namespace rd;
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);
    QTemporaryDir tmp, external;
    CHECK(tmp.isValid() && external.isValid());
    const auto path = [&](const QString &n) { return tmp.filePath(n); };
    CHECK(addFile(path("alpha.jsonl"), complete("2026-12-25T01:00:00.000Z", "Bench Alpha")));
    CHECK(addFile(path("beta.jsonl"), complete("2026-12-25T02:00:00.000Z", "Bench Beta")));
    CHECK(addFile(path("unverified-body.jsonl"),
                  complete("2026-12-25T00:00:00.000Z", "Body Test", "not valid event JSON\n")));
    CHECK(addFile(path("unfinished.jsonl"), header(2) + "{\"type\":\"event\"}\n"));
    CHECK(addFile(path("truncated.jsonl"), header(2) + "{\"type\":\"event\""));
    CHECK(addFile(path("legacy.jsonl"), header(1) + "{\"type\":\"event\"}\n"));
    CHECK(addFile(path("invalid.jsonl"), "not-json\n"));
    CHECK(addFile(path("oversize-head.jsonl"), QByteArray(128 * 1024 + 1, 'x') + '\n'));
    QJsonObject badFoot;
    badFoot["type"] = "footer";
    badFoot["count"] = "-1";
    badFoot["dropped"] = "0";
    badFoot["sha256"] = QString(64, 'a');
    CHECK(addFile(path("badfooter.jsonl"), header(2) + json(badFoot)));
    QFile large(path("large.jsonl"));
    CHECK(large.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    CHECK(large.resize(SessionCatalog::MaxTraceBytes + 1));
    large.close();
    CHECK(QDir(tmp.path()).mkdir("nested"));
    CHECK(addFile(path("nested/ignore.jsonl"), complete()));
    CHECK(addFile(path("unrelated.txt"), "not scanned"));
    CHECK(addFile(external.filePath("registered.jsonl"), complete("2026-12-25T03:00:00.000Z", "Registered")));
#ifndef Q_OS_WIN
    CHECK(QFile::link(external.filePath("registered.jsonl"), path("symlink.jsonl")));
    CHECK(QFile::link(external.path(), path("dirlink")));
    CHECK(SessionCatalog::inspect(path("symlink.jsonl")).status == SessionStatus::Unavailable);
    CHECK(SessionCatalog::inspect(path("dirlink/registered.jsonl")).status == SessionStatus::Unavailable);
#endif
    SessionCatalog c;
    QString error;
    CHECK(c.sessions().isEmpty());
    CHECK(c.setDirectory(tmp.path(), &error));
    CHECK(error.isEmpty());
    auto rows = c.sessions();
    CHECK(rows.size() == 10);
    const auto *a = find(rows, "alpha.jsonl");
    CHECK(a && a->status == SessionStatus::FooterPresent && !a->replayOpened);
    if (a) {
        CHECK(a->eventCount == 1 && a->ingressDropped == 4 && a->displayDropped == 7 &&
              a->recordDropped == 3);
        CHECK(a->workspace == "Bench Alpha" && a->project == "Project Radar");
        CHECK(sessionStatusText(*a).contains(QStringLiteral("未校验")));
    }
    const auto *u = find(rows, "unverified-body.jsonl");
    CHECK(u && u->status == SessionStatus::FooterPresent && !u->replayOpened);
    CHECK(find(rows, "unfinished.jsonl")->status == SessionStatus::Incomplete);
    CHECK(find(rows, "truncated.jsonl")->status == SessionStatus::Incomplete);
    CHECK(find(rows, "legacy.jsonl")->status == SessionStatus::Legacy);
    CHECK(find(rows, "invalid.jsonl")->status == SessionStatus::Invalid);
    CHECK(find(rows, "oversize-head.jsonl")->status == SessionStatus::LimitExceeded);
    CHECK(find(rows, "large.jsonl")->status == SessionStatus::LimitExceeded);
    CHECK(find(rows, "badfooter.jsonl")->status == SessionStatus::Invalid);
    CHECK(!find(rows, "ignore.jsonl") && !find(rows, "symlink.jsonl") && !find(rows, "unrelated.txt"));
    const auto hits = c.search("project beta");
    CHECK(hits.size() == 1 && QFileInfo(hits[0].path).fileName() == "beta.jsonl");
    const auto bench = c.search("Bench");
    CHECK(bench.size() >= 2);
    int betaAt = -1, alphaAt = -1;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows[i].path == path("beta.jsonl"))
            betaAt = i;
        if (rows[i].path == path("alpha.jsonl"))
            alphaAt = i;
    }
    CHECK(betaAt >= 0 && alphaAt >= 0 && betaAt < alphaAt);
    CHECK(!c.setDirectory(path("missing"), &error));
    CHECK(c.directory() == tmp.path());
    CHECK(c.addSessionPath(external.filePath("registered.jsonl"), &error));
    CHECK(c.sessions().size() == 11);
    CHECK(c.addSessionPath(external.filePath("registered.jsonl"), &error));
    CHECK(c.sessions().size() == 11);
    CHECK(c.markValidated(path("alpha.jsonl")));
    const auto marked = c.sessions();
    CHECK(find(marked, "alpha.jsonl")->replayOpened);
    QFile changed(path("alpha.jsonl"));
    CHECK(changed.open(QIODevice::Append));
    CHECK(changed.write("\n") == 1);
    changed.close();
    c.refresh();
    const auto changedRows = c.sessions();
    CHECK(!find(changedRows, "alpha.jsonl")->replayOpened);
    QString newPath;
    CHECK(SessionCatalog::validateNewTracePath(path("new.jsonl"), &newPath, &error));
    CHECK(newPath == path("new.jsonl") && !QFileInfo::exists(newPath));
    CHECK(!SessionCatalog::validateNewTracePath(path("beta.jsonl"), &newPath, &error));
    CHECK(!SessionCatalog::validateNewTracePath("relative.jsonl", &newPath, &error));
    CHECK(!SessionCatalog::validateNewTracePath(path("new.txt"), &newPath, &error));
#ifndef Q_OS_WIN
    CHECK(!SessionCatalog::validateNewTracePath(path("dirlink/new.jsonl"), &newPath, &error));
#endif
    // Directory scan bounds and nonrecursive inventory; explicit registration remains available.
    QTemporaryDir many;
    CHECK(many.isValid());
    for (int i = 0; i < SessionCatalog::MaxDirectorySessions + 3; ++i)
        CHECK(addFile(many.filePath(QString("session-%1.jsonl").arg(i, 4, 10, QChar('0'))), header(1)));
    SessionCatalog bounded;
    CHECK(bounded.setDirectory(many.path(), &error));
    CHECK(bounded.truncated());
    CHECK(bounded.sessions().size() == SessionCatalog::MaxDirectorySessions);
    // Real Qt widget: searching and selecting never auto-opens; explicit replay click signals exact local
    // file.
    SessionManager widget;
    widget.resize(1100, 650);
    widget.show();
    CHECK(widget.setDirectory(tmp.path()));
    auto *search = widget.findChild<QLineEdit *>("sessionSearch");
    auto *table = widget.findChild<QTableView *>("sessionTable");
    auto *open = widget.findChild<QPushButton *>("sessionOpen");
    auto *create = widget.findChild<QPushButton *>("sessionCreate");
    CHECK(search && table && open && create);
    QString selected;
    int opens = 0;
    QObject::connect(&widget, &SessionManager::openRequested, [&](const QString &p) {
        selected = p;
        ++opens;
    });
    search->setText("Bench Beta");
    app.processEvents();
    CHECK(table->model()->rowCount() == 1);
    table->selectRow(0);
    app.processEvents();
    CHECK(opens == 0 && open->isEnabled());
    open->click();
    CHECK(opens == 1 && selected == path("beta.jsonl"));
    widget.setActiveSession(path("unfinished.jsonl"), true);
    CHECK(!open->isEnabled() && !create->isEnabled());
    widget.setActiveSession(path("unfinished.jsonl"), false);
    search->setText("unfinished");
    app.processEvents();
    table->selectRow(0);
    app.processEvents();
    CHECK(!open->isEnabled() && create->isEnabled());
    CHECK(opens == 1);
    widget.markValidated(path("beta.jsonl"));
    search->setText("Bench Beta");
    app.processEvents();
    table->selectRow(0);
    CHECK(table->model()->index(0, 1).data().toString().contains(QStringLiteral("成功回放")));
    const auto statusLight = table->model()->index(0, 1).data(Qt::ForegroundRole).value<QColor>();
    CHECK(statusLight == theme::color(theme::Tone::Success));
    if (argc > 1)
        CHECK(widget.grab().save(QString::fromLocal8Bit(argv[1])));
    theme::setAppearance(app, theme::Appearance::Dark);
    app.processEvents();
    CHECK(table->model()->index(0, 1).data(Qt::ForegroundRole).value<QColor>() ==
          theme::color(theme::Tone::Success));
    CHECK(statusLight != theme::color(theme::Tone::Success) && table->model()->rowCount() == 1 &&
          open->isEnabled());
    if (argc > 1) {
        const QFileInfo file(QString::fromLocal8Bit(argv[1]));
        CHECK(widget.grab().save(file.absolutePath() + "/" + file.completeBaseName() + "-dark.png"));
    }

    // Recovery metadata must never imply that the original capture was complete,
    // even after the parent successfully opens this derived prefix.
    QByteArray base = complete();
    const auto headerEnd = base.indexOf(char(10));
    auto recoveredHeader = QJsonDocument::fromJson(base.left(headerEnd)).object();
    auto meta = recoveredHeader.value("config").toObject();
    QJsonObject recovery;
    recovery["originalLossUnknown"] = true;
    recovery["originalFileName"] = "interrupted.jsonl";
    meta["recovery"] = recovery;
    recoveredHeader["config"] = meta;
    recoveredHeader["metadataKind"] = "recovered-prefix";
    // Use a separate directory so the session manager above is not disturbed.
    // Source classification comes from the format, never a filename or arbitrary project metadata.
    {
        QTemporaryDir cases;
        const auto testKind = [&](const QString &name,const QJsonValue &kind,const QJsonObject &cfg,
                                  bool expected,int schema=2) {
            auto h=QJsonDocument::fromJson(base.left(headerEnd)).object();
            h["schema"]=schema; h["config"]=cfg;
            if (kind.isUndefined()) h.remove("metadataKind");
            else h["metadataKind"]=kind;
            const auto p=cases.filePath(name+".jsonl");
            auto content=base.mid(headerEnd+1);
            if (schema==1) {
                h["source"]="mock"; h["canMode"]="mock";
                content=content.left(content.indexOf('\n')+1); // genuine legacy input, no footer
            }
            CHECK(addFile(p,json(h)+content));
            const auto inspected=SessionCatalog::inspect(p);
            CHECK(inspected.canAttemptReplay() && inspected.recoveredPrefix==expected);
            qInfo().noquote()<<"RECOVERY_KIND_CATALOG"<<name<<inspected.recoveredPrefix;
        };
        const QJsonObject marker{{"originalLossUnknown",true}};
        const QJsonObject nested{{"kind","recovered-prefix"},{"recovery",marker}};
        testKind("keyword-in-name-recovered","user-supplied",{},false);
        testKind("custom-recover-plot","vendor-recovery-profile",{{"kind","recovery-test-plot"}},false);
        testKind("ordinary-object","user-supplied",{{"kind","recovery-prefix"},{"recovery",marker}},false);
        testKind("missing-marker",QJsonValue::Undefined,{{"recovery",marker}},false);
        testKind("missing-legacy-evidence",QJsonValue::Undefined,{{"kind","recovered-prefix"}},false);
        testKind("false-legacy-evidence",QJsonValue::Undefined,{{"kind","recovered-prefix"},
                    {"recovery",QJsonObject{{"originalLossUnknown","true"}}}},false);
        testKind("explicit-native","recovery-prefix",{},true);
        testKind("explicit-alternate","recovered-prefix",{},true);
        testKind("structured-fallback",QJsonValue::Undefined,nested,true);
        testKind("not-in-schema1","recovery-prefix",nested,false,1);
    }
    CHECK(addFile(path("recovered.jsonl"), json(recoveredHeader) + base.mid(headerEnd + 1)));
    const auto recovered = SessionCatalog::inspect(path("recovered.jsonl"));
    CHECK(recovered.recoveredPrefix && recovered.status == SessionStatus::FooterPresent &&
          recovered.canAttemptReplay());
    CHECK(sessionStatusText(recovered).contains(QStringLiteral("恢复前缀")) &&
          recovered.reason.contains(QStringLiteral("未知")));
    c.refresh();
    CHECK(c.markValidated(path("recovered.jsonl")));
    auto recoveredRows = c.sessions();
    const auto *rv = find(recoveredRows, "recovered.jsonl");
    CHECK(rv && rv->replayOpened && rv->recoveredPrefix &&
          sessionStatusText(*rv).contains(QStringLiteral("恢复前缀")));
    CHECK(QFileInfo::exists(path("beta.jsonl")) && QFileInfo::exists(external.filePath("registered.jsonl")));
    testLastReplayEvidence();
    testCombinedRefresh();
    qInfo().noquote() << "session catalog/widget checks:" << checks << "failures:" << failures;
    return failures ? 1 : 0;
}
