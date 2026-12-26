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
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>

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
    qInfo().noquote() << "session catalog/widget checks:" << checks << "failures:" << failures;
    return failures ? 1 : 0;
}
