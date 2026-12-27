// SPDX-License-Identifier: MIT
#include "app/project_dbc_recovery_audit.h"
#include "app/mainwindow.h"
#include "dbc/dbc_start_provenance.h"
#include "ui/dbc_browser.h"
#include "ui/free_workspace_canvas.h"
#include "ui/tx_panel.h"
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QFontMetrics>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QList>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPushButton>
#include <QScopeGuard>
#include <QRegion>
#include <QStatusBar>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <filesystem>
#include <system_error>

namespace rd {
namespace {
QByteArray raw(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
bool writeNew(const QString &path, const QByteArray &bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size() && file.flush();
}
QJsonObject object(const QString &path) {
    return QJsonDocument::fromJson(raw(path)).object();
}
QJsonObject mappings(const QJsonObject &project) {
    return project.value("tx").toObject().value("dbcPaths").toObject();
}
QString configPath(TxPanel *tx, const QString &channel) {
    return tx->config().value("dbcPaths").toObject().value(channel).toString();
}
QTreeWidgetItem *treeItem(MainWindow &w, const QString &key) {
    auto *tree = w.findChild<QTreeWidget *>("projectTree");
    if (!tree) return nullptr;
    for (QTreeWidgetItemIterator it(tree); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toString() == key)
            return *it;
    return nullptr;
}
void settle(int ms = 0) {
    if (ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    }
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
}
bool nativeClick(QWidget *widget, QPoint point) {
    if (!widget || !widget->isVisible() || !widget->isEnabled() || !widget->rect().contains(point))
        return false;
    const auto global = widget->mapToGlobal(point);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(point), QPointF(global), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(point), QPointF(global), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &press);
    QApplication::sendEvent(widget, &release);
    settle(80);
    return true;
}
bool chooseTreeItem(MainWindow &w, const QString &key) {
    auto *tree = w.findChild<QTreeWidget *>("projectTree");
    auto *item = treeItem(w, key);
    if (!tree || !item || !tree->isVisible()) return false;
    tree->scrollToItem(item);
    settle(30);
    item = treeItem(w, key); // A native tree refresh may replace the item.
    if (!item) return false;
    const auto hit = tree->visualItemRect(item).intersected(tree->viewport()->rect());
    return hit.isValid() && tree->itemAt(hit.center()) == item && nativeClick(tree->viewport(), hit.center());
}
bool completeLabel(QLabel *label) {
    if (!label || !label->isVisible() || label->fontMetrics().horizontalAdvance(label->text()) > label->contentsRect().width())
        return false;
    QRegion clip = label->visibleRegion().translated(label->mapToGlobal(QPoint()));
    for (auto *p = label->parentWidget(); p; p = p->parentWidget()) {
        if (!p->isVisible()) return false;
        clip &= QRegion(QRect(p->mapToGlobal(QPoint()), p->size()));
    }
    const auto content = label->contentsRect();
    const QRect wanted(label->mapToGlobal(content.topLeft()), content.size());
    return !wanted.isEmpty() && QRegion(wanted).subtracted(clip).isEmpty();
}
bool hasFingerprint(TxPanel *tx, const QString &channel, const QByteArray &hash) {
    const auto *db = tx->databaseForChannel(channel);
    return db && db->fingerprint() == hash;
}
bool draftNeedsReview(TxPanel *tx) {
    auto *table = tx->findChild<QTableWidget *>("txJobs");
    if (!table || table->rowCount() != 1) return false;
    for (int c = 0; c < table->columnCount(); ++c)
        if (auto *item = table->item(0, c); item && item->text() == QStringLiteral("DBC 待复核"))
            return true;
    return false;
}
} // namespace

int runProjectDbcRecoveryAudit(MainWindow &w, const QString &screens) {
    bool ok = true;
    int checks = 0;
    const auto check = [&](bool pass, const QString &name) {
        ok &= pass;
        ++checks;
        qInfo().noquote() << (pass ? "PASS" : "FAIL") << name;
        return pass;
    };
    const auto idle = [&] {
        const auto *hub = w.hub();
        const auto health = hub->health();
        return !hub->mockAllowed() && !hub->isMockRunning() && !hub->externalCanActive() &&
               !hub->txArmed() && !hub->replayMode() && !hub->recording() && health.txDepth == 0 &&
               health.accepted == 0 && hub->snapshot().isEmpty();
    };
    const auto captureFolder = screens.isEmpty() ? QString() : QFileInfo(screens).absoluteFilePath();
    const auto shot = [&](const QString &name) {
        if (captureFolder.isEmpty()) return;
        QApplication::processEvents();
        const auto folder = QDir(captureFolder);
        check(folder.mkpath(".") && w.grab().save(folder.filePath(name + ".png")), "capture " + name);
    };
    QTemporaryDir tmp;
    const QString base = tmp.filePath("project"), other = tmp.filePath("elsewhere");
    if (!check(tmp.isValid() && QDir().mkpath(base + "/dbc") && QDir().mkpath(other + "/dbc") &&
               w.deviceWorkspaceMode() && idle(), "isolated normal device-first workspace, no hardware/Mock/TX"))
        return 1;
    const QString a = base + "/dbc/SameName.dbc", b = base + "/dbc/Other.dbc";
    const QString gone = a + ".moved", decoy = other + "/dbc/SameName.dbc";
    const QByteArray textA = "BO_ 801 SyntheticLevel: 1 Demo\n SG_ Level : 0|8@1+ (0.5,0) [0|255] \"%\" Demo\n";
    auto textB = textA;
    textB.replace("(0.5,0)", "(1,0)");
    if (!check(writeNew(a, textA) && writeNew(b, textB) && writeNew(decoy, textB), "independent DBCs and unrelated same-name decoy"))
        return 1;
    const auto hashA = QCryptographicHash::hash(textA, QCryptographicHash::Sha256);
    const auto hashB = QCryptographicHash::hash(textB, QCryptographicHash::Sha256);
    auto *tx = w.txPanel();
    QString error, device;
    // An explicitly configured offline profile is not opened or probed. It
    // lets us save and restore a real DBC draft through the normal workbench.
    if (!check(w.addWorkspaceDevice(DeviceKind::Zlg200U, QStringLiteral("Offline synthetic profile"), {}, 0, &device, &error) &&
               w.addWorkspaceView(ViewKind::Tx, {}, {}, nullptr, &error) &&
               w.bindWorkspaceView("tx", device + "/can0", &error) && idle(),
               "created offline CAN0 workspace binding: " + error))
        return 1;
    w.showDbcBrowser();
    const auto original = base + "/original.rdp", same = base + "/same.rdp", away = other + "/copy.rdp";
    if (!check(tx->loadDbc("CAN0", a, &error) && tx->loadDbc("CAN1", b, &error) &&
               hasFingerprint(tx, "CAN0", hashA) && hasFingerprint(tx, "CAN1", hashB) &&
               tx->prepareDbcDraft("CAN0", 0x321, false, false, false, QMap<QString,double>{{"Level", 25.0}},
                                   QStringLiteral("Synthetic offline draft"), &error),
               "explicit per-channel definitions and editor-only offline draft: " + error))
        return 1;
    auto *add = tx->findChild<QPushButton *>("txAddJob");
    auto *send = tx->findChild<QPushButton *>("txSendOnce");
    if (!check(add && add->isEnabled() && send && !send->isEnabled(), "draft may be saved, sending stays disabled"))
        return 1;
    add->click(); // Save a draft only; never click a send/start/authorization operation.
    if (!check(tx->config().value("jobs").toArray().size() == 1 && !draftNeedsReview(tx) &&
               w.addWatch("CAN0", 0x321, false, "Level") && w.saveProject(original, &error),
               "save native DBC draft, watch and both channel mappings: " + error))
        return 1;
    const auto before = raw(original);
    const auto saved = object(original);
    check(mappings(saved).value("CAN0").toString() == "dbc/SameName.dbc" &&
          mappings(saved).value("CAN1").toString() == "dbc/Other.dbc" &&
          saved.value("dbc").toString() == "dbc/SameName.dbc" &&
          saved.value("tx").toObject().value("dbcPath").toString() == "dbc/SameName.dbc",
          "modern paths and legacy primary aliases are portable relative references");

    // A matching relative name exists under a different current directory.
    // Only the explicitly opened project's directory may resolve its DBC.
    const QString originalCwd = QDir::currentPath();
    const auto cwdGuard = qScopeGuard([&] { QDir::setCurrent(originalCwd); });
    if (!check(QDir::setCurrent(other) && QFile::rename(a, gone) && w.openProject(original, &error),
               "reopen with absent CAN0 and same-name decoy in process directory: " + error))
        return 1;
    check(!tx->databaseForChannel("CAN0") && tx->dbcPathForChannel("CAN0").isEmpty() &&
          hasFingerprint(tx, "CAN1", hashB) && idle(),
          "missing channel cannot keep stale DB or use decoy; other channel stays valid, offline and locked");
    check(dbcStartFingerprint(tx->databaseForChannel("CAN0")) == DbcStartFingerprint{DbcStartState::Unmapped, {}} &&
          dbcStartFingerprint(tx->databaseForChannel("CAN1")) == DbcStartFingerprint{DbcStartState::Mapped, hashB},
          "recording-start fingerprint helper sees only effective databases");
    check(configPath(tx, "CAN0") == a && configPath(tx, "CAN1") == b &&
          w.statusBar()->currentMessage().contains("部分恢复") && w.statusBar()->currentMessage().contains("CAN0") &&
          !w.statusBar()->currentMessage().contains("CAN0、CAN1"),
          "configured reference retained while partial restore explicitly reports affected channel");
    auto *browser = w.findChild<DbcBrowser *>();
    auto *label = browser ? browser->findChild<QLabel *>("dbcMappingStatus") : nullptr;
    auto *messages = browser ? browser->findChild<QTableView *>("dbcMessages") : nullptr;
    auto *failed = treeItem(w, "dbc:CAN0");
    check(failed && failed->text(0).contains("加载失败") && failed->toolTip(0).contains("SameName.dbc") &&
          !treeItem(w, "dbc:CAN1"), "normal Explorer retains only affected channel attention item");
    // Start on another actual control and CAN1. The failure item's real
    // visible tree click must activate the existing dictionary and CAN0.
    auto *canvas = w.findChild<FreeWorkspaceCanvas *>();
    auto *channelSelect = browser ? browser->findChild<QComboBox *>("dbcChannel") : nullptr;
    if (browser) browser->setChannel("CAN1");
    w.showWorkspaceView("tx");
    settle(80);
    const bool startOther = canvas && canvas->activeControl() == "tx" && channelSelect && channelSelect->currentText() == "CAN1";
    check(startOther && chooseTreeItem(w, "dbc:CAN0") && canvas->activeControl() == "dbc" &&
          channelSelect->currentText() == "CAN0" && idle(),
          "real visible Explorer attention-row click activates the dictionary and exact failed CAN0 channel");
    check(label && label->text().contains("加载失败") && label->toolTip().contains("SameName.dbc") &&
          label->accessibleName().contains("SameName.dbc") && label->accessibleName().contains("加载失败") &&
          label->accessibleDescription().contains(a) && !label->accessibleDescription().isEmpty() &&
          messages && messages->model() && messages->model()->rowCount() == 0,
          "native dictionary distinguishes failed mapping from unmapped; complete accessible identity and no stale contents");
    if (browser) browser->setChannel("CAN1");
    check(label && !label->text().contains("加载失败") && messages && messages->model() &&
          messages->model()->rowCount() == 1, "valid channel retains its dictionary independently");
    if (browser) browser->setChannel("CAN0");
    shot("01-partial-dbc"); // Natural saved layout, including its actual narrow viewport.
    auto *focus = w.findChild<QToolButton *>("workspaceDesktopFocus");
    auto *dbcWindow = canvas ? canvas->window("dbc") : nullptr;
    const auto beforeFocus = canvas ? canvas->presentation().value("windows") : QJsonValue();
    const bool clickedFocus = focus && nativeClick(focus, focus->rect().center());
    check(clickedFocus && dbcWindow && dbcWindow->isMaximized() && completeLabel(label) &&
          configPath(tx, "CAN0") == a && hasFingerprint(tx, "CAN1", hashB) && idle(),
          "real Focus exposes the complete native failure label; reference, other definition and safety unchanged");
    shot("01b-focused-dbc");
    const bool restoredFocus = focus && nativeClick(focus, focus->rect().center());
    check(restoredFocus && dbcWindow && !dbcWindow->isMaximized() && canvas &&
          canvas->presentation().value("windows") == beforeFocus && idle(),
          "actual Focus restore preserves original free-window geometries and offline state");
    auto *dbcMessages = tx->findChild<QComboBox *>("txDbcMessage");
    check(draftNeedsReview(tx) && tx->config().value("jobs").toArray().size() == 1 &&
          dbcMessages && dbcMessages->count() == 0 && send && !send->isEnabled() &&
          !tx->prepareDbcDraft("CAN0", 0x321, false, false, false, QMap<QString,double>{{"Level", 25.0}},
                               QString(), &error) && !w.addWatch("CAN0", 0x321, false, "Level") && idle(),
          "existing draft retained but requires review; no new DBC draft/watch from unresolved mapping");
    const bool refused = !w.saveProject(a, &error);
    check(refused && !QFileInfo::exists(a), "project save cannot occupy unresolved DBC target");
    if (!refused) QFile::remove(a); // Clean up only our own baseline-red temporary fixture.
    // A nonexistent leaf cannot be canonicalized directly. A truly local
    // directory alias must still resolve to the same missing DBC identity.
    // The fixture has no external path, network access or hardware.
    const auto aliasDirectory = tmp.filePath("dbc-directory-alias");
    const auto nativePath = [](const QString &value) {
#ifdef Q_OS_WIN
        return std::filesystem::path(value.toStdWString());
#else
        return std::filesystem::path(QFile::encodeName(value).constData());
#endif
    };
    std::error_code linkError;
    const auto aliasNative = nativePath(aliasDirectory);
    std::filesystem::create_directory_symlink(nativePath(base + "/dbc"), aliasNative, linkError);
    if (linkError) {
#ifdef Q_OS_WIN
        // Windows hosts may forbid directory symlinks. Only explicit
        // capability/privilege failures skip this additional alias fixture;
        // the ordinary missing-path refusal above remains mandatory.
        const bool unavailable = linkError == std::errc::permission_denied ||
                                 linkError == std::errc::operation_not_permitted ||
                                 linkError == std::errc::operation_not_supported ||
                                 linkError == std::errc::function_not_supported ||
                                 linkError.value() == 1314; // ERROR_PRIVILEGE_NOT_HELD
        if (unavailable)
            qInfo().noquote() << "SKIP local directory alias fixture: Windows symlink capability unavailable (ordinary missing-target refusal still required):"
                              << QString::fromStdString(linkError.message());
        else
#endif
            check(false, QStringLiteral("create genuinely local directory alias: ") + QString::fromStdString(linkError.message()));
    } else {
        const auto throughAlias = QDir(aliasDirectory).filePath("SameName.dbc");
        const auto realParent = QFileInfo(base + "/dbc").canonicalFilePath();
        const auto aliasParent = QFileInfo(aliasDirectory).canonicalFilePath();
#ifdef Q_OS_WIN
        const bool sameParent = realParent.compare(aliasParent, Qt::CaseInsensitive) == 0;
#else
        const bool sameParent = realParent == aliasParent;
#endif
        const bool established = check(!realParent.isEmpty() && QFileInfo(aliasDirectory).isDir() && sameParent &&
                  !QFileInfo::exists(throughAlias), "actual local directory alias points to the same existing parent of the missing DBC");
        if (established) {
            const bool aliasRefused = !w.saveProject(throughAlias, &error);
            check(aliasRefused && error.contains(QStringLiteral("不得覆盖")) &&
                  !QFileInfo::exists(throughAlias) && !QFileInfo::exists(a),
                  "project Save As cannot occupy unresolved DBC through a directory alias");
            if (!aliasRefused) QFile::remove(a); // Only our own negative-control fixture.
        }
        std::error_code removeError;
        std::filesystem::remove(aliasNative, removeError); // Remove the link itself, not its target.
        check(!removeError, "local synthetic directory alias removed without touching the source directory");
    }
    const bool savedSame = w.saveProject(same, &error);
    const bool savedAway = w.saveProject(away, &error);
    check(savedSame && mappings(object(same)).value("CAN0").toString() == "dbc/SameName.dbc",
          "same-directory Save As preserves portable missing reference");
    check(savedAway && mappings(object(away)).value("CAN0").toString() == a &&
          mappings(object(away)).value("CAN1").toString() == b &&
          object(away).value("dbc").toString() == a &&
          object(away).value("watches").toArray().size() == 1,
          "cross-directory Save As preserves original absolute DBC identities and watch");
    check(raw(original) == before && raw(gone) == textA && raw(b) == textB && raw(decoy) == textB,
          "original project, definitions and decoy are immutable");
    check(!tx->loadDbc("CAN0", base + "/missing-explicit.dbc", &error) && configPath(tx, "CAN0") == a &&
          !tx->databaseForChannel("CAN0"), "failed explicit replacement retains unresolved original reference");
    if (!check(QFile::rename(gone, a), "restore original definition bytes at expected path"))
        return 1;
    QApplication::processEvents();
    check(!tx->databaseForChannel("CAN0") && draftNeedsReview(tx),
          "file returning alone never silently reactivates database or draft");
    error.clear();
    const bool reopened = savedAway && w.openProject(away, &error);
    if (!check(reopened, "explicitly reopen saved copy: " + error))
        return 1;
    check(hasFingerprint(tx, "CAN0", hashA) && tx->dbcPathForChannel("CAN0") == a &&
          hasFingerprint(tx, "CAN1", hashB) && !treeItem(w, "dbc:CAN0") && !draftNeedsReview(tx) &&
          tx->config().value("jobs").toArray().size() == 1 && send && !send->isEnabled() && idle(),
          "successful explicit re-open validates exact original fingerprints/draft; no decoy, warning or TX");
    if (browser) browser->setChannel("CAN0");
    w.showDbcBrowser();
    shot("02-restored-dbc");
    check(!tx->loadDbc("CAN0", base + "/missing-explicit.dbc", &error) && hasFingerprint(tx, "CAN0", hashA) &&
          configPath(tx, "CAN0") == a, "failed explicit manual import does not destroy valid preceding mapping");

    const auto writeJson = [&](const QString &path, const QJsonObject &json) {
        return writeNew(path, QJsonDocument(json).toJson());
    };
    const auto openLegacy = [&](const QString &name, const QJsonObject &fields) {
        auto legacy = fields;
        legacy["version"] = 4;
        const auto path = base + "/" + name + ".rdp";
        return writeJson(path, legacy) && w.openProject(path, &error);
    };
    check(openLegacy("legacy-top", {{"dbc", "dbc/SameName.dbc"}}) && hasFingerprint(tx, "CAN0", hashA) &&
          tx->dbcPathForChannel("CAN0") == a && !tx->databaseForChannel("CAN1"),
          "legacy top-level dbc resolves against opened project into CAN0, not current channel or CWD");
    check(openLegacy("legacy-tx", {{"dbc", "dbc/Other.dbc"}, {"tx", QJsonObject{{"dbcPath", "dbc/SameName.dbc"}}}}) &&
          hasFingerprint(tx, "CAN0", hashA) && tx->dbcPathForChannel("CAN0") == a,
          "legacy tx.dbcPath has precedence and project-relative resolution");
    check(openLegacy("legacy-missing", {{"dbc", "dbc/NotHere.dbc"}}) &&
          configPath(tx, "CAN0") == base + "/dbc/NotHere.dbc" && !tx->databaseForChannel("CAN0") &&
          !tx->databaseForChannel("CAN1"), "legacy missing path is retained independently from DB");
    check(openLegacy("explicit-unmap", {{"dbc", "dbc/SameName.dbc"},
          {"tx", QJsonObject{{"dbcPath", "dbc/SameName.dbc"}, {"dbcPaths", QJsonObject{{"CAN0", QString()}}}}}}) &&
          !tx->databaseForChannel("CAN0") && configPath(tx, "CAN0").isEmpty() && !treeItem(w, "dbc:CAN0"),
          "explicit channel unmap clears prior failed reference and never falls back to aliases");
    const auto corrupt = base + "/dbc/Corrupt.dbc";
    const auto corruptBytes = QByteArray::fromHex("fffe00");
    if (!check(writeNew(corrupt, corruptBytes), "write a local corrupt synthetic definition"))
        return 1;
    check(openLegacy("corrupt-local", {{"tx", QJsonObject{{"dbcPaths", QJsonObject{{"CAN0", "dbc/Corrupt.dbc"},
          {"CAN1", "dbc/NotHere.dbc"}}}}}}) && !tx->databaseForChannel("CAN0") &&
          !tx->databaseForChannel("CAN1") && configPath(tx, "CAN0") == corrupt &&
          configPath(tx, "CAN1") == base + "/dbc/NotHere.dbc" &&
          w.statusBar()->currentMessage().contains("CAN0、CAN1") && treeItem(w, "dbc:CAN0") && treeItem(w, "dbc:CAN1"),
          "parse failure and second missing reference remain separate, no stale DB or unreported partial restore");
    check(tx->loadDbc("CAN0", a, &error) && hasFingerprint(tx, "CAN0", hashA) &&
          !treeItem(w, "dbc:CAN0") && treeItem(w, "dbc:CAN1") &&
          configPath(tx, "CAN1") == base + "/dbc/NotHere.dbc",
          "explicit replacement clears only resolved channel warning, other failed reference survives");
    const QList<QJsonValue> blocked{QStringLiteral(":/SYNTHETIC_BLOCKED"), QStringLiteral("//invalid.example/no.dbc"),
        QStringLiteral("https://invalid.example/no.dbc"), QStringLiteral("file:/not-local.dbc"),
        QString("bad") + QChar(0) + ".dbc", QString(2049, 'x'), QJsonValue(123)};
    int attempt = 0;
    for (const auto &invalid : blocked) {
        ++attempt;
        check(openLegacy(QStringLiteral("blocked-%1").arg(attempt),
                         {{"dbc", "dbc/SameName.dbc"}, {"tx", QJsonObject{{"dbcPaths", QJsonObject{{"CAN0", invalid}}}}}}) &&
              !tx->databaseForChannel("CAN0") && configPath(tx, "CAN0").isEmpty() &&
              w.statusBar()->currentMessage().contains("部分恢复") && idle(),
              QStringLiteral("blocked unsafe or malformed project mapping #%1, never persisted or replaced by fallback").arg(attempt));
    }
    check(idle() && raw(a) == textA && raw(b) == textB && raw(decoy) == textB &&
          raw(original) == before && raw(corrupt) == corruptBytes,
          "entire test remained offline without TX/Mock; original project and fixture bytes unchanged");
    qInfo() << "PROJECT DBC RECOVERY" << (ok ? "PASS" : "FAIL") << checks;
    return ok ? 0 : 1;
}
} // namespace rd
