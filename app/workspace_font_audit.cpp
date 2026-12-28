// SPDX-License-Identifier: MIT
#include "app/workspace_font_audit.h"
#include "app/font_render_probe.h"
#include "app/mainwindow.h"
#include "ui/theme.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenuBar>
#include <QTableView>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocumentFragment>
#include <QToolBar>
#include <QToolButton>

namespace rd {
namespace {
void settle() {
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
}
QString visibleSample(const QString &text) {
    QString result;
    for (const auto c : text) {
        const auto u = c.unicode();
        // Cover visible CJK labels, Latin, digits and common punctuation.
        // Skip format controls, accelerators, whitespace and private-use icons.
        if ((u >= 0x3400 && u <= 0x9fff) || (u >= 0xff01 && u <= 0xff5e)
            || c.isLetterOrNumber()) result += c;
    }
    return result;
}
bool glyphs(QWidget *owner, const QString &raw, QStringList &faces, int &samples) {
    const auto plain = Qt::mightBeRichText(raw) ? QTextDocumentFragment::fromHtml(raw).toPlainText() : raw;
    const auto text = visibleSample(plain);
    if (text.isEmpty()) return true;
    ++samples;
    if (audit::fontCovers(text, owner->font(), faces)) return true;
    QString missing;
    for (const QChar c : text)
        if (!missing.contains(c) && !audit::fontCovers(QString(c), owner->font(), faces)) missing += c;
    qWarning().noquote() << "Missing glyphs:" << missing << "widget" << owner->objectName()
                         << "text" << plain.left(100) << "font" << owner->font().toString();
    return false;
}
bool present(QWidget *outer, QWidget *child) {
    if (!child || !child->isVisibleTo(outer)) return false;
    const auto rect = QRect(child->mapTo(outer, QPoint(0,0)), child->size());
    auto *hit = outer->childAt(rect.center());
    return !rect.isEmpty() && outer->rect().contains(rect) && hit && (hit == child || child->isAncestorOf(hit));
}
}
int runWorkspaceFontAudit(MainWindow &w, const QString &output) {
    auto idle = [&] { return !w.hub()->externalCanActive() && !w.hub()->txArmed() &&
                            !w.hub()->isMockRunning() && !w.hub()->replayMode() && w.hub()->health().txDepth == 0; };
    if (!qApp->property("radarTestMode").toBool() || !w.deviceWorkspaceMode() || !idle()) return 1;
    if (!output.isEmpty() && !QDir().mkpath(output)) return 1;
    bool ok = true;
    auto check = [&](bool passed, const QString &name) {
        if (!passed) qWarning().noquote() << "FAIL:" << name;
        ok &= passed;
    };
    const auto args = qApp->arguments();
    const int where = args.indexOf("--window-size");
    if (where >= 0 && where+1 < args.size()) {
        const auto dims = args.at(where+1).split('x');
        check(dims.size()==2 && w.size()==QSize(dims.value(0).toInt(),dims.value(1).toInt()), "requested logical viewport was retained");
    }
    bool scaleSet=false;
    const qreal requestedScale=qEnvironmentVariable("QT_SCALE_FACTOR").toDouble(&scaleSet);
    if (scaleSet && qApp->platformName()=="offscreen")
        check(qAbs(w.devicePixelRatioF()-requestedScale)<0.02, "offscreen DPR matches requested simulation");
    QJsonArray records;
    auto *bar = w.findChild<QToolBar *>("mainToolbar");
    auto *stopAction = w.findChild<QAction *>("stopAllTx");
    auto *lockAction = w.findChild<QAction *>("workspaceArmAction");
    auto *inspector = w.findChild<QTextBrowser *>("eventInspector");
    if (!bar || !stopAction || !lockAction || !inspector) return 1;
    for (const int pt : {9, 10, 11}) {
        w.setWorkbenchFontSize(pt); // same application path as Preferences > Apply
        for (auto mode : {theme::Appearance::Light, theme::Appearance::Dark}) {
            w.setWorkbenchAppearance(mode); settle();
            check(qApp->font().pointSize() == pt, "theme must preserve the requested point size");
            for (const bool tx : {false, true}) {
                if (tx) w.showTx(); else w.showTrace();
                settle();
                const auto kind = tx ? QStringLiteral("tx") : QStringLiteral("rx");
                const auto appearance = mode == theme::Appearance::Dark ? QStringLiteral("dark") : QStringLiteral("light");
                QStringList faces;
                int samples = 0;
                bool rendered = true;
                for (auto *control : w.findChildren<QWidget *>()) {
                    if (!control->isVisibleTo(&w)) continue;
                    if (auto *label = qobject_cast<QLabel *>(control)) rendered &= glyphs(label, label->text(), faces, samples);
                    else if (auto *button = qobject_cast<QAbstractButton *>(control)) rendered &= glyphs(button, button->text(), faces, samples);
                    else if (auto *combo = qobject_cast<QComboBox *>(control)) rendered &= glyphs(combo, combo->currentText(), faces, samples);
                    else if (auto *table = qobject_cast<QTableView *>(control)) {
                        auto *model = table->model();
                        for (int i=0; model && i<model->columnCount(); ++i)
                            if (!table->isColumnHidden(i)) rendered &= glyphs(table->horizontalHeader(),
                                model->headerData(i, Qt::Horizontal).toString(), faces, samples);
                    }
                }
                for (auto *action : w.menuBar()->actions())
                    if (action->isVisible()) rendered &= glyphs(w.menuBar(), action->text(), faces, samples);
                check(rendered && samples >= 8, "visible menu, button, label and header text shapes correctly");
                check(present(&w, bar->widgetForAction(stopAction)) && present(&w, bar->widgetForAction(lockAction)),
                      "actual stop / lock controls remain visible and reachable");
                check(inspector->document()->defaultFont().pointSize() == pt, "inspector must inherit the user's text size");
                // HTML body content must not silently force compact 9pt when the
                // widget/default font reports 10/11pt. Headings may be larger.
                for (auto block=inspector->document()->begin(); block.isValid(); block=block.next()) {
                    for (auto it=block.begin(); !it.atEnd(); ++it) {
                        const auto f=it.fragment(); if (!f.isValid() || f.text().trimmed().isEmpty()) continue;
                        const qreal size=f.charFormat().fontPointSize();
                        if (size>0) check(size+0.01 >= pt, "an inspector text run is smaller than the chosen size");
                    }
                }
                check(idle(), "font, theme and view switches must never open or send to hardware");
                records.append(QJsonObject{{"page",kind},{"theme",appearance},{"points",pt},{"qpa",qApp->platformName()},
                    {"logicalWidth",w.width()},{"logicalHeight",w.height()},{"dpr",w.devicePixelRatioF()},
                    {"textSamples",samples},{"faces",QJsonArray::fromStringList(faces)},{"glyphs",rendered}});
                // A compact evidence set: both RX/TX views in each mode at
                // the 9pt and 11pt extremes, plus the 10pt middle at 125%.
                if (!output.isEmpty() && ((pt==9 && appearance=="light") || (pt==11 && appearance=="dark") ||
                    (pt==10 && qAbs(w.devicePixelRatioF()-1.25) < 0.05 && appearance=="light"))) {
                    check(w.grab().save(QDir(output).filePath(QStringLiteral("%1-%2-%3pt.png").arg(kind,appearance).arg(pt))), "save real Qt window");
                }
            }
        }
    }
    if (!output.isEmpty()) {
        QFile json(QDir(output).filePath(QStringLiteral("font-report.json")));
        check(json.open(QIODevice::WriteOnly) && json.write(QJsonDocument(records).toJson())>0, "save glyph observations");
    }
    qInfo() << (ok ? "FONT MATRIX PASS" : "FONT MATRIX FAIL") << qApp->platformName() << w.size() << w.devicePixelRatioF();
    return ok ? 0 : 1;
}
} // namespace rd
