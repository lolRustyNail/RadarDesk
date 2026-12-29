// SPDX-License-Identifier: MIT
#include "app/workspace_font_audit.h"
#include "app/font_render_probe.h"
#include "app/mainwindow.h"
#include "drivers/can_device_panel.h"
#include "ui/theme.h"
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QScrollArea>
#include <QScrollBar>
#include <QPushButton>
#include <QDir>
#include <QFile>
#include <QEventLoop>
#include <QTimer>
#include <QTemporaryDir>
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
#include <QTextDocument>
#include <QToolBar>
#include <QToolButton>
#include <QStyleOptionToolButton>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QFontMetricsF>
#include <QtMath>
#include <QImage>

namespace rd {
namespace {
void settle() {
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
    QApplication::processEvents();
    QApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
}
// Resolve through the real Qt item-delegate font role, not a separate
// glyph sample using only the surrounding widget's font.
class ResolvedTraceFont final : public QStyledItemDelegate {
  public:
    QFont forCell(QTableView *table,const QModelIndex &index) const {
        QStyleOptionViewItem option;
        option.initFrom(table); option.widget=table; option.font=table->font();
        option.rect=table->visualRect(index);
        initStyleOption(&option,index);
        return option.font;
    }
};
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
bool glyphs(QWidget *owner, const QString &raw, QStringList &faces, QStringList &weights, int &samples) {
    const auto plain = Qt::mightBeRichText(raw) ? QTextDocumentFragment::fromHtml(raw).toPlainText() : raw;
    const auto text = visibleSample(plain);
    if (text.isEmpty()) return true;
    ++samples;
    if (audit::fontCovers(text, owner->font(), faces, &weights)) return true;
    QString missing;
    for (const QChar c : text)
        if (!missing.contains(c) && !audit::fontCovers(QString(c), owner->font(), faces)) missing += c;
    qWarning().noquote() << "Missing glyphs:" << missing << "widget" << owner->objectName()
                         << "text" << plain.left(100) << "font" << owner->font().toString();
    return false;
}
bool readableBookmarkArrow(QToolButton *button) {
    if (!button || !button->isVisible()) return false;
    QStyleOptionToolButton option;
    option.initFrom(button);
    option.rect = button->rect();
    option.features = QStyleOptionToolButton::HasMenu | QStyleOptionToolButton::MenuButtonPopup;
    option.subControls = QStyle::SC_ToolButton | QStyle::SC_ToolButtonMenu;
    const QRect logical=button->style()->subControlRect(QStyle::CC_ToolButton,&option,QStyle::SC_ToolButtonMenu,button);
    if (!logical.isValid()) return false;
    const QImage px=button->grab().toImage();
    const qreal dpr=px.devicePixelRatio();
    const QRect region=QRect(qRound(logical.x()*dpr),qRound(logical.y()*dpr),
        qRound(logical.width()*dpr),qRound(logical.height()*dpr)).intersected(px.rect());
    if (region.width()<5 || region.height()<5) return false;
    const QRect core=region.adjusted(qMax(1,region.width()/5),region.height()/4,
                                    -qMax(1,region.width()/5),-region.height()/4);
    int black=0, ink=0;
    const int bg=theme::tokens().surface.lightness();
    for (int y=region.top(); y<=region.bottom(); ++y) for(int x=region.left(); x<=region.right(); ++x) {
        const QColor c=px.pixelColor(x,y);
        if (qMax(c.red(),qMax(c.green(),c.blue()))<16) ++black;
        if (core.contains(x,y) && qAbs(c.lightness()-bg)>35) ++ink;
    }
    const bool good=black*4<region.width()*region.height() && ink>=2;
    if (!good) qWarning()<<"bookmark arrow region"<<region<<"almost black"<<black<<"central ink"<<ink;
    return good;
}
bool present(QWidget *outer, QWidget *child) {
    if (!child || !child->isVisibleTo(outer)) return false;
    const auto rect = QRect(child->mapTo(outer, QPoint(0,0)), child->size());
    auto *hit = outer->childAt(rect.center());
    return !rect.isEmpty() && outer->rect().contains(rect) && hit && (hit == child || child->isAncestorOf(hit));
}
bool readableSettings(MainWindow &workbench, const QString &output, const QString &appearance) {
    auto *settings = workbench.findChild<QAction *>("activitySettings");
    if (!settings) return false;
    bool seen = false, good = true;
    auto require = [&](bool condition, const char *name) {
        if (!condition) qWarning().noquote() << "FAIL settings:" << name;
        good &= condition;
    };
    const int points = qApp->font().pointSize();
    const auto mode = theme::currentAppearance();
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &workbench, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != "workbenchSettingsDialog") {
            require(false, "actual settings dialog");
            if (dialog) dialog->reject();
            return;
        }
        seen = true;
        auto *scroll = dialog->findChild<QScrollArea *>("workbenchSettingsScroll");
        auto *warning = dialog->findChild<QLabel *>("workbenchSafetyNotice");
        auto *apply = dialog->findChild<QPushButton *>("applyWorkbenchSettings");
        auto *cancel = dialog->findChild<QPushButton *>("cancelWorkbenchSettings");
        require(scroll && warning && apply && cancel, "real content, notice and fixed controls");
        if (!(scroll && warning && apply && cancel)) {
            dialog->reject();
            return;
        }
        settle();
        require(warning->heightForWidth(warning->width()) <= warning->height(),
                "initial multiline safety notice is not vertically cropped");
        require(present(dialog, apply) && present(dialog, cancel), "initial apply and cancel reachable");
        if (!output.isEmpty())
            require(dialog->grab().save(QDir(output).filePath("settings-" + appearance + ".png")),
                    "capture actual settings dialog");

        // Explicitly constrain the real dialog; scroll the content without
        // moving either action button off-screen, even at 11pt and 150% DPI.
        dialog->resize(qMin(470, dialog->width()), qMin(330, dialog->height()));
        settle();
        require(scroll->verticalScrollBar()->maximum() > 0, "narrow and short settings can scroll");
        require(scroll->horizontalScrollBar()->maximum() == 0, "normal compact settings need no horizontal scroll");
        require(present(dialog, apply) && present(dialog, cancel), "resized apply and cancel reachable");
        for (const char *name : {"appearanceChoice", "fontDensityChoice", "settingsExplorer", "settingsInspector",
                                "workbenchSafetyNotice"}) {
            auto *control = dialog->findChild<QWidget *>(name);
            require(control != nullptr, "contents remain present");
            if (!control) continue;
            scroll->ensureWidgetVisible(control, 0, 0);
            settle();
            require(present(scroll->viewport(), control), name);
        }
        require(warning->heightForWidth(warning->width()) <= warning->height(),
                "narrow multiline safety notice retains height for every line");
        QStringList faces, weights;
        int samples = 0;
        require(glyphs(warning, warning->text(), faces, weights, samples) && samples > 0,
                "safety notice uses actual readable CJK glyphs");
        if (!output.isEmpty())
            require(dialog->grab().save(QDir(output).filePath("settings-scroll-" + appearance + ".png")),
                    "capture scrolled notice with both actions");
        cancel->click();
    });
    timer.start(40);
    settings->trigger();
    timer.stop();
    settle();
    require(seen, "opened actual preference dialog");
    require(qApp->font().pointSize() == points && theme::currentAppearance() == mode,
            "Cancel preserves chosen appearance and point size");
    return seen && good;
}

}
int runWorkspaceFontAudit(MainWindow &w, const QString &output) {
    auto idle = [&] { return !w.hub()->externalCanActive() && !w.hub()->txArmed() &&
                            !w.hub()->isMockRunning() && !w.hub()->replayMode() && w.hub()->health().txDepth == 0; };
    if (!qApp->property("radarTestMode").toBool() || !w.deviceWorkspaceMode() || !idle()) return 1;
    if (!output.isEmpty() && !QDir().mkpath(output)) return 1;
    auto *device=w.findChild<drivers::CanDevicePanel *>();
    QString offlineId, bindingError;
    // Add in-memory project metadata only (no hardware discovery/connect).
    // Otherwise these views show the unbound welcome pane, not the actual
    // RX table and TX draft editor whose text and layout we need to verify.
    if (!device || !w.addWorkspaceDevice(DeviceKind::Zlg200U,QStringLiteral("合成离线 CAN"),{},0,&offlineId,&bindingError))
        return 1;
    w.showTrace(); w.showTx();
    if (!w.bindWorkspaceView("trace",offlineId+"/can0",&bindingError) ||
        !w.bindWorkspaceView("tx",offlineId+"/can0",&bindingError) || !idle() || device->isBusy() || device->isReceiving())
        return 1;
    settle();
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
    auto *sendAction = w.findChild<QAction *>("workspaceViewAction_tx");
    auto *markAction = w.findChild<QAction *>("workspaceBookmarkAction");
    auto *inspector = w.findChild<QTextBrowser *>("eventInspector");
    if (!bar || !stopAction || !sendAction || !markAction || !inspector) return 1;
    int compactFooter=0, comfortableFooter=0;
    for (const int pt : {9, 10, 11}) {
        w.setWorkbenchFontSize(pt); // same application path as Preferences > Apply
        for (auto mode : {theme::Appearance::Light, theme::Appearance::Dark}) {
            w.setWorkbenchAppearance(mode); settle();
            if (pt == 11)
                check(readableSettings(w, output, mode == theme::Appearance::Dark ? "dark" : "light") && idle(),
                      "actual settings are readable and scrollable without changing hardware state");
            qInfo() << "font/toolbar/inspector/document/footer" << pt << bar->font().pointSizeF()
                    << inspector->font().pointSizeF() << inspector->document()->defaultFont().pointSizeF()
                    << bar->contentsMargins().bottom();
            if (pt==9) compactFooter=bar->contentsMargins().bottom();
            if (pt==11) comfortableFooter=bar->contentsMargins().bottom();
            check(qApp->font().pointSize() == pt, "theme must preserve the requested point size");
            for (const bool tx : {false, true}) {
                if (tx) w.showTx(); else w.showTrace();
                settle();
                const auto kind = tx ? QStringLiteral("tx") : QStringLiteral("rx");
                const auto appearance = mode == theme::Appearance::Dark ? QStringLiteral("dark") : QStringLiteral("light");
                QStringList faces,weights;
                int samples = 0;
                bool rendered = true, actualPanel = false;
                for (auto *control : w.findChildren<QWidget *>()) {
                    if (!control->isVisibleTo(&w)) continue;
                    actualPanel |= control->objectName() == (tx ? QStringLiteral("txJobs") : QStringLiteral("traceTable"));
                    if (auto *label = qobject_cast<QLabel *>(control)) rendered &= glyphs(label, label->text(), faces, weights, samples);
                    else if (auto *button = qobject_cast<QAbstractButton *>(control)) rendered &= glyphs(button, button->text(), faces, weights, samples);
                    else if (auto *combo = qobject_cast<QComboBox *>(control)) rendered &= glyphs(combo, combo->currentText(), faces, weights, samples);
                    else if (auto *table = qobject_cast<QTableView *>(control)) {
                        if (table->objectName()==QStringLiteral("traceTable"))
                            check(table->font().pointSize()==pt && table->viewport()->font().pointSize()==pt &&
                                  table->horizontalHeader()->font().pointSize()==pt,
                                  "real Preferences change reaches visible Trace table, viewport and header");
                        auto *model = table->model();
                        for (int i=0; model && i<model->columnCount(); ++i)
                            if (!table->isColumnHidden(i)) rendered &= glyphs(table->horizontalHeader(),
                                model->headerData(i, Qt::Horizontal).toString(), faces, weights, samples);
                    }
                }
                for (auto *action : w.menuBar()->actions())
                    if (action->isVisible()) rendered &= glyphs(w.menuBar(), action->text(), faces, weights, samples);
                check(actualPanel, "real bound offline editor/table is visible (not an empty welcome page)");
                check(rendered && samples >= 8, "visible menu, button, label and header text shapes correctly");
                check(present(&w, bar->widgetForAction(stopAction)) && present(&w, bar->widgetForAction(sendAction)),
                      "actual stop / message editor controls remain visible and reachable");
                check(readableBookmarkArrow(qobject_cast<QToolButton *>(bar->widgetForAction(markAction))),
                      "bookmark split arrow is visible on a theme-colored background, not a black block");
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
                check(idle() && !device->isBusy() && !device->isReceiving() && !device->physicalTxReady(), "font, theme and view switches must never open or send to hardware");
                records.append(QJsonObject{{"page",kind},{"theme",appearance},{"points",pt},{"qpa",qApp->platformName()},
                    {"logicalWidth",w.width()},{"logicalHeight",w.height()},{"dpr",w.devicePixelRatioF()},
                    {"textSamples",samples},{"faces",QJsonArray::fromStringList(faces)},{"shapedFaceWeights",QJsonArray::fromStringList(weights)},{"glyphs",rendered}});
                // A compact evidence set: both RX/TX views in each mode at
                // the 9pt and 11pt extremes, plus the 10pt middle at 125%.
                if (!output.isEmpty() && ((pt==9 && appearance=="light") || (pt==11 && appearance=="dark") ||
                    (pt==10 && qAbs(w.devicePixelRatioF()-1.25) < 0.05 && appearance=="light"))) {
                    const auto pixels=w.grab();
                    const auto dpr=pixels.devicePixelRatio();
                    check(qAbs(pixels.width()-w.width()*dpr)<=1 && qAbs(pixels.height()-w.height()*dpr)<=1,
                          "capture has the real device-scaled window dimensions");
                    check(pixels.save(QDir(output).filePath(QStringLiteral("%1-%2-%3pt.png").arg(kind,appearance).arg(pt))), "save real Qt window");
                }
            }
        }
    }
    // Exercise actual table-model text (time, identifier and hex) without
    // establishing a physical connection or injecting anything into a bus.
    QTemporaryDir directory;
    const auto recording=directory.filePath(QStringLiteral("typography-synthetic.jsonl"));
    EventHub source;
    QString why;
    bool replayReady=directory.isValid() && source.startRecording(recording,&why);
    if (replayReady) {
        for(int i=0;i<3;++i) {
            RawEvent e; e.channel="CAN0"; e.can.id=0x511+i;
            e.can.data=QByteArray::fromHex("0018A0FF7E09");
            if(i==1){
                e.can.fd=true;e.can.brs=true;
                while(e.can.data.size()<64)e.can.data.append(char(e.can.data.size()));
            }
            source.injectMock(e); // file fixture only, in a separate hub
        }
        QEventLoop drain; QTimer::singleShot(100,&drain,&QEventLoop::quit); drain.exec();
        source.stopRecording();
        replayReady=w.openReplayAt(recording,&why) && w.bindWorkspaceView("trace","replay:CAN0",&why);
    }
    if (replayReady) {
        w.showWorkspaceView("trace");
        QEventLoop ready; QTimer::singleShot(140,&ready,&QEventLoop::quit); ready.exec();
        settle();
        bool sawMaxFd=false;
        ResolvedTraceFont resolved;
        // Exercise the same MainWindow method used by Preferences > Apply
        // on already-visible real Classic and maximum-length FD rows, and
        // verify a decrease back to 9pt before restoring the final 11pt view.
        for(const int pt:{9,10,11,9,11}){
            w.setWorkbenchFontSize(pt);settle();
            bool seenTrace=false, fontExact=true, fit=true;
            for(auto *table:w.findChildren<QTableView *>("traceTable")){
                if(!table->isVisibleTo(&w)||!table->model()||!table->model()->rowCount())continue;
                seenTrace=true;auto *model=table->model();
                fontExact &= table->font().pointSize()==pt && table->viewport()->font().pointSize()==pt &&
                             table->horizontalHeader()->font().pointSize()==pt;
                for(int row=0;row<model->rowCount();++row){
                    sawMaxFd |= model->index(row,8).data(Qt::UserRole+6).toString().size()==128;
                    for(int col:{0,3,8,9,10}){
                        const auto font=resolved.forCell(table,model->index(row,col));
                        const QFontMetricsF metrics(font,table->viewport());
                        fontExact &= qAbs(font.pointSizeF()-pt)<0.11;
                        fit &= table->rowHeight(row)>=qCeil(metrics.height());
                        if(col!=9)
                            fit &= qAbs(metrics.horizontalAdvance('0')-metrics.horizontalAdvance('F'))<0.15&&
                                   qAbs(metrics.horizontalAdvance('0')-metrics.horizontalAdvance(' '))<0.15;
                    }
                }
                qInfo().noquote()<<"REAL WORKBENCH TRACE POINTS"<<pt<<"table"<<table->font().pointSizeF()
                                 <<"viewport"<<table->viewport()->font().pointSizeF()
                                 <<"header"<<table->horizontalHeader()->font().pointSizeF()
                                 <<"first row"<<table->rowHeight(0);
            }
            check(seenTrace&&fontExact&&fit,
                  QStringLiteral("actual MainWindow sets/restores %1pt in Trace header, count and exact payload cells").arg(pt));
        }
        check(sawMaxFd,"actual MainWindow font audit includes unchanged full 64-byte CAN FD payload");
        bool sawBytes=false, rendered=true;
        QStringList faces,weights; int samples=0;
        for (auto *table : w.findChildren<QTableView *>("traceTable")) {
            if (!table->isVisibleTo(&w) || !table->model()) continue;
            auto *model=table->model();
            if (model->rowCount()>0) {
                check(table->rowHeight(0)>=table->fontMetrics().height(),"receive data row has room for selected font");
                check(table->horizontalHeader()->height()>=table->horizontalHeader()->fontMetrics().height(),
                      "receive header row has room for selected font");
            }
            for(int row=0;row<qMin(3,model->rowCount());++row)
                for(int col=0;col<model->columnCount();++col) {
                    const QString value=model->index(row,col).data().toString();
                    sawBytes|=value.contains("A0",Qt::CaseInsensitive) && value.contains("FF",Qt::CaseInsensitive);
                    rendered&=glyphs(table,value,faces,weights,samples);
                }
        }
        check(rendered && sawBytes && samples>0, "real read-only replay table renders synthetic timestamp, IDs and payload bytes");
        check(w.hub()->replayMode() && !w.hub()->txArmed() && !w.hub()->externalCanActive(), "synthetic recording is replay-only");
        if (!output.isEmpty()) check(w.grab().save(QDir(output).filePath("rx-replay-11pt-dark.png")), "save real synthetic replay view");
        records.append(QJsonObject{{"page","rx-synthetic-replay"},{"points",11},{"sampleCells",samples},{"sawPayload",sawBytes},
            {"faces",QJsonArray::fromStringList(faces)},{"shapedFaceWeights",QJsonArray::fromStringList(weights)}});
        w.hub()->leaveReplay(); settle();
    }
    check(replayReady && idle(), "synthetic replay leaves the system disconnected and locked: "+why);
    check(comfortableFooter>compactFooter, "group caption row responds to the chosen point size");
    if (!output.isEmpty()) {
        QFile json(QDir(output).filePath(QStringLiteral("font-report.json")));
        check(json.open(QIODevice::WriteOnly) && json.write(QJsonDocument(records).toJson())>0, "save glyph observations");
    }
    qInfo() << (ok ? "FONT MATRIX PASS" : "FONT MATRIX FAIL") << qApp->platformName() << w.size() << w.devicePixelRatioF();
    return ok ? 0 : 1;
}
} // namespace rd
