// SPDX-License-Identifier: MIT
#include "core/asc_import.h"
#include "app/mainwindow.h"
#include "ui/replay_observation.h"
#include "ui/replay_health_labels.h"
#include "ui/can_field_provenance.h"
#if defined(Q_OS_WIN) && QT_POINTER_SIZE == 8
#include "app/update_dialog.h"
#endif
#include "core/workspace_device_settings.h"
#include "ui/workspace_desktop_strip.h"
#include "ui/theme.h"
#include "ui/device_workspace_widgets.h"
#include "ui/free_workspace_canvas.h"
#include "ui/elided_label.h"
#include "ui/replay_transport_strip.h"
#include <QStackedWidget>
#include "ui/channel_stats.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include "ui/dbc_browser.h"
#include "dbc/dbc_start_provenance.h"
#include "ui/session_manager.h"
#include "ui/fault_trigger_panel.h"
#include "drivers/can_device_panel.h"
#include "drivers/can_rx_backend.h"
#include "drivers/can_rx_controller.h"
#include <QDialog>
#include <QProgressBar>
#include <QThread>
#include <atomic>
#ifdef RADARDESK_HAVE_SERIALPORT
#include "drivers/serial_panel.h"
#endif
#include <QAction>
#include <QScopedValueRollback>
#include <QClipboard>
#include <QTreeWidgetItemIterator>
#include <QToolButton>
#include <functional>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QCloseEvent>
#include <QResizeEvent>
#include <QInputDialog>
#include <QSlider>
#include <QSpinBox>
#include <QPlainTextEdit>
#include <QTableWidget>
#include <QHeaderView>
#include <QSet>
#include <QLineEdit>
#include <QVariant>
#include <QFormLayout>
#include <QAbstractItemView>
#include <QScrollBar>
#include <QMdiSubWindow>
#include <QScreen>
#include <QStyle>
#include <QEventLoop>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QTemporaryFile>
#include <new>
#include <QPointer>
#include <QWindow>
#include <QFileInfo>
#include <QFont>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTextDocument>
#include <QFrame>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QToolTip>
#include <algorithm>
#include <utility>
#include <limits>

namespace rd {
namespace {
bool localPathShape(const QString &path) {
    QString p = path;
    p.replace('\\', '/');
    return !p.isEmpty() && !p.startsWith("//") && !p.startsWith(":/") && !p.contains("://") &&
           !p.contains(QChar(0));
}
QString localFileIdentity(const QString &path) {
    // Do not query explicitly non-local reference shapes. The lexical guard
    // is not a network sandbox for filesystem-provided local aliases.
    if (!localPathShape(path)) return {};
    const QFileInfo original(path);
    const auto absolute = original.absoluteFilePath();
    if (!localPathShape(absolute)) return {};
    const auto canonical = original.canonicalFilePath();
    if (!canonical.isEmpty())
        return localPathShape(canonical) ? QDir::cleanPath(canonical) : QString();

    // A missing leaf has no canonicalFilePath. Walk only its explicit parent
    // chain to the nearest existing directory and append the missing tail.
    // This prevents a new project occupying an unresolved DBC identity via
    // a symlink/junction alias, without searching for or opening any DBC.
    const auto lexical = QDir::cleanPath(absolute);
    QString current = lexical;
    QStringList missing;
    while (localPathShape(current)) {
        const QFileInfo entry(current);
        if (!missing.isEmpty()) {
            const auto parent = entry.canonicalFilePath();
            if (!parent.isEmpty()) {
                if (!localPathShape(parent)) return {};
                if (!entry.isDir()) break;
                return QDir::cleanPath(QDir(parent).filePath(missing.join('/')));
            }
        }
        const auto name = entry.fileName();
        const auto parent = QDir::cleanPath(entry.absolutePath());
        if (name.isEmpty() || parent == current || !localPathShape(parent)) break;
        missing.prepend(name);
        current = parent;
    }
    return lexical;
}
QString replayInvalidationHint() {
    return QStringLiteral("回放记录已失效，请重新打开校验（详情见健康与诊断）");
}
QString replaySeekNotice(const EventHub *hub,const QString &detail) {
    // Only an actual unavailable replay source gets the short action hint;
    // cancellation and other failures retain their specific original message.
    return hub && hub->replayMode() && !hub->replayArchive()?replayInvalidationHint():detail;
}
// A named original bookmark view may be active but completely outside
// QMdiArea's current viewport. Reveal a usable title area only for this
// explicit navigation, preserving every saved logical rectangle and the
// user's scroll position whenever the title is already reachable.
void revealBookmarkSourceTitle(FreeWorkspaceCanvas *canvas,const QString &id) {
    if(!canvas||!canvas->isVisible())return;
    auto *window=canvas->window(id);
    if(!window||!window->isVisible()||window->isMinimized()||window->isMaximized())return;
    const auto viewport=canvas->viewport()->rect();
    const auto box=window->geometry();
    if(viewport.isEmpty()||box.isEmpty())return;
    const int titleHeight=qMin(box.height(),qMax(16,window->style()->pixelMetric(QStyle::PM_TitleBarHeight,nullptr,window)));
    const auto overlap=[](int a,int extent,int b,int available){
        return qMax(0,qMin(a+extent,b+available)-qMax(a,b));
    };
    const auto shift=[](int first,int extent,int start,int available){
        if(extent>available)return first-start; // oversized pane: reveal its leading edge/title
        if(first<start)return first-start;
        return qMax(0,first+extent-start-available);
    };
    // Evaluate each axis independently so an off-screen vertical title
    // never causes an unrelated horizontal movement (or vice versa).
    if(overlap(box.x(),box.width(),viewport.x(),viewport.width())<qMin(120,qMin(box.width(),viewport.width()))) {
        auto *bar=canvas->horizontalScrollBar();
        bar->setValue(bar->value()+shift(box.x(),box.width(),viewport.x(),viewport.width()));
    }
    if(overlap(box.y(),titleHeight,viewport.y(),viewport.height())<qMin(16,qMin(titleHeight,viewport.height()))) {
        auto *bar=canvas->verticalScrollBar();
        bar->setValue(bar->value()+shift(box.y(),box.height(),viewport.y(),viewport.height()));
    }
}
bool sameLocalFile(const QString &a,const QString &b) {
    if (!localPathShape(a) || !localPathShape(b)) return false;
    const auto first = localFileIdentity(a), second = localFileIdentity(b);
    if(first.isEmpty()||second.isEmpty())return false;
#ifdef Q_OS_WIN
    return first.compare(second,Qt::CaseInsensitive)==0;
#else
    return first==second;
#endif
}
bool decodeProjectState(const QJsonValue &value,qsizetype limit,QByteArray *out, bool inspectDockState) {
    if(!value.isString()||value.toString().size()>limit*2)return false;
    const auto result=QByteArray::fromBase64Encoding(value.toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    if(result.decodingStatus!=QByteArray::Base64DecodingStatus::Ok||result.decoded.isEmpty()||result.decoded.size()>limit)return false;
    if(inspectDockState){
        // Check Qt's own format/version with a disposable plain window.
        // Unknown dock names may be represented as placeholders here; no
        // device panel, driver, or actual current workspace is touched.
        QMainWindow probe;
        if(!probe.restoreState(result.decoded,2))return false;
    }
    if(out)*out=result.decoded;
    return true;
}
QString fmtSeconds(qint64 ns) {
    return QString::number(double(ns) / 1e9, 'f', 3);
}
QString html(const QString &s) {
    return s.toHtmlEscaped();
}
const QByteArray &payload(const RawEvent &e) {
    return e.serial ? e.data : e.can.data;
}
// If the owner is deleted while its file worker unwinds, another window must
// not hand off the installer until the owning call has joined and cleared its stage.
bool replayFaultTaskActive() {
    return qApp->property("radarReplayFaultFileActive").toBool();
}
// Private file transactions may run while the user browses. Watch the lifetime from the first picker.
class LocalFileWorkWatch final : public QObject {
  public:
    std::atomic<bool> invalid{false};
    QPointer<QObject> owner;
    QPointer<QFileDialog> picker;
    void invalidate() {
        invalid.store(true);
        if (picker)
            picker->reject();
    }
    bool eventFilter(QObject *object, QEvent *event) override {
        if ((object == owner && event->type() == QEvent::Close) ||
            (object == qApp && event->type() == QEvent::Quit))
            invalidate();
        return false;
    }
};
void makeTransient(QDialog &dialog, QWidget *parent) {
    // A transient window is positioned with its owner without QObject ownership.
    dialog.setAttribute(Qt::WA_QuitOnClose, false);
    if (!parent)
        return;
    dialog.winId();
    if (dialog.windowHandle())
        dialog.windowHandle()->setTransientParent(parent->windowHandle());
}
class ReplayProgressDialog final : public QDialog {
  public:
    using QDialog::QDialog;
    std::function<void()> onCancel;
    void reject() override { if (onCancel) onCancel(); }
  protected:
    void closeEvent(QCloseEvent *event) override {
        event->ignore();
        if (onCancel) onCancel();
    }
};
// File validation and indexed window preparation run in a worker; only the
// final immutable result is applied on the UI thread. Index operations are
// modal; file transactions stay nonmodal and guard their source separately.
enum class FileProgress { Csv, Recovery, FaultWindow };
template <typename Result, typename Work>
Result runReplayWork(QWidget *parent, const QString &title, Work work, QString *error,
                     bool *cancelled = nullptr, const std::atomic<bool> *fileInvalid = nullptr,
                     FileProgress kind = FileProgress::Csv) {
    const bool recovery = fileInvalid && kind == FileProgress::Recovery;
    const bool fault = fileInvalid && kind == FileProgress::FaultWindow;
    if (cancelled) *cancelled = false;
    std::atomic<bool> cancel{false}, calculationDone{false};
    std::atomic<qint64> done{0}, total{0};
    Result result{};
    const auto stopped = [&] { return cancel.load() || (fileInvalid && fileInvalid->load()); };
    QString problem;
    ReplayProgressDialog progress(fileInvalid ? nullptr : parent);
    if (fileInvalid)
        makeTransient(progress, parent);
    progress.setObjectName(fault ? "faultWindowProgress" : recovery ? "recoverPrefixProgress" : fileInvalid ? "replayCsvProgress" : "indexedReplayProgress");
    progress.setWindowTitle(fault ? QStringLiteral("导出回放故障片段") : recovery ? QStringLiteral("恢复中断记录") : fileInvalid ? QStringLiteral("导出离线记录 CSV") : QStringLiteral("原始记录索引"));
    progress.setWindowModality(fileInvalid ? Qt::NonModal : Qt::ApplicationModal);
    progress.setWindowFlag(Qt::WindowCloseButtonHint, false);
    progress.resize(460, 140);
    auto *layout = new QVBoxLayout(&progress);
    auto *label = new QLabel(title, &progress);
    label->setWordWrap(true);
    auto *bar = new QProgressBar(&progress);
    bar->setRange(0, 1000);
    bar->setValue(0);
    auto *cancelButton = new QPushButton(QStringLiteral("取消"), &progress);
    cancelButton->setObjectName(fault ? "cancelFaultWindow" : recovery ? "cancelRecoverPrefix" : fileInvalid ? "cancelReplayCsv" : "cancelIndexedReplay");
    layout->addWidget(label);
    layout->addWidget(bar);
    layout->addWidget(cancelButton, 0, Qt::AlignRight);
    progress.onCancel = [&] {
        cancel.store(true);
        label->setText(QStringLiteral("正在取消，请稍候…"));
        cancelButton->setEnabled(false);
    };
    QObject::connect(cancelButton, &QPushButton::clicked, &progress, progress.onCancel);
    std::unique_ptr<QThread> worker(QThread::create([&] {
        result = work(&problem, stopped, [&](qint64 bytes, qint64 all) {
            done.store(bytes);
            total.store(all);
        });
        calculationDone.store(true);
    }));
    QEventLoop wait;
    QObject::connect(worker.get(), &QThread::finished, &wait, &QEventLoop::quit);
    QTimer refresh;
    QObject::connect(&refresh, &QTimer::timeout, &progress, [&] {
        const qint64 all = total.load();
        const qint64 rows = done.load();
        bar->setValue(all > 0 ? qBound(0, int(1000.0L * rows / all), 1000) : 0);
        if (fault && all > 0 && rows == all)
            bar->setFormat(QStringLiteral("已写入所选行，正在复核原档…"));
        else if (fileInvalid && all > 0 && !recovery)
            bar->setFormat(QStringLiteral("%p% · %L1 / %L2 行").arg(rows).arg(all));
    });
    refresh.start(50);
    // Avoid a flash for a tiny slice. The Session cancel action is live even
    // before this dialog becomes visible, and both cancel paths share one gate.
    if (fault) {
        QTimer::singleShot(100, &progress, [&] {
            if (!calculationDone.load() && !stopped()) progress.show();
        });
    } else {
        progress.show();
    }
    worker->start();
    if (!worker->isFinished())
        wait.exec();
    if (fileInvalid && !calculationDone.load())
        cancel.store(true); // application exited the nested loop
    worker->wait();
    refresh.stop();
    progress.hide();
    if (stopped()) {
        if (cancelled) *cancelled = true;
        if (error)
            *error = fault ? QStringLiteral("已取消故障片段导出，没有生成新文件。")
                              : recovery ? QStringLiteral("已取消恢复，没有生成新文件。")
                              : fileInvalid ? QStringLiteral("已取消导出，没有生成新 CSV。")
                                : QStringLiteral("已取消，未应用新的回放数据。");
        return Result{};
    }
    if (!result && error)
        *error = problem;
    return result;
}
} // namespace
class TimelineWidget final : public QWidget {
    Q_OBJECT
  public:
    explicit TimelineWidget(QWidget *parent = nullptr) : QWidget(parent) {
        setMinimumHeight(122);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setObjectName("timelineWidget");
        setToolTip(QStringLiteral(
            "按记录时标定位：ASC 用外部文件时标，原生回放用原档主机单调时标；均不代表硬件同步或因果。"));
        redraw_.setInterval(100);
        connect(&redraw_, &QTimer::timeout, this, [this] {
            if (dirty_) {
                dirty_ = false;
                update();
            }
        });
        redraw_.start();
    }
    void clearEvents() {
        ticks_.clear();
        highest_ = 0;
        dirty_ = true;
        update();
    }
    void appendEvents(const QVector<RawEvent> &events) {
        QVector<Tick> in;
        in.reserve(qMin(int(events.size()), 8000));
        for (const auto &e : events) {
            if (e.seq <= highest_)
                continue;
            highest_ = e.seq;
            const bool warning = payload(e).left(96).contains("WARN") || e.note.contains("WARN");
            in.append(Tick{e.seq, e.monoNs, e.channel, e.can.id, e.serial, e.can.extended, e.can.fd, e.tx,
                           warning});
        }
        if (in.size() >= 8000)
            ticks_ = in.mid(in.size() - 8000);
        else {
            const int excess = qMax(0, int(ticks_.size() + in.size()) - 8000);
            if (excess)
                ticks_.erase(ticks_.begin(), ticks_.begin() + excess);
            ticks_ += in;
        }
        dirty_ = true;
    }
    void setEvents(const QVector<RawEvent> &events, quint64 selected, const QVector<quint64> &markers) {
        clearEvents();
        appendEvents(events);
        select(selected, markers);
    }
    void select(quint64 selected, const QVector<quint64> &markers) {
        selected_ = selected;
        markers_ = markers;
        dirty_ = true;
        update();
    }
    void setLogSubscriptions(const QVector<CanRxFilter> &filters) {
        if (filters != logFilters_) {
            logFilters_ = filters;
            dirty_ = true;
            update();
        }
    }
    Q_INVOKABLE int lanesForSequence(quint64 seq) const {
        for (const auto &tick : ticks_)
            if (tick.seq == seq)
                return lanes(tick);
        return 0;
    }
    bool contains(quint64 seq) const {
        for (const auto &x : ticks_)
            if (x.seq == seq)
                return true;
        return false;
    }
  signals:
    void eventSelected(quint64 seq);

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto &pal = theme::tokens();
        p.fillRect(rect(), pal.surface);
        p.setPen(pal.text);
        QFont bold = font();
        bold.setBold(true);
        p.setFont(bold);
        p.drawText(QRect(11, 6, width() - 22, 18), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("统一时间轴"));
        p.setFont(font());
        p.setPen(pal.secondary);
        p.drawText(QRect(140, 6, width() - 155, 18), Qt::AlignRight | Qt::AlignVCenter,
                   (property("recordTimeLabel").toString().isEmpty()
                        ? QStringLiteral("本机单调时标")
                        : property("recordTimeLabel").toString()) +
                       QStringLiteral(" · Log 轨按接收订阅 · ≤ 8,000 · 点击定位"));
        const int x0 = 94, x1 = qMax(102, width() - 16), tw = x1 - x0, y0 = 32, dy = 24;
        if (ticks_.isEmpty()) {
            p.drawText(QRect(x0, 30, tw, 64), Qt::AlignCenter, QStringLiteral("等待事件或打开离线记录"));
            return;
        }
        bounds();
        const QStringList names = {QStringLiteral("CAN Trace"), QStringLiteral("CAN Log"),
                                   QStringLiteral("UART")};
        for (int lane = 0; lane < 3; ++lane) {
            const int y = y0 + lane * dy;
            p.setPen(pal.secondary);
            p.drawText(QRect(7, y, 80, 17), Qt::AlignRight | Qt::AlignVCenter, names.at(lane));
            p.fillRect(QRect(x0, y, tw, 16), pal.surfaceAlt);
            p.setPen(pal.grid);
            for (int i = 0; i <= 4; ++i) {
                int x = x0 + tw * i / 4;
                p.drawLine(x, y, x, y + 16);
            }
        }
        qint64 selectTime = -1;
        // Render at most one mark per pixel and lane to avoid overdraw at high rates.
        QVector<quint8> bins(qMax(1, tw) * 3, 0);
        for (const auto &t : ticks_) {
            if (t.time < first_ || t.time > last_)
                continue;
            int px = qBound(0, int(double(t.time - first_) / qMax<qint64>(1, last_ - first_) * tw), tw - 1);
            quint8 flag = t.warning ? 3 : t.tx ? 2 : 1;
            const int mask = lanes(t);
            for (int lane = 0; lane < 3; ++lane)
                if (mask & (1 << lane)) {
                    const int ix = lane * tw + px;
                    bins[ix] = qMax(bins[ix], flag);
                }
            if (t.seq == selected_)
                selectTime = t.time;
            if (markers_.contains(t.seq))
                p.fillRect(QRect(x0 + px - 1, y0 - 4, 3, 4), pal.warning);
        }
        for (int lane = 0; lane < 3; ++lane)
            for (int i = 0; i < tw; ++i) {
                int flag = bins[lane * tw + i];
                if (!flag)
                    continue;
                QColor color = flag == 3   ? pal.warning
                               : flag == 2 ? pal.danger
                               : lane == 2 ? theme::seriesColor(2)
                               : lane == 1 ? theme::seriesColor(1)
                                           : theme::seriesColor(0);
                p.fillRect(QRect(x0 + i, y0 + lane * dy + 3, flag == 3 ? 3 : 2, 10), color);
            }
        if (selectTime >= first_ && selectTime <= last_) {
            int xx = x0 + int(double(selectTime - first_) / qMax<qint64>(1, last_ - first_) * tw);
            p.setPen(QPen(pal.accent, 1.5));
            p.drawLine(xx, y0 - 4, xx, y0 + 64);
        }
        p.setPen(pal.muted);
        QFont sm = font();
        sm.setPointSizeF(qMax(7.0, sm.pointSizeF() - 1));
        p.setFont(sm);
        for (int i = 0; i <= 4; ++i) {
            const qint64 t = first_ + (last_ - first_) * i / 4;
            const int xx = x0 + tw * i / 4;
            p.drawText(QRect(xx - 34, 104, 68, 14), Qt::AlignHCenter, fmtSeconds(t) + "s");
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (ticks_.isEmpty())
            return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const QPointF pos = event->position();
#else
        const QPointF pos = event->localPos();
#endif
        const int x0 = 94, x1 = qMax(102, width() - 16);
        if (pos.x() < x0 || pos.x() > x1)
            return;
        bounds();
        const int lane = qBound(0, int((pos.y() - 32) / 24), 2);
        const qint64 t = first_ + qint64(double(last_ - first_) * (pos.x() - x0) / (x1 - x0));
        quint64 candidate = 0;
        qint64 best = std::numeric_limits<qint64>::max();
        for (const auto &tick : ticks_)
            if (lanes(tick) & (1 << lane)) {
                const qint64 d = qAbs(tick.time - t);
                if (d < best) {
                    best = d;
                    candidate = tick.seq;
                }
            }
        if (candidate)
            emit eventSelected(candidate);
    }

  private:
    struct Tick {
        quint64 seq;
        qint64 time;
        QString channel;
        quint32 id;
        bool serial, extended, fd, tx, warning;
    };
    int lanes(const Tick &t) const {
        if (t.serial)
            return 4;
        // Raw CAN always appears in Trace; overlapping passive Log subscriptions
        // annotate the same immutable event on the second lane, never duplicate it.
        for (const auto &filter : logFilters_)
            if (filter.matches(t.channel, t.id, t.extended, t.fd, t.tx))
                return 3;
        return 1;
    }
    QVector<Tick> ticks_;
    QVector<CanRxFilter> logFilters_;
    QVector<quint64> markers_;
    quint64 selected_ = 0, highest_ = 0;
    qint64 first_ = 0, last_ = 1;
    QTimer redraw_;
    bool dirty_ = false;
    void bounds() {
        if (ticks_.isEmpty()) {
            first_ = 0;
            last_ = 1;
            return;
        }
        last_ = qMax<qint64>(ticks_.last().time + 100000000, 1000000000);
        first_ = qMax<qint64>(0, last_ - 10000000000LL);
        if (ticks_.first().time > first_)
            first_ = qMax<qint64>(0, ticks_.first().time - 50000000);
        for (const auto &t : ticks_)
            if (t.seq == selected_ && t.time < first_) {
                first_ = qMax<qint64>(0, t.time - 3000000000LL);
                last_ = t.time + 7000000000LL;
                break;
            }
    }
};

MainWindow::MainWindow(QWidget *parent, bool acceptanceOnly, bool demoWorkspace)
    : QMainWindow(parent), hub_(new EventHub(this)), acceptanceOnly_(acceptanceOnly),
      deviceFirst_(!acceptanceOnly && !demoWorkspace) {
    hub_->setMockAllowed(!deviceFirst_);
    setWindowTitle((acceptanceOnly_ ? QStringLiteral("CanDesk · 独立合成验收 · v%1")
                                    : QStringLiteral("CanDesk · 汽车总线调试工作台 · v%1")).arg(qApp->applicationVersion()));
    setObjectName("CanDeskMainWindow");
    setMinimumSize(deviceFirst_ ? QSize(900, 520) : QSize(1080, 610));
    QSize preferred(1720, 1000);
    if (deviceFirst_ && screen()) {
        // A normal launch (not just a test with --window-size) must keep
        // the right-hand stop command and bottom layouts on laptop screens.
        const auto margins = QSize(16, 16 + style()->pixelMetric(QStyle::PM_TitleBarHeight));
        preferred = preferred.boundedTo(screen()->availableGeometry().size() - margins);
    }
    resize(preferred.expandedTo(minimumSize()));
    setDockNestingEnabled(true);
    setDockOptions(AnimatedDocks | AllowNestedDocks | AllowTabbedDocks | GroupedDragging);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(3);
    auto *modeRow = new QWidget(central);
    modeRow->setObjectName("modeStrip");
    auto *modeLayout = new QHBoxLayout(modeRow);
    modeLayout->setContentsMargins(12, 4, 10, 4);
    modeLayout->setSpacing(8);
    theme::setRole(modeRow, "topbar");
    workspaceHeader_ = new ElidedLabel(QStringLiteral("RadarBench / 报文 Trace"), modeRow, 390);
    workspaceHeader_->setObjectName("workspaceBreadcrumb");
    workspaceHeader_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    theme::setRole(workspaceHeader_, "section");
    modeLayout->addWidget(workspaceHeader_);
    modeChip_ = new QLabel(QStringLiteral("MOCK CAN"), modeRow);
    modeChip_->setObjectName("modeChip");
    theme::setRole(modeChip_, "pill");
    theme::setState(modeChip_, "warning");

    auto *banner =
        new ElidedLabel(QStringLiteral("合成总线 · 默认虚拟TX；物理串口连接后可手动发送。"), modeRow, 520);
    banner->setObjectName("simulationBanner");
    banner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    banner->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    banner->setToolTip(banner->text());
    theme::setRole(banner, "muted");
    modeLayout->addWidget(banner, 1);
    modeLayout->addWidget(modeChip_);
    layout->addWidget(modeRow);
    tabs_ = new QTabWidget(central);
    tabs_->setObjectName("primaryTabs");
    tabs_->setDocumentMode(true);
    trace_ = new TracePanel(hub_, tabs_);
    trace_->setObjectName("tracePanel");
    tx_ = new TxPanel(hub_, tabs_, !deviceFirst_);
    tx_->setObjectName("txPanel");
    tabs_->addTab(trace_, theme::icon("trace"), QStringLiteral("报文 Trace"));
    // The plan and editor already own independent scroll/split regions;
    // an outer scroller would hide the pinned DLC/HEX safety preview on laptops.
    txPage_ = tx_;
    tabs_->addTab(txPage_, theme::icon("send"), QStringLiteral("发送计划"));
    scope_ = new SignalScope(tabs_);
    scope_->setObjectName("signalScopePage");
    tabs_->addTab(scope_, theme::icon("scope"), QStringLiteral("信号趋势"));
    dbcBrowser_ = new DbcBrowser(tabs_);
    dbcBrowser_->setImportAllowed(!acceptanceOnly_);
    connect(dbcBrowser_, &DbcBrowser::importRequested, this, &MainWindow::chooseDbcForChannel);
    dbcBrowser_->setObjectName("dbcBrowserPage");
    tabs_->addTab(dbcBrowser_, theme::icon("database"), QStringLiteral("DBC 字典"));
    stats_ = new ChannelStatsPanel(hub_, tabs_);
    stats_->setObjectName("channelStatsPage");
    tabs_->addTab(stats_, theme::icon("stats"), QStringLiteral("测量统计"));
    connect(
        stats_, &ChannelStatsPanel::focusTrace, this, [this](const QString &channel, quint32 id, bool ext) {
            TracePanel *target=trace_;
            QString targetView;
            if(deviceFirst_){
                target=nullptr;
                for(const auto &v:registry_.views()){
                    auto it=workspaceViews_.find(v.id);
                    if(v.kind==ViewKind::Trace && it!=workspaceViews_.end() && it->trace &&
                       it->trace->matchesWorkspaceChannel(channel)){
                        target=it->trace;targetView=v.id;break;
                    }
                }
                if(!target){statusBar()->showMessage(QStringLiteral("当前来源没有匹配 %1 的 Trace，请先明确绑定").arg(channel),4000);return;}
            }
            if(!target->focusIdFilter(channel,id,ext)){
                statusBar()->showMessage(QStringLiteral("无法按 %1 / %2 设置当前 Trace 的显示筛选").arg(channel,formatId(id)),4000);
                return;
            }
            if(deviceFirst_)showWorkspaceView(targetView);else showTrace();
            statusBar()->showMessage(
                QStringLiteral("已按测量统计设置显示筛选 %1 / %2；方向和 CAN 类型未限制").arg(channel, formatId(id)),
                4200);
        });
    sessions_ = new SessionManager(tabs_);
    sessions_->setObjectName("sessionManagerPage");
    tabs_->addTab(sessions_, theme::icon("session"), QStringLiteral("会话记录"));
    tabs_->setIconSize(QSize(15, 15));
    tabs_->setUsesScrollButtons(true);
    if (deviceFirst_) {
        workspacePages_ = new QStackedWidget(central);
        workspacePages_->setObjectName("deviceWorkspacePages");
        welcome_ = new WorkspaceWelcome(workspacePages_);
        workspacePages_->addWidget(welcome_);
        workspacePages_->addWidget(tabs_);
        freeCanvas_ = new FreeWorkspaceCanvas(workspacePages_);
        freeCanvas_->setObjectName("freeWorkspaceCanvas");
        workspacePages_->addWidget(freeCanvas_);
        workspacePages_->setCurrentWidget(welcome_);
        layout->addWidget(workspacePages_, 1);
        desktopStrip_=new WorkspaceDesktopStrip(central);
        layout->addWidget(desktopStrip_);
        connect(desktopStrip_,&WorkspaceDesktopStrip::currentRequested,this,[this]{++desktopRequestGeneration_;setWorkspace("device");});
        connect(desktopStrip_,&WorkspaceDesktopStrip::layoutRequested,this,[this](const QString &name){
            // Explicit desktop selection, queued until the tab event dispatch ends.
            const auto request=++desktopRequestGeneration_,scene=sceneGeneration_;
            QTimer::singleShot(0,this,[this,name,request,scene]{
                if(request!=desktopRequestGeneration_||scene!=sceneGeneration_||restoring_)return;
                if(!applyNamedWorkspace(name))refreshWorkspaceList();
            });
        });
    } else
        layout->addWidget(tabs_, 1);
    buildReplayControls(layout, central);
    timeline_ = new TimelineWidget(central);
    timeline_->setObjectName("unifiedTimeline");
    layout->addWidget(timeline_);
    setCentralWidget(central);
    projectDock_ = new QDockWidget(deviceFirst_?QStringLiteral("工程资源管理器"):QStringLiteral("项目导航  /  EXPLORER"), this);
    projectDock_->setObjectName("projectDock");
    projectDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    projectDock_->setMinimumWidth(178);
    auto *projectBody = new QWidget(projectDock_);
    auto *projectLayout = new QVBoxLayout(projectBody);
    projectLayout->setContentsMargins(deviceFirst_?3:7, deviceFirst_?3:6, deviceFirst_?3:7, deviceFirst_?3:5);
    projectLayout->setSpacing(deviceFirst_?3:6);
    projectSearch_ = new QLineEdit(projectBody);
    projectSearch_->setObjectName("projectSearch");
    projectSearch_->setPlaceholderText(QStringLiteral("搜索设备、控件或书签"));
    projectSearch_->setClearButtonEnabled(true);
    projectSearch_->addAction(theme::icon("search", theme::Tone::Muted), QLineEdit::LeadingPosition);
    projectLayout->addWidget(projectSearch_);
    tree_ = new QTreeWidget(projectBody);
    tree_->setObjectName("projectTree");
    tree_->setHeaderHidden(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &MainWindow::treeMenu);
    tree_->setIndentation(deviceFirst_?15:13);
    tree_->setAlternatingRowColors(false);
    tree_->setFrameShape(deviceFirst_?QFrame::StyledPanel:QFrame::NoFrame);
    tree_->setIconSize(QSize(16, 16));
    tree_->setUniformRowHeights(true);
    tree_->setRootIsDecorated(true);
    tree_->setTextElideMode(Qt::ElideRight);
    projectLayout->addWidget(tree_, 1);
    connect(projectSearch_, &QLineEdit::textChanged, this, &MainWindow::filterTree);
    projectDock_->setWidget(projectBody);
    addDockWidget(Qt::LeftDockWidgetArea, projectDock_);
    propertyDock_ = new QDockWidget(QStringLiteral("检查器  /  INSPECTOR"), this);
    propertyDock_->setObjectName("propertyDock");
    propertyDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    propertyDock_->setMinimumWidth(238);
    auto *props = new QWidget(propertyDock_);
    auto *pv = new QVBoxLayout(props);
    pv->setContentsMargins(8, 5, 8, 7);
    pv->setSpacing(6);
    inspector_ = new QTextBrowser(props);
    inspector_->setOpenExternalLinks(false);
    inspector_->setObjectName("eventInspector");
    inspector_->setFrameShape(QFrame::NoFrame);
    inspector_->document()->setDocumentMargin(3);
    pv->addWidget(inspector_, 1);
    auto *inspectActions = new QHBoxLayout;
    inspectActions->setContentsMargins(0, 0, 0, 0);
    inspectActions->setSpacing(4);
    auto *pin = new QPushButton(theme::icon("pin"), QStringLiteral("观察信号"), props);
    pin->setObjectName("pinSignalWatch");
    connect(pin, &QPushButton::clicked, this, &MainWindow::pinWatch);
    inspectActions->addWidget(pin, 1);
    pin->setToolTip(QStringLiteral("将当前 CAN 事件的 DBC 字段加入 Watch 和曲线"));
    auto *copyRaw = new QPushButton(theme::icon("copy"), QStringLiteral("HEX"), props);
    copyRaw->setObjectName("inspectorCopyHex");
    copyRaw->setToolTip(QStringLiteral("复制所选原始事件的精确字节"));
    connect(copyRaw, &QPushButton::clicked, this, [this] {
        if (selectedUnavailable_) {
            statusBar()->showMessage(QStringLiteral("原始事件未定位，不能复制 HEX"), 3000);
            return;
        }
        const auto events = hub_->snapshot();
        const auto it = std::find_if(events.cbegin(), events.cend(),
                                     [this](const RawEvent &e) { return e.seq == selected_; });
        if (it == events.cend()) {
            statusBar()->showMessage(QStringLiteral("所选原始事件不在当前历史中"), 3000);
            return;
        }
        QApplication::clipboard()->setText(hexBytes(payload(*it)));
        statusBar()->showMessage(QStringLiteral("已复制原始 HEX  ·  #%1").arg(it->seq), 2500);
    });
    inspectActions->addWidget(copyRaw);
    auto *markEvent = new QPushButton(theme::icon("bookmark"), QString(), props);
    markEvent->setObjectName("inspectorMark");
    markEvent->setToolTip(QStringLiteral("为当前准确事件添加书签 (F8)"));
    connect(markEvent, &QPushButton::clicked, this, &MainWindow::mark);
    inspectActions->addWidget(markEvent);
    pv->addLayout(inspectActions);
    auto *nearbyButton =
        new QPushButton(theme::icon("search"), QStringLiteral("查找附近 CAN · ±500ms"), props);
    nearbyButton->setObjectName("inspectorNearbyCan");
    nearbyButton->setToolTip(QStringLiteral(
        "按文件记录时标列出邻近原始 CAN 事件；非同帧或因果。ASC 是外部文件时间，非本机采集时间。"));
    connect(nearbyButton, &QPushButton::clicked, this, [this] {
        if (!selectedUnavailable_)
            showNearbyCanMenu(selected_);
        else
            statusBar()->showMessage(QStringLiteral("原始事件未定位，无法计算邻近关联"), 3000);
    });
    pv->addWidget(nearbyButton);
    propertyDock_->setWidget(props);
    addDockWidget(Qt::RightDockWidgetArea, propertyDock_);
    buildHealthDock();
    buildWatchDock();
    tabifyDockWidget(propertyDock_, healthDock_);
    tabifyDockWidget(propertyDock_, watchDock_);
    triggerDock_ = new QDockWidget(QStringLiteral("被动故障书签"), this);
    triggerDock_->setObjectName("faultTriggerDock");
    triggerDock_->setMinimumWidth(244);
    triggerPanel_ = new FaultTriggerPanel(triggerDock_);
    triggerDock_->setWidget(triggerPanel_);
    addDockWidget(Qt::RightDockWidgetArea, triggerDock_);
    tabifyDockWidget(propertyDock_, triggerDock_);
    triggerDock_->hide();
    connect(triggerPanel_, &FaultTriggerPanel::bookmarkRequested, this, &MainWindow::addAutoBookmark);
    connect(triggerPanel_, &FaultTriggerPanel::eventRequested, this, &MainWindow::goMarker);
    propertyDock_->raise();
    if (!acceptanceOnly_ && (deviceFirst_ || qApp->property("radarTestMode").toBool())) {
        canDeviceDock_ = new QDockWidget(QStringLiteral("ZLG 200U · 真实 CAN 配置"), this);
        canDeviceDock_->setObjectName("canDeviceDock");
        canDevicePanel_ = new drivers::CanDevicePanel(hub_, canDeviceDock_);
        canDeviceDock_->setWidget(canDevicePanel_);
        addDockWidget(Qt::RightDockWidgetArea, canDeviceDock_);
        tabifyDockWidget(propertyDock_, canDeviceDock_);
        canDeviceDock_->hide();
        connect(canDevicePanel_, &drivers::CanDevicePanel::stateChanged, this, [this] {
            hub_->setExternalCanTxAuthorized(canDevicePanel_->physicalTxReady());
            updateTree();
            updateModeBanner();
            refreshState();
            if (closeAfterCan_ && !canDevicePanel_->isBusy())
                QTimer::singleShot(0, this, [this] { close(); });
        });
        connect(hub_, &EventHub::physicalTxStopRequested, this, [this] {
            canDevicePanel_->controller()->stopTx();
            // Stop cancels the current queue. A later deliberate click can
            // submit a new request only on the same live, active connection.
            hub_->setExternalCanTxAuthorized(canDevicePanel_->physicalTxReady());
        });
        connect(hub_, &EventHub::physicalCanTxRequested, this,
                [this](quint64 id, const QString &channel, const CanPacket &packet) {
                    QString error;
                    if (!canDevicePanel_->physicalTxReady() ||
                        !canDevicePanel_->controller()->queueTx(id, channel, packet, &error))
                        hub_->completeExternalCanTx(id, channel, packet, false, -1, error);
                });
        connect(canDevicePanel_->controller(), &drivers::CanRxController::txFinished,
                hub_, &EventHub::completeExternalCanTx);
    }
#ifdef RADARDESK_HAVE_SERIALPORT
    if (!acceptanceOnly_ && (deviceFirst_ || qApp->property("radarTestMode").toBool())) {
        serialDock_ = new QDockWidget(QStringLiteral("真实串口 · 连接后可发送"), this);
        serialDock_->setObjectName("serialRxDock");
        serialPanel_ = new drivers::SerialPanel(hub_, serialDock_);
        serialDock_->setWidget(serialPanel_);
        addDockWidget(Qt::RightDockWidgetArea, serialDock_);
        tabifyDockWidget(propertyDock_, serialDock_);
        serialDock_->hide();
        connect(serialPanel_, &drivers::SerialPanel::stateChanged, this, [this] {
            updateModeBanner();
            refreshState();
            updateTree();
        });
    }
#endif
    consoleDock_ = addTerminal("console", "consoleDock", QStringLiteral("CAN Console · 交互"));
    logDock_ = addTerminal("log", "logDock", QStringLiteral("CAN Log · RX only"));
    uartDock_ = addTerminal("uart", "uartDock", QStringLiteral("UART · COM7"));
    splitDockWidget(consoleDock_, logDock_, Qt::Horizontal);
    splitDockWidget(logDock_, uartDock_, Qt::Horizontal);
    if (acceptanceOnly_)
        buildStoryDock();
    buildMenusAndToolbar();
    buildActivityRail();
    buildStatus();
    buildTree();
    if (deviceFirst_) initializeDeviceWorkspace();
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) { updateFocus(); });
    connect(scope_, &SignalScope::sampleSelected, this, [this](quint64 seq, qint64 monoNs) {
        if (replaySeeking_ || replayOpening_ || replayFinding_) return;
        const auto intent = ++replayNavigationIntent_;
        cancelPendingReplaySeek();
        const bool found = hub_->retainedEventTime(seq) == monoNs;
        if (!found && hub_->replayMode()) {
            const auto archive = hub_->replayArchive();
            const qint64 relative = monoNs - hub_->replayStartNs();
            if (archive && relative >= 0 && relative <= hub_->replayDurationNs()) {
                // Defer until the scope cursor callback finishes: the exact
                // seek resets its retained samples. A later explicit request,
                // selection or source switch makes this callback stale.
                const auto scene = sceneGeneration_;
                const auto priorSelection = selected_;
                QTimer::singleShot(0, this, [this, seq, monoNs, scene, intent, archive, priorSelection] {
                    if (!hub_->replayMode() || sceneGeneration_ != scene ||
                            replayNavigationIntent_ != intent || hub_->replayArchive() != archive ||
                            selected_ != priorSelection) return;
                    QString error;
                    const auto result = seekExactReplayResult(seq, monoNs, &error);
                    if (result == ReplaySeekResult::Applied && hub_->retainedEventTime(seq) == monoNs)
                        chooseEvent(seq);
                    else if (result != ReplaySeekResult::Stale) {
                        if(error.isEmpty())error=QStringLiteral("未确认精确原始序号与时标，未选择替代事件。");
                        statusBar()->showMessage(replaySeekNotice(hub_, error), 6000);
                    }
                });
                return;
            }
        }
        if (found)
            chooseEvent(seq);
        else
            statusBar()->showMessage(
                QStringLiteral("趋势样本仍保留；原始事件已超出当前有界历史，请打开原始记录定位。"), 5000);
    });
    connect(dbcBrowser_, &DbcBrowser::watchRequested, this,
            [this](const QString &ch, quint32 id, bool ext, const QString &signal) {
                addWatch(ch, id, ext, signal);
            });
    connect(sessions_, &SessionManager::openRequested, this, [this](const QString &path) {
        QString error;
        if (!openReplayAt(path, &error))
            QMessageBox::warning(this, QStringLiteral("无法回放"), error);
    });
    connect(sessions_, &SessionManager::recordPathRequested, this, [this](const QString &path) {
        QString error;
        if (!startRecordingAt(path, &error))
            QMessageBox::warning(this, QStringLiteral("记录失败"), error);
    });
    connect(sessions_, &SessionManager::notice, this,
            [this](const QString &s) { statusBar()->showMessage(s, 4000); });
    refreshDbBrowser("CAN0");
    refreshDbBrowser("CAN1");
    connect(tx_, &TxPanel::dbcMappingChanged, this, [this](const QString &channel, const QString &path) {
        if (channel == "CAN0")
            dbcPath_ = path;
        refreshDbBrowser(channel);
        refreshReplayDbcProvenance();
        updateTree();
        updateInspector();
        const auto *newDb = tx_->databaseForChannel(channel);
        const QString definition = newDb ? QString::fromLatin1(newDb->fingerprint().toHex()) : QString();
        QVector<int> changed;
        for (int i = 0; i < watches_.size(); ++i) {
            auto &w = watches_[i];
            if (w.channel != channel || w.definitionKey == definition)
                continue;
            w.status = QStringLiteral("映射已更新");
            w.value = QStringLiteral("—");
            w.lastSeq = 0;
            w.pendingGap = true;
            changed.append(i);
        }
        syncScopeSeries();
        if (!restoring_ && !changed.isEmpty()) {
            const auto history = hub_->snapshot();
            for (int i : changed)
                updateWatches(history, i, true);
        }
        refreshWatchTable();
    });
    if (!deviceFirst_) setWorkspace("daily");
    connectTraceSignalLink(trace_);
    connect(trace_, &TracePanel::eventSelected, this, &MainWindow::chooseEvent);
    connect(trace_, &TracePanel::eventMarked, this, [this](quint64 seq) {
        chooseEvent(seq);
        markFrom(trace_);
    });
    connect(timeline_, &TimelineWidget::eventSelected, this, &MainWindow::chooseEvent);
    connect(hub_, &EventHub::eventBatch, this, &MainWindow::refreshBatch);
    connect(hub_, &EventHub::reset, this, [this] {
        ++sceneGeneration_;
        bookmarks_.erase(std::remove_if(bookmarks_.begin(), bookmarks_.end(),
                                        [&](const Bookmark &mark) {
                                            return mark.file.isEmpty() && mark.scene != sceneGeneration_;
                                        }),
                         bookmarks_.end());
        selected_ = 0;
        selectedEventView_.clear();
        selectedUnavailable_ = false;
        nearbyAnchorSeq_ = terminalEvidenceSeq_ = 0;
        terminalEvidence_.clear();
        timeline_->clearEvents();
        // A seek/scene switch must never retain a prior scope history or
        // project bookmark with only a colliding event sequence.
        scope_->clear();
        watchProgress_.clear();
        triggerPanel_->resetScene();
        triggerPanel_->setReplayMode(hub_->replayMode());
        for (auto &w : watches_) {
            w.value = QStringLiteral("—");
            w.status = QStringLiteral("等待事件");
            w.timeNs = 0;
            w.lastSeq = 0;
            w.sourceKey.clear();
            w.pendingGap = false;
        }
        activateBookmarks();
        refreshWatchTable();
        updateInspector();
        updateTimeline();
        refreshState();
    });
    connect(hub_, &EventHub::stateChanged, this, &MainWindow::refreshReplayDbcProvenance);
    connect(hub_, &EventHub::stateChanged, this, &MainWindow::refreshState);
    connect(hub_, &EventHub::stateChanged, this, &MainWindow::refreshHealth);
    connect(hub_, &EventHub::notice, this, [this](const QString &s) {
        statusBar()->showMessage(s, 5500);
        appendDiagnostic(s);
    });
    connect(hub_, &EventHub::stateChanged, this, [this, wasVerified=false]() mutable {
        const bool replay = hub_->replayMode();
        const bool verified = replay && bool(hub_->replayArchive());
        // The original notice remains untouched in the diagnostic log.
        // This transition is meaningful without matching translated or
        // implementation-specific error strings: the verified archive is gone
        // but replay is still in its read-only failure state.
        if (wasVerified && replay && !verified)
            statusBar()->showMessage(replayInvalidationHint(),6500);
        else if ((!replay || verified) && statusBar()->currentMessage()==replayInvalidationHint())
            statusBar()->clearMessage();
        wasVerified = verified;
    });
    connect(hub_, &EventHub::replayPositionChanged, this, [this](qint64, qint64) { updateReplayControls(); });
    healthClock_.start();
    watchUiClock_.start();
    auto *ticker = new QTimer(this);
    connect(ticker, &QTimer::timeout, this, [this] {
        refreshState();
        refreshHealth();
    });
    ticker->start(500);
    auto *watchTicker = new QTimer(this);
    connect(watchTicker, &QTimer::timeout, this, [this] {
        if (watchUiDirty_) {
            watchUiDirty_ = false;
            refreshWatchTable();
        }
    });
    watchTicker->start(60);
    if (!acceptanceOnly_ && !deviceFirst_) {
        hub_->seedDemo();
        auto mockCan = [this](const QString &ch, quint32 id, const QByteArray &data) {
            RawEvent e;
            e.channel = ch;
            e.can.id = id;
            e.can.data = data;
            e.data = data;
            e.note = "SIM RX";
            hub_->injectMock(e);
        };
        auto mockText = [&mockCan](quint32 id, const QByteArray &text) {
            for (const auto &f : fragmentConsole(text))
                mockCan("CAN0", id, f);
        };
        mockText(0x100, "[INFO] sensor task online");
        mockCan("CAN0", 0x211, QByteArray::fromHex("01000100"));
        mockText(0x100, "[INFO] frame=4216 ready");
        mockText(0x100, "[WARN] frame=4217 cycle overrun");
        RawEvent u;
        u.channel = "COM7";
        u.serial = true;
        u.data = "[WARN] loop duration 64 ms\r\n";
        u.note = "SIM UART";
        hub_->injectMock(u);
        mockCan("CAN0", 0x321, QByteArray::fromHex("320103E80000000000000000"));
        mockText(0x580, "cycle_ms=64");
        mockText(0x100, "[INFO] frame=4218 ready");
        u.data = "[INFO] next cycle started\r\n";
        hub_->injectMock(u);
        hub_->startMock(); // deliberately synthetic receive stream; TX remains locked.
    }
    QTimer::singleShot(50, this, [this] {
        if (deviceFirst_) {
            resizeDocks({projectDock_}, {width() <= 1450 ? 235 : 270}, Qt::Horizontal);
            defaultLayout_ = saveState(2);
            ensureActivityRail();
            refreshState();
            return;
        }
        const bool compact = width() <= 1450 || height() < 860;
        resizeDocks({projectDock_, propertyDock_}, compact ? QList<int>{190, 245} : QList<int>{214, 272},
                    Qt::Horizontal);
        if (compact) {
            auto cfg = trace_->config();
            auto cols = cfg.value("columns").toArray();
            const QMap<int, int> compactWidths{{0, 92},  {1, 54},   {2, 42},  {3, 78},  {4, 70},
                                               {5, 38},  {6, 42},   {7, 52},  {8, 222}, {9, 52},
                                               {10, 68}, {11, 112}, {15, 76}, {21, 105}};
            for (int i = 0; i < cols.size(); ++i) {
                auto row = cols[i].toObject();
                const int c = row.value("index").toInt();
                if (compactWidths.contains(c))
                    row["width"] = compactWidths.value(c);
                if (c == 5)
                    row["hidden"] = true; // BRS stays in inspector/column menu
                cols[i] = row;
            }
            cfg["columns"] = cols;
            trace_->applyConfig(cfg);
        }
        resizeDocks({consoleDock_, logDock_, uartDock_}, {335, 365, 300}, Qt::Horizontal);
        // A 768-line laptop needs useful Trace rows rather than squeezing
        // every panel into the same vertical space. The timeline remains one click away.
        if (height() < 860 && timelineAction_)
            timelineAction_->setChecked(false);
        const int dockH = compact ? 185 : qBound(205, height() / 3 - 25, 300);
        resizeDocks({consoleDock_, logDock_, uartDock_}, {dockH, dockH, dockH}, Qt::Vertical);
        propertyDock_->show();
        propertyDock_->raise();
        defaultLayout_ = saveState(2);
        if (acceptanceOnly_)
            showStoryGuide();
        else if (compact)
            projectDock_->hide(); // reclaim data width on laptop; Ctrl+B restores it
        ensureActivityRail();
        updateTimeline();
        refreshState();
    });
}
QDockWidget *MainWindow::addTerminal(const QString &kind, const QString &objectName, const QString &title) {
    auto *dock = new QDockWidget(title, this);
    dock->setObjectName(objectName);
    dock->setAllowedAreas(Qt::AllDockWidgetAreas);
    auto k = kind == "console" ? TerminalPanel::Kind::Console
                               : (kind == "log" ? TerminalPanel::Kind::Log : TerminalPanel::Kind::Uart);
    auto *panel = new TerminalPanel(hub_, k, dock);
    panel->setObjectName(objectName + "Panel");
    dock->setWidget(panel);
    dock->setMinimumHeight(128);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
    connect(panel, &TerminalPanel::eventSelected, this,
            [this, panel](quint64 seq) { syncEventSelection(seq, panel); });
    connect(panel, &TerminalPanel::lineSelected, this, &MainWindow::rememberTerminalLine);
    connect(panel, &TerminalPanel::revealRequested, this, [this](quint64 seq) {
        if (!navigateExactCan(seq, true)) {
            const auto events=hub_->snapshot();
            const bool retained=std::any_of(events.cbegin(),events.cend(),[seq](const RawEvent &e){
                return !e.serial&&e.seq==seq;
            });
            statusBar()->showMessage(retained
                ? QStringLiteral("原始 CAN #%1 已保留；当前没有能定位它的 Trace，请检查通道绑定、冻结或滚动缓存").arg(seq)
                : QStringLiteral("精确原始 CAN 事件不在当前历史"), 4500);
        }
    });
    connect(panel, &TerminalPanel::nearbyCanRequested, this, &MainWindow::showNearbyCanMenu);
    connect(panel, &TerminalPanel::textLineReady, this, [this,panel](const rd::TerminalLine &line) {
        if (!triggerPanel_ || restoring_ || !triggerPanel_->armed())
            return;
        TriggerObservation o;
        o.role = line.panelRole == "Log"    ? TriggerRole::CanLog
                 : line.panelRole == "UART" ? TriggerRole::Uart
                                            : TriggerRole::ConsoleRx;
        o.channel = line.channel;
        o.sourceKey = line.sourceKey;
        o.text = line.text;
        o.epoch = line.epoch;
        o.firstSeq = line.firstSeq;
        o.lastSeq = line.lastSeq;
        o.firstMonoNs = line.firstMonoNs;
        o.lastMonoNs = line.lastMonoNs;
        o.complete = line.complete;
        o.uncertain = line.uncertain;
        o.replay = line.replay;
        // The passive rule signal is synchronous. Attribute to the observed
        // terminal, not whichever window the user happens to be looking at.
        QScopedValueRollback<QString> observer(observingEventView_, bookmarkViewFor(panel));
        triggerPanel_->observe(o);
    });
    connect(panel, &TerminalPanel::configChanged, this, [this] {
        if (!restoring_)
            updateTree();
    });
    if (viewMenu_ && !deviceFirst_)
        viewMenu_->addAction(dock->toggleViewAction());
    return dock;
}
void MainWindow::addLogWindow() {
    if (deviceFirst_) { addWorkspaceView(ViewKind::Log); return; }
    if (extraDocks_.size() >= 10) {
        statusBar()->showMessage(QStringLiteral("独立附加面板上限 10"), 3000);
        return;
    }
    ++logCount_;
    const QString n = QStringLiteral("logDock%1").arg(logCount_);
    auto *d = addTerminal("log", n, QStringLiteral("CAN Log #%1 · RX only").arg(logCount_));
    extraDocks_.append(d);
    tabifyDockWidget(logDock_, d);
    d->raise();
    updateTree();
}
void MainWindow::addConsoleWindow() {
    if (deviceFirst_) { addWorkspaceView(ViewKind::Console); return; }
    if (extraDocks_.size() >= 10) {
        statusBar()->showMessage(QStringLiteral("独立附加面板上限 10"), 3000);
        return;
    }
    ++consoleCount_;
    auto *d = addTerminal("console", QStringLiteral("consoleDock%1").arg(consoleCount_),
                          QStringLiteral("CAN Console #%1").arg(consoleCount_));
    extraDocks_.append(d);
    tabifyDockWidget(consoleDock_, d);
    d->raise();
    updateTree();
}
void MainWindow::buildMenusAndToolbar() {
    if (deviceFirst_) { buildDeviceMenusAndToolbar(); return; }
    auto *title = new QLabel(QStringLiteral("CanDesk"), menuBar());
    title->setObjectName("workbenchWordmark");
    theme::setRole(title, "title");
    title->setContentsMargins(13, 0, 16, 0);
    menuBar()->setCornerWidget(title, Qt::TopLeftCorner);
    auto *version = new QLabel(QStringLiteral("NATIVE PREVIEW  /  %1").arg(qApp->applicationVersion()), menuBar());
    theme::setRole(version, "muted");
    version->setContentsMargins(8, 0, 12, 0);
    menuBar()->setCornerWidget(version, Qt::TopRightCorner);
    auto *file = menuBar()->addMenu(QStringLiteral("项目"));
    auto *a = file->addAction(QStringLiteral("打开项目…"), this, [this] {
        const auto p =
            QFileDialog::getOpenFileName(this, QStringLiteral("打开 CanDesk 项目"), {},
                                         QStringLiteral("CanDesk project (*.rdp);;JSON (*.json)"));
        if (p.isEmpty())
            return;
        QString e;
        if (!openProject(p, &e))
            QMessageBox::warning(this, QStringLiteral("打开失败"), e);
    });
    a->setShortcut(QKeySequence::Open);
    a = file->addAction(QStringLiteral("保存项目…"), this, [this] {
        auto p = projectPath_;
        if (p.isEmpty())
            p = QFileDialog::getSaveFileName(this, QStringLiteral("保存 CanDesk 项目"),
                                             "CanDesk_Demo.rdp",
                                             QStringLiteral("CanDesk project (*.rdp)"));
        if (p.isEmpty())
            return;
        QString e;
        if (!saveProject(p, &e))
            QMessageBox::warning(this, QStringLiteral("保存失败"), e);
    });
    a->setShortcut(QKeySequence::Save);
    auto *saveAs = file->addAction(QStringLiteral("另存为…"), this, [this] {
        const auto p = QFileDialog::getSaveFileName(
            this, QStringLiteral("另存 CanDesk 项目"),
            projectPath_.isEmpty() ? QStringLiteral("CanDesk_Demo.rdp") : projectPath_,
            QStringLiteral("CanDesk project (*.rdp)"));
        if (p.isEmpty())
            return;
        QString error;
        if (!saveProject(p, &error))
            QMessageBox::warning(this, QStringLiteral("保存失败"), error);
    });
    saveAs->setShortcut(QKeySequence::SaveAs);
    file->addSeparator();
    file->addAction(QStringLiteral("退出"), this, &QWidget::close);
    auto *dev = menuBar()->addMenu(QStringLiteral("设备"));
    auto *manageDbc = dev->addAction(theme::icon("database"), QStringLiteral("DBC 数据库管理"), this, &MainWindow::showDbcBrowser);
    manageDbc->setObjectName("manageDbcMappings");
    dev->addAction(QStringLiteral("启动 Mock 采集"), hub_, &EventHub::startMock);
    dev->addAction(QStringLiteral("停止 Mock 采集"), hub_, &EventHub::stopMock);
    dev->addAction(QStringLiteral("重新注入演示事件"), hub_, &EventHub::seedDemo);
    if (canDeviceDock_) {
        auto *a = dev->addAction(theme::icon("connect"), QStringLiteral("ZLG 200U · 真实 CAN 配置…"), this,
                                 &MainWindow::showCanDevice);
        a->setObjectName("canDeviceLauncher");
    }
    if (serialDock_)
        dev->addAction(QStringLiteral("真实串口 RX/TX 配置…"), this, [this] {
            serialDock_->show();
            serialDock_->raise();
        });
    else {
        auto *missing = dev->addAction(QStringLiteral("真实串口（未构建 Qt SerialPort）"));
        missing->setEnabled(false);
    }
    viewMenu_ = menuBar()->addMenu(QStringLiteral("视图"));
    viewMenu_->addAction(QStringLiteral("CAN Monitor"), this, &MainWindow::showTrace);
    viewMenu_->addAction(QStringLiteral("CAN TX / DBC"), this, &MainWindow::showTx);
    viewMenu_->addAction(QStringLiteral("信号示波器"), this, &MainWindow::showScope);
    viewMenu_->addAction(QStringLiteral("DBC 字典"), this, &MainWindow::showDbcBrowser);
    viewMenu_->addAction(theme::icon("stats"), QStringLiteral("测量统计"), this, &MainWindow::showStats);
    viewMenu_->addAction(QStringLiteral("会话中心"), this, &MainWindow::showSessions);
    viewMenu_->addAction(QStringLiteral("载入合成示波例"), this, &MainWindow::addDemoWatches);
    timelineAction_ = viewMenu_->addAction(QStringLiteral("时间轴"));
    timelineAction_->setToolTip(QStringLiteral("显示/隐藏统一时间轴"));
    timelineAction_->setObjectName("toggleTimeline");
    timelineAction_->setCheckable(true);
    timelineAction_->setChecked(true);
    connect(timelineAction_, &QAction::toggled, this,
            [this](bool checked) { timeline_->setVisible(checked && !workspaceFocus_); });
    auto *density = viewMenu_->addMenu(QStringLiteral("显示密度"));
    auto *group = new QActionGroup(density);
    group->setExclusive(true);
    for (int points : {9, 10, 11}) {
        auto *action = density->addAction(points == 9    ? QStringLiteral("紧凑 9pt")
                                          : points == 10 ? QStringLiteral("标准 10pt")
                                                         : QStringLiteral("舒适 11pt"));
        action->setCheckable(true);
        group->addAction(action);
        action->setChecked(QApplication::font().pointSize() == points);
        action->setObjectName(QStringLiteral("workbenchFont%1").arg(points));
        connect(action, &QAction::triggered, this, [this, points] { setWorkbenchFontSize(points, true); });
    }
    viewMenu_->addAction(QStringLiteral("工作台设置…"), this, &MainWindow::showPreferences);
    viewMenu_->addSeparator();
    for (auto *dock : {projectDock_, propertyDock_, healthDock_, watchDock_, consoleDock_, logDock_,
                       uartDock_, serialDock_, triggerDock_, canDeviceDock_})
        if (dock)
            viewMenu_->addAction(dock->toggleViewAction());
    viewMenu_->addSeparator();
    viewMenu_->addAction(QStringLiteral("新增 CAN Log"), this, &MainWindow::addLogWindow);
    viewMenu_->addAction(QStringLiteral("新增 CAN Console"), this, &MainWindow::addConsoleWindow);
    viewMenu_->addAction(QStringLiteral("恢复默认停靠布局"), this, [this] {
        if (!defaultLayout_.isEmpty())
            restoreState(defaultLayout_, 2);
        ensureActivityRail();
    });
    auto *session = menuBar()->addMenu(QStringLiteral("会话"));
    session->addAction(QStringLiteral("开始/停止原始记录"), this, &MainWindow::chooseRecord);
    session->addAction(QStringLiteral("打开/退出离线回放"), this, &MainWindow::chooseReplay);
    addArchiveSearchAction(session);
    session->addAction(QStringLiteral("会话中心"), this, &MainWindow::showSessions);
    session->addAction(QStringLiteral("恢复中断记录到新文件…"), this, &MainWindow::chooseRecoverTrace);
    addSessionCsvAction(session);
    session->addAction(QStringLiteral("被动故障书签规则"), this, [this] {
        triggerDock_->show();
        triggerDock_->raise();
    });
    auto *faultSlice = session->addAction(QStringLiteral("导出故障片段（前5s/后3s）…"), this,
                                          &MainWindow::exportFaultWindow);
    faultSlice->setShortcut(QKeySequence("Ctrl+Shift+F"));
    addFaultCancelAction(session);
    addReplayPlayAction(session);
    auto *marker = session->addAction(QStringLiteral("添加事件书签"), this, &MainWindow::mark);
    marker->setShortcut(Qt::Key_F8);
    auto *review =
        session->addAction(QStringLiteral("核对书签来源…"), this, &MainWindow::showBookmarkSourceReview);
    review->setObjectName("reviewBookmarkSources");
    connect(session, &QMenu::aboutToShow, this, [this, review] {
        review->setEnabled(hub_->replayMode() && bool(hub_->replayArchive()) && !bookmarks_.isEmpty());
    });
    auto *help = menuBar()->addMenu(QStringLiteral("帮助"));
    help->addAction(QStringLiteral("关于 CanDesk"), this, [this] {
        QMessageBox::information(
            this, QStringLiteral("CanDesk %1").arg(qApp->applicationVersion()),
            QStringLiteral("C++17 / Qt Widgets  原生联合调试工作台\n\nMock CAN；可选经校验 Win64 ZLG 200U "
                           "新设备默认只听；可手动连接正常模式。可选最多8路独立串口，连接后可手动发送。\n专业 Trace、DBC "
                           "字典/趋势、被动规则书签、原始会话和恢复前缀。"
                           "\nPC 单调时钟定位，非硬件同步；Windows 和物理设备须独立验证。"));
    });
    auto *toolbar = addToolBar(QStringLiteral("调试控制"));
    toolbar->setObjectName("mainToolbar");
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setAllowedAreas(Qt::TopToolBarArea);
    theme::setRole(toolbar, "toolbar");
    toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar->setIconSize(QSize(17, 17));
    startAction_ = toolbar->addAction(
        theme::icon("play", theme::Tone::Success), QStringLiteral("开始 Mock"), this, [this] {
            bool active = hub_->isMockRunning() || (canDevicePanel_ && canDevicePanel_->isBusy());
#ifdef RADARDESK_HAVE_SERIALPORT
            active = active || (serialPanel_ && serialPanel_->isOpen());
#endif
            if (active) {
                stopTx();
                hub_->stopMock();
                if (canDevicePanel_)
                    canDevicePanel_->requestStop();
#ifdef RADARDESK_HAVE_SERIALPORT
                if (serialPanel_)
                    serialPanel_->closePort();
#endif
            } else
                hub_->startMock();
        });
    startAction_->setObjectName("measurementToggle");
    startAction_->setShortcut(QKeySequence("F5"));
    startAction_->setToolTip(QStringLiteral("F5 · 开始仅启动 Mock；停止时请求关闭所有采集及 "
                                            "TX，原始记录可单独结束。真实 CAN 只能在设备面板明确开启"));
    auto *demo = toolbar->addAction(theme::icon("check"), QStringLiteral("验收演示"), this, [this] {
        if (acceptanceOnly_)
            showStoryGuide();
        else
            launchAcceptanceWindow();
    });
    demo->setObjectName("acceptanceLauncher");
    theme::decorate(demo, "check");
    demo->setToolTip(QStringLiteral("创建独立五分钟验收窗口与新记录/工程；不修改当前工程或物理设备。"));
    demo->setShortcut(QKeySequence("Ctrl+Shift+A"));
    toolbar->addSeparator();
    recordAction_ = toolbar->addAction(theme::icon("record", theme::Tone::Danger), QStringLiteral("记录"),
                                       this, &MainWindow::chooseRecord);
    recordAction_->setObjectName("recordingToggle");
    theme::decorate(recordAction_, "record", QStringLiteral("开始/结束原始记录"), theme::Tone::Danger);
    freezeAction_ = toolbar->addAction(theme::icon("pause"), QStringLiteral("冻结"));
    theme::decorate(freezeAction_, "pause", QStringLiteral("仅冻结 Trace 显示；不停止采集/录制"));
    freezeAction_->setCheckable(true);
    connect(freezeAction_, &QAction::toggled, trace_, &TracePanel::setFrozen);
    auto *markAction =
        toolbar->addAction(theme::icon("bookmark"), QStringLiteral("书签"), this, &MainWindow::mark);
    theme::decorate(markAction, "bookmark", QStringLiteral("F8 · 对所选原始事件建立书签"));
    auto *faultAction = toolbar->addAction(theme::icon("export"), QStringLiteral("片段"), this,
                                           &MainWindow::exportFaultWindow);
    theme::decorate(faultAction, "export", QStringLiteral("导出所选事件附近可用的原始故障片段"));
    replayAction_ =
        toolbar->addAction(theme::icon("session"), QStringLiteral("回放"), this, &MainWindow::chooseReplay);
    theme::decorate(replayAction_, "session", QStringLiteral("打开/退出离线回放"));
    toolbar->addSeparator();
    auto *stop = toolbar->addAction(theme::icon("stop", theme::Tone::Danger), QStringLiteral("停止 TX"), this,
                                    &MainWindow::stopTx);
    stop->setObjectName("stopAllTx");
    theme::decorate(stop, "stop", QStringLiteral("停止 CAN/UART 待发任务；已交付驱动字节不可撤回"), theme::Tone::Danger);
    stop->setShortcut(QKeySequence("Ctrl+Shift+X"));
    toolbar->addSeparator();
    theme::decorate(timelineAction_, "timeline", QStringLiteral("显示/隐藏统一时间轴"));
    toolbar->addAction(timelineAction_);
    auto *tools = new QToolButton(toolbar);
    tools->setObjectName("quickPanelMenu");
    tools->setIcon(theme::icon("layout"));
    tools->setText(QStringLiteral("面板"));
    tools->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tools->setPopupMode(QToolButton::InstantPopup);
    auto *quick = new QMenu(tools);
    quick->addAction(theme::icon("health"), QStringLiteral("健康与丢弃诊断"), this, [this] {
        healthDock_->show();
        healthDock_->raise();
    });
    quick->addAction(theme::icon("log"), QStringLiteral("新增 CAN Log"), this, &MainWindow::addLogWindow)
        ->setShortcut(QKeySequence("Ctrl+Shift+L"));
    quick
        ->addAction(theme::icon("terminal"), QStringLiteral("新增 CAN Console"), this,
                    &MainWindow::addConsoleWindow)
        ->setShortcut(QKeySequence("Ctrl+Shift+C"));
    quick->addSeparator();
    quick->addAction(theme::icon("layout"), QStringLiteral("三个终端横向分栏"), this,
                     [this] { arrangeTerminals(false); });
    quick->addAction(theme::icon("layout"), QStringLiteral("三个终端标签堆叠"), this,
                     [this] { arrangeTerminals(true); });
    quick->addSeparator();
    for (auto *dock : {projectDock_, propertyDock_, consoleDock_, logDock_, uartDock_})
        quick->addAction(dock->toggleViewAction());
    tools->setMenu(quick);
    toolbar->addWidget(tools);
    tools->setToolTip(QStringLiteral("停靠面板与终端布局"));
    auto *sp = new QWidget(toolbar);
    sp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(sp);
    toolbar->addWidget(new QLabel(QStringLiteral("工作区"), toolbar));
    workspaceCombo_ = new QComboBox(toolbar);
    workspaceCombo_->setObjectName("workspaceTemplates");
    workspaceCombo_->setMinimumContentsLength(8);
    workspaceCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    refreshWorkspaceList();
    toolbar->addWidget(workspaceCombo_);
    connect(workspaceCombo_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!restoring_)
            setWorkspace(workspaceCombo_->currentData().toString());
    });
    auto *layoutButton = new QToolButton(toolbar);
    layoutButton->setObjectName("workspaceLayoutMenu");
    layoutButton->setIcon(theme::icon("layout"));
    layoutButton->setToolTip(QStringLiteral("保存 / 恢复 / 删除停靠布局，不改变数据或 TX 设置"));
    layoutButton->setPopupMode(QToolButton::InstantPopup);
    auto *layoutMenu = new QMenu(layoutButton);
    layoutMenu->addAction(theme::icon("save"), QStringLiteral("保存当前布局…"), this, [this] {
        bool ok = false;
        const QString name =
            QInputDialog::getText(this, QStringLiteral("保存命名布局"),
                                  QStringLiteral("布局名称（仅项目内）"), QLineEdit::Normal, {}, &ok)
                .trimmed();
        if (!ok || name.isEmpty())
            return;
        const bool replace = namedLayouts_.contains(name);
        if (replace && QMessageBox::question(this, QStringLiteral("替换布局"),
                                             QStringLiteral("覆盖同名布局？")) != QMessageBox::Yes)
            return;
        if (!saveNamedWorkspace(name, replace))
            QMessageBox::warning(this, QStringLiteral("未保存"),
                                 QStringLiteral("布局名称或大小超限，最多 8 个布局。"));
    });
    layoutMenu->addAction(theme::icon("reset"), QStringLiteral("恢复默认停靠布局"), this,
                          &MainWindow::resetWorkspaceLayout);
    layoutMenu->addAction(QStringLiteral("删除命名布局…"), this, [this] {
        const auto names = namedWorkspaces();
        if (names.isEmpty()) {
            statusBar()->showMessage(QStringLiteral("没有命名布局"), 2500);
            return;
        }
        bool ok = false;
        const auto name = QInputDialog::getItem(this, QStringLiteral("删除命名布局"), QStringLiteral("布局"),
                                                names, 0, false, &ok);
        if (!ok)
            return;
        namedLayouts_.remove(name);
        if (workspaceName_ == "custom:" + name)
            workspaceName_ = "daily";
        refreshWorkspaceList();
        updateTree();
        statusBar()->showMessage(QStringLiteral("布局已删除；采集与发送任务未改变"), 3000);
    });
    layoutButton->setMenu(layoutMenu);
    toolbar->addWidget(layoutButton);
    for (auto *action : {freezeAction_, markAction, faultAction, timelineAction_})
        if (auto *widget = qobject_cast<QToolButton *>(toolbar->widgetForAction(action))) {
            widget->setToolButtonStyle(Qt::ToolButtonIconOnly);
            widget->setAccessibleName(action->text());
        }
    if (auto *widget = qobject_cast<QToolButton *>(toolbar->widgetForAction(startAction_)))
        theme::setRole(widget, "success");
    if (auto *widget = qobject_cast<QToolButton *>(toolbar->widgetForAction(stop)))
        theme::setRole(widget, "danger");
    if (acceptanceOnly_) {
        file->setEnabled(false);
        dev->setEnabled(false);
        session->setEnabled(false);
        if (auto *import = tx_->findChild<QPushButton *>("txImportDbc"))
            import->setEnabled(false);
    }
}
void MainWindow::buildStatus() {
    simLabel_ = new QLabel("SIMULATION ONLY", this);
    simLabel_->setObjectName("simulationStatus");
    theme::setRole(simLabel_, "pill");
    healthLabel_ = new QLabel(this);
    timeLabel_ = new QLabel(this);
    statusBar()->addWidget(simLabel_);
    statusBar()->addWidget(healthLabel_, 1);
    healthLabel_->setObjectName("pipelineStatusText");
    healthLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    timeLabel_->setObjectName("clockStatusText");
    statusBar()->addPermanentWidget(timeLabel_);
}
namespace {
// A modal indexed seek can temporarily deactivate the workbench, and native
// activation / MDI focus delivery may follow the locating slot. Restore only
// the explicit Explorer keyboard context, for a short period and never after
// any later user input or competing window activation.
class BookmarkTreeFocusRestore final : public QObject {
  public:
    BookmarkTreeFocusRestore(QWidget *window, QTreeWidget *tree) : window_(window), tree_(tree) {
        qApp->installEventFilter(this);
        timeout_.setSingleShot(true);
        connect(&timeout_, &QTimer::timeout, this, [this] { stop(); });
    }
    ~BookmarkTreeFocusRestore() override {
        if (qApp)
            qApp->removeEventFilter(this);
    }
    bool cancelled() const { return stopped_; }
    void arm(std::function<bool()> sameSelection) {
        sameSelection_ = std::move(sameSelection);
        armed_ = true;
        timeout_.start(250);
        restore();
        schedule();
    }

  protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (stopped_ || restoring_)
            return false;
        if (!window_ || !tree_) {
            stop();
            return false;
        }
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::KeyPress:
        case QEvent::Shortcut:
        case QEvent::Wheel:
        case QEvent::TouchBegin:
        case QEvent::TabletPress:
            // The initiating click/activation is already being delivered when
            // this scoped observer starts. Any subsequent input belongs to the
            // user, including interaction with the modal progress dialog.
            stop();
            break;
        case QEvent::ApplicationStateChange:
            if (QGuiApplication::applicationState() != Qt::ApplicationActive)
                stop();
            break;
        case QEvent::WindowActivate:
            if (armed_) {
                const auto *active = QApplication::activeWindow();
                if (active && active != window_.data())
                    stop();
                else if (object == window_.data())
                    schedule();
            }
            break;
        case QEvent::FocusIn:
            if (armed_) {
                auto *widget = qobject_cast<QWidget *>(object);
                if (!widget || widget == tree_.data() || tree_->isAncestorOf(widget))
                    break;
                if (widget != window_.data() && !window_->isAncestorOf(widget)) {
                    stop();
                    break;
                }
                const auto reason = static_cast<QFocusEvent *>(event)->reason();
                if (reason != Qt::ActiveWindowFocusReason && reason != Qt::OtherFocusReason)
                    stop();
                else if (QApplication::activeWindow() == window_.data())
                    schedule();
            }
            break;
        default:
            break;
        }
        return false; // Never consume, redirect or synthesize a user event.
    }

  private:
    void stop() {
        if (stopped_) return;
        stopped_ = true;
        timeout_.stop();
        if (qApp) qApp->removeEventFilter(this);
        // During navigation the caller owns this object; the modal wait may
        // process a cancellation, but only the final armed state self-deletes.
        if (armed_) deleteLater();
    }
    void schedule() {
        if (stopped_ || queued_) return;
        queued_ = true;
        QTimer::singleShot(0, this, [this] { queued_ = false; restore(); });
    }
    void restore() {
        if (stopped_ || !armed_) return;
        if (!window_ || !tree_ || tree_->window() != window_.data() || !tree_->isVisible() || !tree_->isEnabled() ||
            !sameSelection_() || QGuiApplication::applicationState() != Qt::ApplicationActive) {
            stop();
            return;
        }
        QWidget *active = QApplication::activeWindow();
        if (active && active != window_.data()) {
            stop();
            return;
        }
        QScopedValueRollback<bool> restoring(restoring_, true);
        // Qt can leave no active QWidget after hiding its own modal progress
        // dialog. This workbench was active at the explicit tree click. Only
        // restore it while our application is still active and no competing
        // window owns activation; never raise a different or inactive app.
        if (!active && !activationRequested_) {
            activationRequested_ = true;
            window_->activateWindow();
        }
        if (!tree_->hasFocus())
            tree_->setFocus(Qt::OtherFocusReason);
    }
    QPointer<QWidget> window_;
    QPointer<QTreeWidget> tree_;
    QTimer timeout_;
    std::function<bool()> sameSelection_;
    bool stopped_ = false, armed_ = false, queued_ = false, restoring_ = false, activationRequested_ = false;
};
} // namespace
void MainWindow::activateTreeBookmark(QTreeWidgetItem *item) {
    if (!item || !item->isSelected() || tree_->currentItem() != item)
        return;
    const QString key = item->data(0, Qt::UserRole).toString();
    if (!key.startsWith("mark:"))
        return;
    const quint64 seq = key.mid(5).toULongLong();
    const qint64 ns = markerTimes_.value(seq, -1);
    if (!seq || ns < 0)
        return;
    const bool replay = hub_->replayMode();
    const std::weak_ptr<const EventHub::ReplayArchive> archive = hub_->replayArchive();
    const QString file = markSession_;
    const quint64 before = sceneGeneration_;
    const int treeX=tree_->horizontalScrollBar()->value(), treeY=tree_->verticalScrollBar()->value();
    const auto navigate = [&] {
        const auto result=goMarker(seq);
        // Revealing a hidden source can rebuild the Explorer. A successful
        // same-marker navigation must not shift the row beneath the second
        // physical click of a double-click. Do not change ordinary tree
        // refreshes, cancellations, stale sources or failed navigation.
        const auto *current=tree_->currentItem();
        if ((result==MarkerLocation::Cached||result==MarkerLocation::Sought) &&
                sceneGeneration_==before+(result==MarkerLocation::Sought?1:0) &&
                hub_->replayMode()==replay && (!replay||(archive.lock()&&archive.lock()==hub_->replayArchive())) &&
                markSession_==file && selected_==seq && !selectedUnavailable_ && markerTimes_.value(seq,-1)==ns &&
                current && current->isSelected() && current->data(0,Qt::UserRole).toString()==key) {
            auto *horizontal=tree_->horizontalScrollBar();auto *vertical=tree_->verticalScrollBar();
            horizontal->setValue(qBound(horizontal->minimum(),treeX,horizontal->maximum()));
            vertical->setValue(qBound(vertical->minimum(),treeY,vertical->maximum()));
        }
        return result;
    };
    // Preserve normal navigation even when it was not initiated with keyboard
    // focus in the Explorer; that route must not request focus restoration.
    if (!deviceFirst_ || !tree_->hasFocus() || QApplication::activeWindow() != this ||
        QGuiApplication::applicationState() != Qt::ApplicationActive) {
        navigate();
        return;
    }
    auto guard = std::make_unique<BookmarkTreeFocusRestore>(this, tree_);
    const auto result = navigate();
    if ((result != MarkerLocation::Cached && result != MarkerLocation::Sought) || guard->cancelled())
        return;
    const quint64 expectedScene = before + (result == MarkerLocation::Sought ? 1 : 0);
    const auto same = [this, key, seq, ns, replay, archive, file, expectedScene] {
        if (sceneGeneration_ != expectedScene || hub_->replayMode() != replay || selectedUnavailable_ ||
            selected_ != seq || markerTimes_.value(seq, -1) != ns || markSession_ != file)
            return false;
        if (replay && (!archive.lock() || archive.lock() != hub_->replayArchive()))
            return false;
        const auto *current = tree_->currentItem();
        if (!current || !current->isSelected() || current->data(0, Qt::UserRole).toString() != key)
            return false;
        return std::any_of(bookmarks_.cbegin(), bookmarks_.cend(), [&](const Bookmark &mark) {
            return mark.seq == seq && mark.monoNs == ns && bookmarkActive(mark);
        });
    };
    if (!same())
        return;
    auto *pending = guard.release();
    pending->setParent(tree_);
    pending->arm(same);
}
void MainWindow::buildTree() {
    updateTree();
    // Native double-click and keyboard activation as well as the existing
    // single-click route. Resolving the same marker twice is idempotent.
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
        const auto key = item->data(0, Qt::UserRole).toString();
        if(key==QStringLiteral("review:bookmarks") && item->isSelected()) {
            showBookmarkSourceReview();
            return;
        }
        if (key.startsWith("mark:")) {
            if (deviceFirst_)
                activateTreeBookmark(item);
            else
                goMarker(key.mid(5).toULongLong());
        }
    });
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int) {
        const QString act = item->data(0, Qt::UserRole).toString();
        if (deviceFirst_) {
            // Ctrl+click may emit itemClicked when it deselects the row; that is not activation.
            if (!item->isSelected())
                return;
            if (act == "add-device")
                chooseWorkspaceDevice();
            else if (act == "add-view") chooseWorkspaceView();
            else if (act.startsWith("device:")) showWorkspaceDevice(act.mid(7));
            else if (act.startsWith("endpoint:")) {
                if (const auto ep = registry_.endpoint(act.mid(9))) showWorkspaceDevice(ep->deviceId);
            } else if (act == "dbc:CAN0" || act == "dbc:CAN1") {
                showDbcBrowser();
                dbcBrowser_->setChannel(act.mid(4));
            } else if (act.startsWith("view:")) showWorkspaceView(act.mid(5));
            else if (act.startsWith("custom:")) applyNamedWorkspace(act.mid(7));
            else if (act == "review:bookmarks")
                showBookmarkSourceReview();
            else if (act.startsWith("mark:"))
                activateTreeBookmark(item);
            else if (act=="record:linked"&&!referencedRecordPath_.isEmpty()) {
                // A failed verification leaves replay locked but without a valid archive.
                // Same path is not evidence that it is already open in that state.
                if(hub_->replayMode()&&hub_->replayArchive()&&sameLocalFile(recordPath_,referencedRecordPath_))return;
                QString error;
                if(!openReplayWithView(referencedRecordPath_,&error,ReplayOpenView::PreserveWorkspace))QMessageBox::warning(this,QStringLiteral("无法打开关联记录"),error);
            }
            return;
        }
        if (act == "review:bookmarks") {
            showBookmarkSourceReview();
            return;
        }
        if (act == "trace")
            showTrace();
        else if (act == "tx")
            showTx();
        else if (act == "scope")
            showScope();
        else if (act == "dbc")
            showDbcBrowser();
        else if (act == "dbc:CAN0" || act == "dbc:CAN1") {
            showDbcBrowser();
            dbcBrowser_->setChannel(act.mid(4));
        } else if (act == "sessions")
            showSessions();
        else if (act == "stats")
            showStats();
        else if (act.startsWith("custom:"))
            applyNamedWorkspace(act.mid(7));
        else if (act == "can0") {
            showTrace();
            trace_->setChannelFilter("CAN0");
        } else if (act == "can1") {
            showTrace();
            trace_->setChannelFilter("CAN1");
        } else if (act == "console") {
            consoleDock_->show();
            consoleDock_->raise();
        } else if (act == "log") {
            logDock_->show();
            logDock_->raise();
        } else if (act == "uart") {
            uartDock_->show();
            uartDock_->raise();
        } else if (act == "daily" || act == "fault" || act == "dual" || act == "signal" ||
                   act == "measurement")
            setWorkspace(act);
        else if (act.startsWith("dock:")) {
            auto *d = findChild<QDockWidget *>(act.mid(5));
            if (d) {
                d->show();
                d->raise();
            }
        } else if (act.startsWith("mark:"))
            goMarker(act.mid(5).toULongLong());
        else if (act.startsWith("session:")) {
            QString error;
            if (!openReplayAt(act.mid(8), &error))
                QMessageBox::warning(this, QStringLiteral("无法回放"), error);
        }
    });
}
void MainWindow::updateTree() {
    if (deviceFirst_) {
        updateWorkspaceTree();
        QVector<CanRxFilter> subscriptions;
        for(const auto &v:workspaceViews_) if(v.terminal) {
            CanRxFilter filter;
            if(v.terminal->passiveLogSubscription(&filter)&&!subscriptions.contains(filter))subscriptions.append(filter);
        }
        if(timeline_)timeline_->setLogSubscriptions(subscriptions);
        return;
    }
    if (!tree_)
        return;
    const bool firstBuild = tree_->topLevelItemCount() == 0;
    const QString selectedKey =
        tree_->currentItem() ? tree_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    QSet<QString> collapsed;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if ((*it)->childCount() && !(*it)->isExpanded())
            collapsed.insert((*it)->data(0, Qt::UserRole).toString());
    tree_->clear();
    auto item = [this](QTreeWidgetItem *parent, const QString &label, const QString &key = QString()) {
        auto *x = parent ? new QTreeWidgetItem(parent, QStringList{label})
                         : new QTreeWidgetItem(tree_, QStringList{label});
        x->setData(0, Qt::UserRole, key);
        QString glyph = "trace";
        theme::Tone tone = theme::Tone::Neutral;
        if (!parent || key.startsWith("group:")) {
            glyph = !parent ? "project" : "layout";
            tone = theme::Tone::Muted;
            QFont groupFont = x->font(0);
            groupFont.setBold(true);
            x->setFont(0, groupFont);
        } else if (key == "can0" || key == "can1") {
            glyph = "connect";
            tone = hub_->isMockRunning() ? theme::Tone::Success : theme::Tone::Muted;
        } else if (key == "uart")
            glyph = "serial";
        else if (key == "log" || key.startsWith("dock:log"))
            glyph = "log";
        else if (key == "console" || key.startsWith("dock:console"))
            glyph = "terminal";
        else if (key == "tx") {
            glyph = "send";
            tone = theme::Tone::Warning;
        } else if (key == "scope")
            glyph = "scope";
        else if (key == "dbc" || key.startsWith("dbc:"))
            glyph = "database";
        else if (key == "stats")
            glyph = "stats";
        else if (key == "dock:healthDock")
            glyph = "health";
        else if (key == "sessions" || key.startsWith("session:"))
            glyph = "session";
        else if (key.startsWith("mark:") || key == "dock:faultTriggerDock")
            glyph = "bookmark";
        else if (key.startsWith("custom:") || key == "daily" || key == "fault" || key == "dual" ||
                 key == "signal" || key == "measurement")
            glyph = "layout";
        else if (key == "dock:serialRxDock" || key == "dock:canDeviceDock") {
            glyph = key == "dock:canDeviceDock" ? "connect" : "serial";
            tone = theme::Tone::Primary;
        } else if (key == "dock:watchDock")
            glyph = "watch";
        else if (key.isEmpty()) {
            glyph = "session";
            tone = theme::Tone::Muted;
        }
        x->setIcon(0, theme::icon(glyph, tone));
        x->setToolTip(0, label);
        return x;
    };
    auto *project = item(nullptr,
                         projectPath_.isEmpty() ? QStringLiteral("RadarBench")
                                                : QFileInfo(projectPath_).completeBaseName(),
                         "group:project");
    QFont f = project->font(0);
    f.setBold(true);
    project->setFont(0, f);
    auto *devices = item(project, QStringLiteral("设备与数据源"), "group:devices");
    auto *can = item(devices, QStringLiteral("CAN 接口 · Mock / ZLG"), "group:can");
    item(can, QStringLiteral("CAN0 · Mock"), "can0");
    item(can, QStringLiteral("CAN1 · Mock"), "can1");
    if (canDeviceDock_)
        item(can, QStringLiteral("配置 ZLG 200U"), "dock:canDeviceDock");
    item(devices, QStringLiteral("COM7 · UART mock"), "uart");
#ifdef RADARDESK_HAVE_SERIALPORT
    if (serialPanel_)
        for (const auto &source : serialPanel_->activeSources())
            item(devices, QStringLiteral("REAL RX · ") + source, "dock:serialRxDock");
#endif
    auto *db = item(project, QStringLiteral("DBC 数据库"), "group:dbc");
    for (const auto &channel : {QStringLiteral("CAN0"), QStringLiteral("CAN1")}) {
        const auto configured = tx_->configuredDbcPath(channel);
        const auto problem = tx_->dbcLoadError(channel);
        const auto *loaded = tx_->databaseForChannel(channel);
        const auto name = configured.isEmpty() ? QString() : QFileInfo(configured).fileName();
        const auto label = !problem.isEmpty() ? QStringLiteral("映射加载失败") +
                                  (name.isEmpty() ? QString() : QStringLiteral(" · ") + name)
                         : !name.isEmpty() ? name
                         : loaded ? QStringLiteral("Demo_Radar（合成）") : QStringLiteral("未映射");
        auto *mapping = item(db, channel + QStringLiteral(" · ") + label, QStringLiteral("dbc:") + channel);
        if (!problem.isEmpty()) {
            const auto detail = configured + QStringLiteral("\n") + problem;
            mapping->setToolTip(0, QStringLiteral("<qt>") +
                detail.toHtmlEscaped().replace('\n', QStringLiteral("<br/>")) + QStringLiteral("</qt>"));
        }
    }
    auto *views = item(project, QStringLiteral("分析与调试"), "group:views");
    item(views, QStringLiteral("报文 Trace"), "trace");
    item(views, QStringLiteral("CAN TX · 发送计划"), "tx");
    item(views, QStringLiteral("信号趋势"), "scope");
    item(views, QStringLiteral("DBC 信号字典"), "dbc");
    item(views, QStringLiteral("测量统计"), "stats");
    item(views, QStringLiteral("会话记录 / 回放"), "sessions");
    item(views, QStringLiteral("被动故障书签"), "dock:faultTriggerDock");
    auto terminalLabel = [](QDockWidget *d, const QString &kind) {
        auto *t = qobject_cast<TerminalPanel *>(d->widget());
        if (!t)
            return kind;
        const auto c = t->config();
        const auto channel = c.value("channel").toString();
        const auto rx = c.value("rx").toString(), tx = c.value("tx").toString();
        QString content = kind + " · " + channel;
        if (!rx.isEmpty())
            content += " / " + rx;
        if (!tx.isEmpty())
            content += "→" + tx;
        return content;
    };
    auto *ci = item(views, terminalLabel(consoleDock_, QStringLiteral("Console")), "console");
    ci->setToolTip(0, ci->text(0));
    auto *li = item(views, terminalLabel(logDock_, QStringLiteral("Log RX")), "log");
    li->setToolTip(0, li->text(0));
    auto *ui = item(views, terminalLabel(uartDock_, QStringLiteral("UART")), "uart");
    ui->setToolTip(0, ui->text(0));
    item(views, QStringLiteral("健康状态"), "dock:healthDock");
    item(views, QStringLiteral("信号 Watch"), "dock:watchDock");
    if (serialDock_)
        item(views, QStringLiteral("真实串口 RX/TX"), "dock:serialRxDock");
    if (canDeviceDock_)
        item(views, QStringLiteral("ZLG 200U 真实 CAN"), "dock:canDeviceDock");
    for (auto *d : extraDocks_)
        item(views, d->windowTitle(), "dock:" + d->objectName());
    auto *ws = item(project, QStringLiteral("工作区模板"), "group:layouts");
    item(ws, QStringLiteral("日常联合调试"), "daily");
    item(ws, QStringLiteral("故障排查"), "fault");
    item(ws, QStringLiteral("双雷达对照"), "dual");
    item(ws, QStringLiteral("信号诊断"), "signal");
    item(ws, QStringLiteral("测量统计"), "measurement");
    for (const auto &name : namedWorkspaces())
        item(ws, name, "custom:" + name);
    auto *session = item(project, QStringLiteral("会话 / 书签"), "group:session");
    if (!recordPath_.isEmpty())
        item(session,
             QFileInfo(recordPath_).fileName() + (hub_->recording()    ? QStringLiteral(" · 录制中")
                                                  : hub_->replayMode() ? QStringLiteral(" · 回放")
                                                                       : QStringLiteral(" · 最近文件")));
    else
        item(session, QStringLiteral("当前未写入文件"));
    if (hasBookmarkSourceReview())
        item(session, QStringLiteral("待核对书签 · 查看来源…"), "review:bookmarks");
    for (auto m : markers_) {
        auto *row =
            item(session,
                 QStringLiteral("◇ #%1 · %2").arg(m).arg(markerLabels_.value(m, QStringLiteral("手动书签"))),
                 "mark:" + QString::number(m));
        row->setToolTip(0, row->text(0));
    }
    // Stored projects may refer to prior files. They are never opened/stat'ed on
    // load; selecting a reference is an explicit user action.
    QMap<QString, int> archives;
    if (!referencedRecordPath_.isEmpty() && referencedRecordPath_ != recordPath_)
        archives[referencedRecordPath_] = 0;
    for (const auto &mark : bookmarks_)
        if (!mark.file.isEmpty() && (!hub_->replayMode() || mark.file != recordPath_))
            ++archives[mark.file];
    if (!archives.isEmpty()) {
        auto *saved = item(session, QStringLiteral("关联记录（点击打开）"));
        int count = 0;
        for (auto it = archives.cbegin(); it != archives.cend() && count < 32; ++it, ++count) {
            auto *row = item(
                saved, QStringLiteral("%1 · %2 书签").arg(QFileInfo(it.key()).fileName()).arg(it.value()),
                "session:" + it.key());
            row->setToolTip(0, it.key());
        }
    }
    treeMockMode_ = -1;
    tree_->expandAll();
    for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
        auto *node = *it;
        const auto key = node->data(0, Qt::UserRole).toString();
        if (node->childCount() &&
            (collapsed.contains(key) || (firstBuild && (key == "group:views" || key == "group:layouts"))))
            node->setExpanded(false);
        if (!selectedKey.isEmpty() && key == selectedKey)
            tree_->setCurrentItem(node);
    }
    filterTree(projectSearch_ ? projectSearch_->text() : QString());
    updateWorkspaceHeader();
    QVector<CanRxFilter> subscriptions;
    for (auto *panel : findChildren<TerminalPanel *>()) {
        CanRxFilter filter;
        if (panel->passiveLogSubscription(&filter) && !subscriptions.contains(filter))
            subscriptions.append(filter);
    }
    if (timeline_)
        timeline_->setLogSubscriptions(subscriptions);
}
void MainWindow::filterTree(const QString &text) {
    if (!tree_)
        return;
    const QString query = text.trimmed();
    std::function<bool(QTreeWidgetItem *, bool)> walk = [&](QTreeWidgetItem *node, bool ancestor) {
        const bool self = ancestor || query.isEmpty() || node->text(0).contains(query, Qt::CaseInsensitive) ||
                          node->data(0, Qt::AccessibleTextRole).toString().contains(query, Qt::CaseInsensitive);
        bool any = self;
        for (int i = 0; i < node->childCount(); ++i)
            any = walk(node->child(i), self) || any;
        node->setHidden(!any);
        if (!query.isEmpty() && any && node->childCount())
            node->setExpanded(true);
        return any;
    };
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        walk(tree_->topLevelItem(i), false);
}
void MainWindow::showTrace() {
    if (deviceFirst_) { ensureWorkspaceView(ViewKind::Trace); return; }
    tabs_->setCurrentWidget(trace_);
}
void MainWindow::showTx() {
    if (deviceFirst_) { ensureWorkspaceView(ViewKind::Tx); return; }
    tabs_->setCurrentWidget(txPage_);
}
void MainWindow::showScope() {
    if (deviceFirst_) { ensureWorkspaceView(ViewKind::Scope); return; }
    tabs_->setCurrentWidget(scope_);
}
void MainWindow::showDbcBrowser() {
    if (deviceFirst_) { ensureWorkspaceView(ViewKind::Dbc); return; }
    tabs_->setCurrentWidget(dbcBrowser_);
}
void MainWindow::showSessions() {
    if (deviceFirst_) { ensureWorkspaceView(ViewKind::Sessions); sessions_->refresh(); return; }
    tabs_->setCurrentWidget(sessions_);
    sessions_->refresh();
}
void MainWindow::showCanDevice() {
    if (deviceFirst_) {
        for (const auto &d : registry_.devices())
            if (d.kind == DeviceKind::Zlg200U) { showWorkspaceDevice(d.id); return; }
        statusBar()->showMessage(QStringLiteral("请先添加 ZLG 设备"), 3000);
        return;
    }
    if (!canDeviceDock_)
        return;
    canDeviceDock_->show();
    canDeviceDock_->raise();
    resizeDocks({canDeviceDock_}, {qMin(480, qMax(385, width() / 3))}, Qt::Horizontal);
    syncActivityRail();
}
void MainWindow::showStats() {
    if (deviceFirst_) { ensureWorkspaceView(ViewKind::Statistics); return; }
    tabs_->setCurrentWidget(stats_);
}
void MainWindow::arrangeTerminals(bool tabbed) {
    showTrace();
    const QList<QDockWidget *> docks{consoleDock_, logDock_, uartDock_};
    for (auto *d : docks)
        removeDockWidget(d);
    for (auto *d : docks) {
        addDockWidget(Qt::BottomDockWidgetArea, d);
        d->show();
    }
    if (tabbed) {
        tabifyDockWidget(consoleDock_, logDock_);
        tabifyDockWidget(logDock_, uartDock_);
        logDock_->raise();
    } else {
        splitDockWidget(consoleDock_, logDock_, Qt::Horizontal);
        splitDockWidget(logDock_, uartDock_, Qt::Horizontal);
        resizeDocks(docks, {335, 365, 300}, Qt::Horizontal);
    }
    const int h = height() < 860 ? (tabbed ? 215 : 185) : (tabbed ? 330 : 285);
    resizeDocks(docks, {h, h, h}, Qt::Vertical);
    statusBar()->showMessage(tabbed ? QStringLiteral("终端页签布局 · 三个独立接收器持续工作")
                                    : QStringLiteral("终端三列布局 · 三个独立接收器持续工作"),
                             4000);
}
QString MainWindow::currentPrimaryView() const {
    if (deviceFirst_) return workspaceLastView_;
    auto *widget = tabs_->currentWidget();
    return widget == txPage_       ? "tx"
           : widget == scope_      ? "scope"
           : widget == dbcBrowser_ ? "dbc"
           : widget == sessions_   ? "sessions"
           : widget == stats_      ? "stats"
                                   : "trace";
}
void MainWindow::setPrimaryView(const QString &view) {
    if (deviceFirst_) { if (registry_.view(view)) showWorkspaceView(view); return; }
    if (view == "tx")
        showTx();
    else if (view == "scope")
        showScope();
    else if (view == "dbc")
        showDbcBrowser();
    else if (view == "sessions")
        showSessions();
    else if (view == "stats")
        showStats();
    else
        showTrace();
}
QStringList MainWindow::namedWorkspaces() const {
    return namedLayouts_.keys();
}
void MainWindow::refreshWorkspaceList() {
    if (!workspaceCombo_)
        return;
    QSignalBlocker block(workspaceCombo_);
    workspaceCombo_->clear();
    if (deviceFirst_) workspaceCombo_->addItem(QStringLiteral("自定义工作区"), "device");
    else {
    workspaceCombo_->addItem(QStringLiteral("日常联合调试"), "daily");
    workspaceCombo_->addItem(QStringLiteral("故障排查"), "fault");
    workspaceCombo_->addItem(QStringLiteral("双雷达对照"), "dual");
    workspaceCombo_->addItem(QStringLiteral("信号诊断"), "signal");
    workspaceCombo_->addItem(QStringLiteral("测量统计"), "measurement");
    }
    if (!namedLayouts_.isEmpty())
        workspaceCombo_->insertSeparator(workspaceCombo_->count());
    for (const auto &name : namedWorkspaces())
        workspaceCombo_->addItem(theme::icon("layout"), name, "custom:" + name);
    workspaceCombo_->setCurrentIndex(qMax(0, workspaceCombo_->findData(workspaceName_)));
    if(deviceFirst_){
        if(desktopStrip_)desktopStrip_->setLayouts(namedWorkspaces(),workspaceName_.startsWith("custom:")?workspaceName_.mid(7):QString());
        workspaceCombo_->setToolTip(QStringLiteral("当前命名布局：%1").arg(workspaceCombo_->currentText()));
        workspaceCombo_->setAccessibleName(QStringLiteral("当前及可用命名布局：%1").arg(workspaceCombo_->currentText()));
        if(auto *button=findChild<QToolButton*>("workspaceLayoutMenu"))button->setToolTip(QStringLiteral("布局操作 · 当前：%1 · 平铺、层叠、保存、恢复").arg(workspaceCombo_->currentText()));
    }
}
bool MainWindow::saveNamedWorkspace(const QString &requested, bool replace) {
    const auto name = requested.trimmed();
    if (name.isEmpty() || name.size() > 40 || name.contains(QChar(0)) ||
        (!replace && namedLayouts_.contains(name)) ||
        (!namedLayouts_.contains(name) && namedLayouts_.size() >= 8))
        return false;
    const auto bytes = deviceFirst_ ? workspaceDockState() :
        (workspaceFocus_ && !layoutBeforeTx_.isEmpty() ? layoutBeforeTx_ : saveState(2));
    if (bytes.isEmpty() || bytes.size() > 65536)
        return false;
    auto entry=QJsonObject{{"layout", QString::fromLatin1(bytes.toBase64())},
                                      {"view", currentPrimaryView()},
                                      {"timeline", timelineAction_ && timelineAction_->isChecked()}};
    if(deviceFirst_){
        entry["presentation"]=workspacePresentation();
        entry["topologyChanged"]=false;
    }
    namedLayouts_[name]=entry;
    workspaceName_ = "custom:" + name;
    refreshWorkspaceList();
    updateTree();
    statusBar()->showMessage(QStringLiteral("已保存项目内命名布局；不包含授权、过滤或设备状态"), 3500);
    return true;
}
bool MainWindow::applyNamedWorkspace(const QString &name) {
    if (!namedLayouts_.contains(name)) return false;
    const auto o=namedLayouts_.value(name).toObject();
    QByteArray saved;
    if (!decodeProjectState(o.value("layout"),65536,&saved,true)) return false;
    if(deviceFirst_){
        if(workspaceFocus_)toggleWorkspaceFocus();
        const auto presentation=o.value("presentation").toObject();
        QString error;
        if(!presentation.isEmpty()&&!validateWorkspacePresentation(presentation,registry_,true,&error)){
            statusBar()->showMessage(error,3500);return false;
        }
        const bool topologyMatches=!o.value("topologyChanged").toBool()&&
                  (presentation.isEmpty()||presentation.value("views").toObject().size()==registry_.views().size());
        if(topologyMatches){
            const auto before=saveState(2);const auto current=workspacePresentation();
            bool ok=false;
            {
                QScopedValueRollback<bool> guard(workspacePresentationChanging_,true);
                if(!presentation.isEmpty())prepareWorkspacePresentation(presentation);
                else setWorkspaceFreeLayout(false);
                ok=restoreState(saved,2);
                if(!ok){prepareWorkspacePresentation(current);restoreState(before,2);}
            }
            if(!ok){applyWorkspacePresentation(current);return false;}
        }
        if(!presentation.isEmpty())applyWorkspacePresentation(presentation);
        else if(topologyMatches){
            // Legacy snapshots only contain Qt dock state, not central tabs.
            if(timelineAction_)timelineAction_->setChecked(o.value("timeline").toBool());
            hideUnregisteredDocks();selectVisibleWorkspaceView(o.value("view").toString(),true);
        }
        workspaceName_="custom:"+name;
        ensureActivityRail();refreshWorkspaceList();updateTree();
        statusBar()->showMessage(topologyMatches?QStringLiteral("已恢复命名布局；来源、筛选及授权保持原状"):
                QStringLiteral("控件列表已变化；仅恢复仍存在控件的显示与位置，不继承旧停靠几何"),4000);
        return true;
    }
    const auto old=currentPrimaryView();
    showTrace();
    const auto before=saveState(2);
    if(!restoreState(saved,2)){restoreState(before,2);setPrimaryView(old);return false;}
    if(timelineAction_)timelineAction_->setChecked(o.value("timeline").toBool());
    workspaceName_="custom:"+name;
    ensureActivityRail();setPrimaryView(o.value("view").toString());refreshWorkspaceList();
    statusBar()->showMessage(QStringLiteral("已恢复命名布局：%1；数据/授权保持原状").arg(name),3500);
    return true;
}
void MainWindow::resetWorkspaceLayout() {
    if (deviceFirst_) {
        if(workspaceFocus_)toggleWorkspaceFocus();
        for (const auto &v : registry_.views()) showWorkspaceView(v.id);
        projectDock_->show();
        resizeDocks({projectDock_}, {240}, Qt::Horizontal);
        if(freeWorkspaceMode_&&freeCanvas_)tileWorkspaceControls();
        ensureActivityRail();
        statusBar()->showMessage(QStringLiteral("显示所有已添加控件；设备及授权不变"), 3000);
        return;
    }
    if (defaultLayout_.isEmpty())
        return;
    auto view = currentPrimaryView();
    showTrace();
    restoreState(defaultLayout_, 2);
    ensureActivityRail();
    if (timelineAction_)
        timelineAction_->setChecked(height() >= 860);
    setPrimaryView(view);
    statusBar()->showMessage(QStringLiteral("默认停靠布局已恢复；筛选、订阅、发送草稿不变"), 3500);
}
void MainWindow::updateFocus() {
    if (deviceFirst_) {
        if(!workspacePresentationChanging_&&!restoring_)selectVisibleWorkspaceView({},true);
        return;
    }
    const bool focusing = tabs_->currentWidget() != trace_;
    txFocus_ = tabs_->currentWidget() == txPage_;
    if (focusing && !workspaceFocus_) {
        layoutBeforeTx_ = saveState(2);
        hiddenForTx_.clear();
        QVector<QDockWidget *> bottom = {consoleDock_, logDock_, uartDock_};
        bottom += extraDocks_;
        for (auto *d : bottom)
            if (d && !d->isHidden()) {
                hiddenForTx_.append(d);
                d->hide();
            }
        workspaceFocus_ = true;
    } else if (!focusing && workspaceFocus_) {
        workspaceFocus_ = false;
        for (auto *d : hiddenForTx_)
            if (d)
                d->show();
        hiddenForTx_.clear();
        layoutBeforeTx_.clear();
    }
    // Each primary tool has a useful companion; the user may still switch
    // right-hand dock tabs manually after entering it.
    if (!inspectorCollapsed_ && tabs_->currentWidget() == scope_) {
        watchDock_->show();
        watchDock_->raise();
    } else if (!inspectorCollapsed_ && tabs_->currentWidget() == stats_) {
        healthDock_->show();
        healthDock_->raise();
    } else if (!inspectorCollapsed_ && tabs_->currentWidget() == txPage_) {
        propertyDock_->show();
        propertyDock_->raise();
    }
    timeline_->setVisible(!workspaceFocus_ && timelineAction_ && timelineAction_->isChecked());
    if (replayBar_)
        replayBar_->setVisible(hub_->replayMode() && !txFocus_);
    syncActivityRail();
    updateInspector();
    updateTimeline();
    refreshState();
}
void MainWindow::setWorkspace(const QString &name) {
    if (name.startsWith("custom:")) {
        applyNamedWorkspace(name.mid(7));
        return;
    }
    if (deviceFirst_) { workspaceName_ = "device"; refreshWorkspaceList(); return; }
    workspaceName_ = name;
    const bool previousRestoring = restoring_;
    restoring_ = true;
    if (workspaceCombo_) {
        const int i = workspaceCombo_->findData(name);
        if (i >= 0)
            workspaceCombo_->setCurrentIndex(i);
    }
    restoring_ = previousRestoring;
    auto *log = qobject_cast<TerminalPanel *>(logDock_->widget());
    auto traceConfig = trace_->config();
    const auto filter = [&](const QString &ch, bool aggregate, const QString &id) {
        traceConfig["channel"] = ch;
        traceConfig["direction"] = QStringLiteral("全部");
        traceConfig["aggregate"] = aggregate;
        traceConfig["id"] = id;
        traceConfig["hex"] = "";
        traceConfig["idMode"] = 0;
        traceConfig["frameType"] = 0;
        traceConfig["idFormat"] = 0;
        traceConfig["changedOnly"] = false;
        traceConfig["follow"] = true;
        trace_->applyConfig(traceConfig);
    };
    if (name == "measurement") {
        showStats();
        healthDock_->show();
        healthDock_->raise();
    } else if (name == "signal") {
        showScope();
        watchDock_->show();
        watchDock_->raise();
    } else if (name == "fault") {
        showTrace();
        filter("CAN0", false, "0x100");
        logDock_->show();
        if (log) {
            auto c = log->config();
            c["filter"] = "WARN";
            log->applyConfig(c);
        }
    } else if (name == "dual") {
        showTrace();
        filter(QStringLiteral("全部"), true, "");
        if (log) {
            auto c = log->config();
            c["filter"] = "";
            log->applyConfig(c);
        }
    } else {
        showTrace();
        filter("CAN0", false, "");
        consoleDock_->show();
        logDock_->show();
        uartDock_->show();
        if (log) {
            auto c = log->config();
            c["filter"] = "";
            log->applyConfig(c);
        }
    }
    if (!inspectorCollapsed_ && name != "signal" && name != "measurement") {
        propertyDock_->show();
        propertyDock_->raise();
    }
    ensureActivityRail();
    statusBar()->showMessage(QStringLiteral("已应用工作区模板（显示配置）"), 3000);
}
void MainWindow::chooseEvent(quint64 seq) {
    syncEventSelection(seq, nullptr);
}
void MainWindow::syncEventSelection(quint64 seq, TerminalPanel *origin) {
    if (seq == 0 || selectingEvent_)
        return;
    QScopedValueRollback<bool> selectedGuard(selectingEvent_, true);
    const QString source = bookmarkViewFor(origin ? static_cast<QWidget *>(origin) : qobject_cast<QWidget *>(sender()));
    if (!source.isEmpty() || selected_ != seq)
        selectedEventView_ = source;
    selected_ = seq;
    selectedUnavailable_ = false;
    if (terminalEvidenceSeq_ != seq) {
        terminalEvidenceSeq_ = 0;
        terminalEvidence_.clear();
    }
    if (!timeline_->contains(seq)) {
        const auto es = hub_->snapshot();
        for (int i = 0; i < es.size(); ++i)
            if (es[i].seq == seq) {
                timeline_->setEvents(es.mid(qMax(0, i - 3500), 8000), selected_, markers_);
                break;
            }
    }
    // Shared selection is not a navigation command. Every Trace keeps its
    // local selection, filter, follow and aggregate/chronological mode.
    trace_->syncSharedCursor(seq);
    if (deviceFirst_) for (const auto &v : workspaceViews_) if (v.trace && v.trace != trace_) v.trace->syncSharedCursor(seq);
    if (scope_) {
        const auto all = hub_->snapshot();
        const auto hit =
            std::find_if(all.cbegin(), all.cend(), [seq](const RawEvent &e) { return e.seq == seq; });
        if (hit != all.cend())
            scope_->syncExternalEvent(hit->seq, hit->monoNs);
        else
            scope_->syncExternalEvent(0, -1);
    }
    // One read can contain several lines. Resolving the sequence back into
    // the originating list selects the last one and disrupts mouse selection.
    for (auto *panel : findChildren<TerminalPanel *>())
        if (panel != origin) panel->selectSeq(seq);
    updateInspector();
    updateTimeline();
    refreshState();
}
void MainWindow::updateInspector() {
    if (!inspector_)
        return;
    const auto &p = theme::tokens();
    // The inspector shares the user's chosen family and point size with the
    // workbench. An explicit 9pt HTML body used to override both indefinitely.
    if (inspector_->document()->defaultFont() != inspector_->font())
        inspector_->document()->setDefaultFont(inspector_->font());
    const QString body = QStringLiteral("<body style='color:%1'>").arg(p.text.name());
    auto head = [&p](const QString &s) {
        return QStringLiteral("<h3 style='color:%1;margin-top:5px;margin-bottom:6px'>%2</h3>")
            .arg(p.text.name(), html(s));
    };
    auto section = [&p](const QString &s) {
        return QStringLiteral("<p style='color:%1;font-weight:600;margin-top:11px;margin-bottom:4px'>%2</p>")
            .arg(p.secondary.name(), html(s));
    };
    auto field = [&p](const QString &k, const QString &v, bool mono = false) {
        return QStringLiteral("<p style='color:%1;margin-top:5px;margin-bottom:1px'>%2</p><p "
                              "style='margin-top:0;margin-bottom:3px;color:%3;%4'>%5</p>")
            .arg(p.muted.name(), html(k), p.text.name(),
                 mono ? QStringLiteral("font-family:monospace;") : QString(), html(v));
    };
    auto note = [&p](const QString &s, bool warning = true) {
        return QStringLiteral("<p style='background-color:%1;color:%2;padding:6px;margin-top:8px'>%3</p>")
            .arg(warning ? p.warningFill.name() : p.infoFill.name(),
                 warning ? p.warningText.name() : p.infoText.name(), html(s));
    };
    auto set = [&](QString txt) {
        txt += QStringLiteral("</body>");
        if (lastInspectorHtml_ != txt) {
            lastInspectorHtml_ = txt;
            inspector_->setHtml(txt);
        }
    };
    if (txFocus_) {
        TxInspectorFacts facts;
        facts.replay = hub_->replayMode();
        facts.physicalOccupied = hub_->externalCanActive() || (canDevicePanel_ && canDevicePanel_->isBusy());
        facts.physicalReceiving = hub_->externalCanActive() && canDevicePanel_ && canDevicePanel_->isReceiving();
        facts.activeBench = hub_->externalCanTxMode();
        facts.authorized = hub_->canStartCanTx() &&
                           (!facts.physicalOccupied || (canDevicePanel_ && canDevicePanel_->physicalTxReady()));
        facts.mockAllowed = hub_->mockAllowed();
        facts.mockRunning = hub_->isMockRunning();
        facts.binding = tx_->inspectorBinding();
        const auto info = describeTxInspector(facts);
        QString out = body + head(QStringLiteral("发送安全 · CAN TX"));
        out += note(info.session, info.mode != TxInspectorMode::Replay);
        out += field(QStringLiteral("物理 CAN"), info.physical);
        out += field(QStringLiteral("当前控件"), info.channel);
        out += note(info.operation, info.mode != TxInspectorMode::Replay);
        out += section(QStringLiteral("CHANNEL DATABASES"));
        for (const auto &channel : {QStringLiteral("CAN0"), QStringLiteral("CAN1")}) {
            const auto path = tx_->dbcPathForChannel(channel);
            const auto *db = tx_->databaseForChannel(channel);
            const auto problem = tx_->dbcLoadError(channel);
            const auto configured = tx_->configuredDbcPath(channel);
            out += field(channel, !problem.isEmpty() ? QStringLiteral("映射加载失败") +
                                    (configured.isEmpty() ? QString() : QStringLiteral(" · ") + QFileInfo(configured).fileName())
                                  : !db ? QStringLiteral("未映射 DBC")
                                  : !path.isEmpty() ? QFileInfo(path).fileName()
                                                   : QStringLiteral("内置合成数据库"));
        }
        out += section(QStringLiteral("发送前核对"));
        out += QStringLiteral("<p>① 通道、ID 与帧格式</p><p>② 实际长度、DLC、BRS</p><p>③ DBC 工程量及 HEX</p>"
                              "<p>④ 核对工作模式、来源及绑定通道</p>");
        out += note(QStringLiteral("未知 CRC / E2E / 计数器不计算。加载工程不会发送。"));
        set(out);
        return;
    }
    const auto all = hub_->snapshot();
    const auto it =
        std::find_if(all.cbegin(), all.cend(), [this](const RawEvent &e) { return e.seq == selected_; });
    if (selectedUnavailable_ || it == all.cend()) {
        QString out = body + head(selected_ ? QStringLiteral("事件 #%1 · 不在当前历史").arg(selected_)
                                            : QStringLiteral("检查器"));
        if (selected_) {
            out += note(
                QStringLiteral("精确原始事件已不在当前有界历史或当前回放位置。未选用邻近或同 ID 替代事件。"));
            out += field(QStringLiteral("定位方法"),
                         QStringLiteral("若已有绑定的原始记录，请打开匹配记录并通过书签定位。"));
            if (markerTimes_.contains(selected_))
                out += field(QStringLiteral("保存的书签时标"),
                             "T+" + fmtSeconds(markerTimes_.value(selected_)) + "s", true);
        } else {
            out += note(
                QStringLiteral("请选择 Trace、终端或时间轴中的实际事件；此处显示精确原始字节和 DBC 解码。"),
                false);
        }
        out += field(QStringLiteral("安全边界"),
                     QStringLiteral("ZLG 只听模式不能发送；正常模式下可手动发送。SDK 接受不代表总线 ACK。"));
        set(out);
        return;
    }
    const auto &e = *it;
    int nearbyEventCount = 0;
    for (const auto &a : all)
        if (a.seq != e.seq && qAbs(a.monoNs - e.monoNs) <= 100000000LL)
            ++nearbyEventCount;
    const auto kind = e.serial   ? QStringLiteral("UART")
                      : e.can.fd ? QStringLiteral("CAN FD")
                                 : QStringLiteral("Classic CAN");
    const auto fmt = e.serial ? kind : (kind + QStringLiteral(" / ") + (e.can.extended ? "EXT" : "STD"));
    QString out = body;
    out += QStringLiteral("<p style='background-color:%1;color:%2;padding:5px;font-weight:600'>%3 · %4</p>")
               .arg(e.tx ? p.warningFill.name() : p.infoFill.name(),
                    e.tx ? p.warningText.name() : p.infoText.name(), html(e.channel),
                    html(observation::direction(hub_, e.tx)));
    out += head(QStringLiteral("事件 #%1").arg(e.seq) +
                (e.serial ? QString() : QStringLiteral("  /  ") + formatId(e.can.id)));
    out +=
        field(observation::timeLabel(hub_) + QStringLiteral(" / 格式"),
              QStringLiteral("T+%1s（%2 ns） / %3").arg(fmtSeconds(e.monoNs)).arg(e.monoNs).arg(fmt), true);
    if (hub_->replayMode())
        out += note(observation::timeDetail(hub_) + QStringLiteral(" ") + observation::directionDetail(hub_),
                    false);
    if (!e.serial) {
        out += field(
            QStringLiteral("字节长度 / DLC 代码（换算） / BRS / ESI"),
            QStringLiteral("%1 B  /  %2  /  %3  /  %4")
                .arg(e.can.data.size())
                .arg(dlcForLen(e.can.data.size()))
                .arg(frame_evidence::brs(e.can), frame_evidence::esi(hub_, e.can, e.archivedEsiDeclared)),
            true);
        out += note(frame_evidence::dlcDescription() + QStringLiteral(" ") +
                        frame_evidence::flagsDetail(hub_, e.can, e.archivedEsiDeclared),
                    false);
    }
    if (terminalEvidenceSeq_ == e.seq && !terminalEvidence_.isEmpty())
        out += field(QStringLiteral("终端行 · 原始分片"), terminalEvidence_);
    if (nearbyAnchorSeq_)
        for (const auto &anchor : all)
            if (anchor.seq == nearbyAnchorSeq_ && anchor.seq != e.seq) {
                const auto delta = e.monoNs - anchor.monoNs;
                out += note(QStringLiteral("曾选锚点 #%1 · %2 Δ %3%4 ms（%5 ns；非同帧、非因果）")
                                .arg(anchor.seq)
                                .arg(observation::timeLabel(hub_))
                                .arg(delta >= 0 ? "+" : "")
                                .arg(double(delta) / 1e6, 0, 'f', 3)
                                .arg(delta),
                            false);
                break;
            }
    out += section(QStringLiteral("原始数据 · RAW"));
    out += field(QStringLiteral("HEX"), hexBytes(payload(e)), true);
    out += field(QStringLiteral("文本片段"),
                 QString::fromUtf8(payload(e))
                     .replace('\r', QStringLiteral("\\r"))
                     .replace('\n', QStringLiteral("\\n")),
                 true);
    if (!e.serial) {
        const auto *db = tx_->databaseForChannel(e.channel);
        if (hub_->replayMode()) {
            const auto maps = hub_->replayArchive() ? readDbcStartMappings(hub_->replayConfig()) : DbcStartMappings{};
            const auto index = dbcStartChannel(e.channel);
            const auto start = index < 0 ? DbcStartFingerprint{} : maps[index];
            const auto current = index < 0 ? DbcStartFingerprint{} : dbcStartFingerprint(db);
            const auto comparison = compareDbcStart(start, current);
            out += note(dbcStartSummary(start, current) + QStringLiteral("；仅录制开始时的定义，非全程证明。回放解码使用当前映射。"),
                        comparison != DbcStartComparison::SameDefinition && comparison != DbcStartComparison::BothUnmapped);
        }
        if (const auto *m = db ? db->find(e.can.id, e.can.extended) : nullptr) {
            out += section(QStringLiteral("DBC 解码 · %1 / %2").arg(e.channel, m->name));
            QMap<QString, double> decoded;
            QMap<QString, qint64> rawDecoded;
            QString de;
            if (db->decode(*m, e.can.data, &decoded, &de, &rawDecoded)) {
                if (!m->sendable)
                    out += note(QStringLiteral("只读解码；不验证 CRC/E2E 等协议规则。") + m->issue);
                for (const auto &sig : m->fields) {
                    if (!decoded.contains(sig.name))
                        continue;
                    QString shown = QString::number(decoded.value(sig.name), 'g', 10);
                    if (!sig.choices.isEmpty() && sig.factor != 0) {
                        const auto k = rawDecoded.value(sig.name);
                        shown += QStringLiteral(" · ") + (sig.choices.contains(k)
                                                              ? sig.choices.value(k)
                                                              : QStringLiteral("未知枚举 (%1)").arg(k));
                    }
                    if (!sig.unit.isEmpty())
                        shown += " " + sig.unit;
                    out += field(sig.name, shown, true);
                }
            } else
                out += field(QStringLiteral("无法解码"), de);
        }
    }
    out += section(QStringLiteral("来源身份与时标 · SOURCE"));
    out += field(QStringLiteral("来源 / 源序号 / Epoch"),
                 e.sourceKey + QStringLiteral(" / ") + QString::number(e.sourceSeq) + QStringLiteral(" / ") +
                     QString::number(e.epoch),
                 true);
    const auto sourceContext = observation::sourceDetail(hub_);
    if (!sourceContext.isEmpty())
        out += note(sourceContext, false);
    if (observation::legacy(hub_))
        out += field(QStringLiteral("源端采集线程时标"),
                     QStringLiteral("原档未提供；兼容 CSV 的 capture_ns 借用记录时标 %1 ns").arg(e.monoNs),
                     true);
    else
        out +=
            field(QStringLiteral("采集线程主机时标"),
                  e.captureMonoNs >= 0
                      ? QStringLiteral("T+%1s（%2 ns）").arg(fmtSeconds(e.captureMonoNs)).arg(e.captureMonoNs)
                      : QStringLiteral("未提供"),
                  true);
    out += field(QStringLiteral("设备原始时标"),
                 e.deviceTimestampNs < 0
                     ? QStringLiteral("未提供")
                     : QString::number(e.deviceTimestampNs) + QStringLiteral(" ns（设备时基）"),
                 true);
    if (!e.note.isEmpty())
        out += field(QStringLiteral("事件备注"), e.note);
    out += field(QStringLiteral("±100ms 邻近事件数"), QString::number(nearbyEventCount));
    out += note(QStringLiteral("时间邻近不是因果，也不是硬件同步。设备时标待正式 SDK 适配验证。"));
    set(out);
}
void MainWindow::updateTimeline() {
    timeline_->select(selectedUnavailable_ ? 0 : selected_, markers_);
}
void MainWindow::refreshBatch(const QVector<rd::RawEvent> &events) {
    timeline_->appendEvents(events);
    if (selected_ == 0 && !events.isEmpty()) {
        selected_ = events.first().seq;
        updateInspector();
    }
    updateWatches(events);
}
void MainWindow::activateBookmarks() {
    // Two sessions can have the same bookmark count but different rows.
    workspaceTreeSignature_.clear();
    markers_.clear();
    markerTimes_.clear();
    markerLabels_.clear();
    const auto file = openingReplayPath_.isEmpty() ? recordPath_ : openingReplayPath_;
    QVector<Bookmark> active;
    for (const auto &mark : bookmarks_) {
        if (bookmarkActive(mark))
            active.append(mark);
    }
    std::sort(active.begin(), active.end(), [](const Bookmark &a, const Bookmark &b) {
        return a.monoNs == b.monoNs ? a.seq < b.seq : a.monoNs < b.monoNs;
    });
    for (const auto &mark : active) {
        if (markers_.contains(mark.seq))
            continue;
        markers_.append(mark.seq);
        markerTimes_[mark.seq] = mark.monoNs;
        markerLabels_[mark.seq] = mark.label;
    }
    markSession_ = hub_->replayMode() ? file : QString();
}
QAction *MainWindow::bookmarkRemovalAction(QMenu *menu, quint64 seq) {
    const auto scene = sceneGeneration_;
    const auto session = markSession_;
    const auto time = markerTimes_.value(seq, -1);
    auto *remove = menu->addAction(time < 0 ? QStringLiteral("删除当前书签")
                                            : QStringLiteral("删除书签 #%1").arg(seq));
    theme::decorate(remove, "trash", QStringLiteral("只移除书签，保留原始记录"), theme::Tone::Danger);
    remove->setEnabled(time >= 0 && openingReplayPath_.isEmpty());
    // A popup can remain open while replay changes or another event is selected.
    connect(remove, &QAction::triggered, this, [this, seq, scene, session, time] {
        if (scene == sceneGeneration_ && session == markSession_ && time == markerTimes_.value(seq, -1))
            removeCurrentBookmark(seq);
    });
    return remove;
}
void MainWindow::removeCurrentBookmark(quint64 seq) {
    if (!seq || !markerTimes_.contains(seq) || !openingReplayPath_.isEmpty()) return;
    const auto time = markerTimes_.value(seq);
    const auto removed = bookmarks_.removeIf([&](const Bookmark &mark) {
        const bool current = bookmarkActive(mark);
        return current && mark.seq == seq && mark.monoNs == time;
    });
    if (!removed) return;
    if (selectedUnavailable_ && selected_ == seq) {
        selectedUnavailable_ = false;
        selected_ = 0;
    }
    activateBookmarks();
    updateTree();
    updateTimeline();
    updateReplayControls();
    updateInspector();
    statusBar()->showMessage(QStringLiteral("已删除书签 #%1，原始记录已保留").arg(seq), 3000);
}
bool MainWindow::isBookmarkView(const QString &id) const {
    const auto p = registry_.view(id);
    if (!deviceFirst_ || !p || !workspaceViews_.contains(id)) return false;
    switch (p->kind) {
    case ViewKind::Trace: case ViewKind::Console: case ViewKind::Log: case ViewKind::Uart:
    case ViewKind::Scope: case ViewKind::Timeline: case ViewKind::Inspector:
        return true;
    default: return false; // never navigate to a device or sending tool from file-supplied metadata
    }
}
QString MainWindow::bookmarkViewFor(const QWidget *widget) const {
    if (!deviceFirst_ || !widget) return {};
    for (const auto &p : registry_.views()) {
        if (!isBookmarkView(p.id)) continue;
        const auto m = workspaceViews_.constFind(p.id);
        const QWidget *body = p.kind == ViewKind::Timeline ? static_cast<QWidget *>(timeline_) : m->pane;
        if (body && (widget == body || body->isAncestorOf(widget))) return p.id;
    }
    return {};
}
void MainWindow::forgetBookmarkView(const QString &id) {
    for (auto &mark : bookmarks_)
        if (mark.viewId == id) mark.viewRemoved = true;
    if (selectedEventView_ == id) selectedEventView_.clear();
}
bool MainWindow::addBookmark(quint64 seq, qint64 monoNs, const QString &label,
                             const QString &viewId, bool manual) {
    if (!seq || monoNs < 0)
        return false;
    QString file;
    if (hub_->replayMode())
        file = EventHub::replayFilePath(hub_->replayArchive());
    else if (recordScene_ == sceneGeneration_ && !liveRecordPath_.isEmpty() && seq >= recordStartSeq_ &&
             (hub_->recording() || (recordEndSeq_ >= recordStartSeq_ && seq <= recordEndSeq_)))
        file = liveRecordPath_;
    const auto normalizedLabel = label.left(128);
    for (auto &existing : bookmarks_) {
        if (existing.seq != seq || existing.monoNs != monoNs)
            continue;
        const bool same = bookmarkActive(existing);
        if (!same)
            continue;
        if (existing.label != normalizedLabel && !existing.label.contains(normalizedLabel))
            existing.label = (existing.label + QStringLiteral(" / ") + normalizedLabel).left(128);
        if (existing.file.isEmpty() && !file.isEmpty())
            existing.file = file;
        if (!file.isEmpty() && existing.fileSha256.isEmpty() && !hub_->replayMode())
            existing.fileSha256 = hub_->finishedRecordingSha256(file);
        // One marker per exact event. A fresh explicit manual mark can
        // retarget it; an overlapping passive subscription cannot steal it.
        if (!viewId.isEmpty() && (manual || (existing.viewId.isEmpty() && !existing.viewRemoved))) {
            existing.viewId = viewId;
            existing.viewRemoved = false;
        }
        activateBookmarks();
        updateTree();
        updateTimeline();
        return true;
    }
    if (bookmarks_.size() >= 500) {
        statusBar()->showMessage(QStringLiteral("书签上限 500；请保存/另建项目或删除书签"), 3500);
        return false;
    }
    const auto content = hub_->replayMode() ? EventHub::replayFileSha256(hub_->replayArchive())
                                            : hub_->finishedRecordingSha256(file);
    bookmarks_.append(Bookmark{seq, monoNs, file, normalizedLabel, hub_->replayMode() ? 0 : sceneGeneration_,
                               viewId, false, content});
    activateBookmarks();
    updateTree();
    updateTimeline();
    return true;
}
void MainWindow::mark() { markFrom(nullptr); }
void MainWindow::markFrom(const QWidget *widget) {
    if (selectedUnavailable_) {
        statusBar()->showMessage(QStringLiteral("当前书签原始事件未定位；不能对替代报文建书签。"), 3500);
        return;
    }
    const auto events = hub_->snapshot();
    if (!selected_ && !events.isEmpty())
        selected_ = events.last().seq;
    const auto it = std::find_if(events.cbegin(), events.cend(),
                                 [this](const RawEvent &e) { return e.seq == selected_; });
    if (it == events.cend()) {
        statusBar()->showMessage(QStringLiteral("所选原始事件已不在当前有界历史，不能建立准确书签。"), 3500);
        return;
    }
    QString id = bookmarkViewFor(widget);
    if (id.isEmpty() && deviceFirst_) {
        const QString active = workspaceCompactTarget();
        if (isBookmarkView(active) && workspaceViewVisible(active)) id = active;
        else if (isBookmarkView(selectedEventView_)) id = selectedEventView_;
    }
    if (addBookmark(it->seq, it->monoNs, QStringLiteral("手动书签"), id, true))
        statusBar()->showMessage(
            QStringLiteral("已添加事件书签 #%1（只有关联原始记录的书签跨会话可定位）").arg(it->seq), 4000);
}
void MainWindow::addAutoBookmark(const TriggerHit &hit) {
    if (!triggerPanel_ || !triggerPanel_->armed() || hub_->replayMode() || restoring_)
        return;
    if (addBookmark(hit.lastSeq, hit.lastMonoNs,
                    QStringLiteral("规则：%1 / %2").arg(hit.rule, hit.channel), observingEventView_)) {
        statusBar()->showMessage(QStringLiteral("被动规则命中 #%1：%2").arg(hit.lastSeq).arg(hit.rule), 3500);
        appendDiagnostic(
            QStringLiteral("被动书签 #%1 / %2 / %3").arg(hit.lastSeq).arg(hit.rule, hit.channel));
    }
}
void MainWindow::refreshState() {
    if (!startAction_ || (deviceFirst_ && !workspaceReady_))
        return;
    bool active = hub_->isMockRunning() || (canDevicePanel_ && canDevicePanel_->isBusy());
#ifdef RADARDESK_HAVE_SERIALPORT
    active = active || (serialPanel_ && serialPanel_->isOpen());
#endif
    const auto measurementText = active ? QStringLiteral("停止采集") : (deviceFirst_ ? QStringLiteral("采集设置") : QStringLiteral("开始 Mock"));
    if (startAction_->text() != measurementText) {
        startAction_->setText(measurementText);
        if (auto *toolbar = findChild<QToolBar *>("mainToolbar"))
            if (auto *b = qobject_cast<QToolButton *>(toolbar->widgetForAction(startAction_)))
                theme::setRole(b, active ? "danger" : "success");
        startAction_->setIcon(
            theme::icon(active ? "stop" : deviceFirst_ ? "connect" : "play", active ? theme::Tone::Danger : theme::Tone::Success));
    }
    const bool realGate = hub_->externalCanActive();
    const bool realReceiving = canDevicePanel_ && canDevicePanel_->isReceiving();
    const int mockMode = hub_->replayMode()      ? 2
                         : realGate              ? (realReceiving ? (hub_->externalCanTxMode() ? 5 : 4) : 3)
                         : hub_->isMockRunning() ? 1
                                                 : 0;
    if (tree_ && mockMode != treeMockMode_) {
        treeMockMode_ = mockMode;
        for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
            auto *now = *it;
            const auto key = now->data(0, Qt::UserRole).toString();
            if (key == "group:can") {
                now->setText(0, realGate             ? (hub_->externalCanTxMode() ? QStringLiteral("ZLG 200U · 正常模式") : QStringLiteral("ZLG 200U · 只听模式"))
                                : hub_->replayMode() ? QStringLiteral("CAN · 历史记录")
                                                     : QStringLiteral("CAN 接口 · Mock / ZLG"));
                now->setToolTip(0, now->text(0));
            }
            if (key == "can0" || key == "can1") {
                const auto ch = key == "can0" ? QStringLiteral("CAN0") : QStringLiteral("CAN1");
                const bool selectedReal = realGate && hub_->externalCanChannels().contains(ch);
                now->setIcon(0, theme::icon(mockMode == 2 ? "session" : "connect",
                                            (mockMode == 1 || (selectedReal && realReceiving))
                                                ? theme::Tone::Success
                                            : mockMode == 2 ? theme::Tone::Primary
                                            : selectedReal  ? theme::Tone::Warning
                                                            : theme::Tone::Muted));
                now->setText(0, ch + (mockMode == 2   ? QStringLiteral(" · 回放")
                                      : mockMode == 1 ? QStringLiteral(" · Mock")
                                      : selectedReal  ? (realReceiving ? (hub_->externalCanTxMode() ? QStringLiteral(" · ZLG 主动") : QStringLiteral(" · ZLG RX"))
                                                                       : QStringLiteral(" · RX占用"))
                                      : realGate      ? QStringLiteral(" · 未启用")
                                                      : QStringLiteral(" · 停止")));
                now->setToolTip(0, now->text(0));
            }
        }
    }
    startAction_->setEnabled(!acceptanceOnly_ && !hub_->replayMode() &&
                             (!deviceFirst_ || active || !registry_.devices().isEmpty()) &&
                             (!realGate || (canDevicePanel_ && canDevicePanel_->isBusy())));
    recordAction_->setEnabled(!acceptanceOnly_ && !hub_->replayMode() &&
                              (!realGate || realReceiving || hub_->recording()) && (!deviceFirst_ || active || hub_->recording()));
    replayAction_->setEnabled(!acceptanceOnly_ && !realGate);
    if (archiveSearchAction_) archiveSearchAction_->setEnabled(canSearchReplayArchive());
    recordAction_->setText(hub_->recording() ? QStringLiteral("停止记录") : QStringLiteral("记录"));
    replayAction_->setText(hub_->replayMode() ? QStringLiteral("退出回放") : QStringLiteral("回放"));
    bool uartArmed = false;
#ifdef RADARDESK_HAVE_SERIALPORT
    uartArmed = serialPanel_ && serialPanel_->anyTxAvailable();
#endif
    const auto hs = hub_->health();
    QString drops;
    QString health;
    if (hub_->replayMode()) {
        const auto declared = hub_->replaySourceSessionLosses();
        drops = replay_health::detail(hub_, declared) +
                (declared.archiveAvailable
                     ? QStringLiteral("\n当前回放历史裁剪（含定位重建）%1；当前待显示队列 %2。")
                           .arg(hs.historyEvicted)
                           .arg(hs.displayDepth)
                     : QStringLiteral("\n当前回放源失效，不能确认前缀覆盖。"));
        health = declared.archiveAvailable ? QStringLiteral("回放前缀 %1/%2")
                                                 .arg(hub_->replayCursorIndex())
                                                 .arg(hub_->replayArchiveEventCount())
                                           : QStringLiteral("回放源失效");
        if (declared.archiveAvailable && !hub_->replayCursorIndexConfirmed()) {
            health += QStringLiteral(" · 时标前缀未完整");
            drops += QStringLiteral("\n档案游标尚未确认到当前时标的完整边界；不否定已核验单帧的身份和时标。"
                                    "有界历史仍不代表此前全部帧均进入视图。");
        }
        if (replay_health::missing(declared) ||
            (hub_->replayCanMode().startsWith("physical-") && !declared.externalCan))
            health += QStringLiteral(" · 源端丢弃有未知项");
        else if (replay_health::nonzero(declared))
            health += QStringLiteral(" · 原档有声明丢弃");
    } else {
        drops = QStringLiteral("本机软件丢弃  入口 %1 / 显示 %2 / 记录 %3（非物理总线丢帧）")
                    .arg(hs.ingressDropped)
                    .arg(hs.displayDropped)
                    .arg(hs.recordDropped);
        health = QStringLiteral("事件 %1").arg(hs.accepted);
        if (hs.ingressDropped || hs.displayDropped || hs.recordDropped)
            health += QStringLiteral("   ·   ") + drops;
    }
    if (!deviceFirst_ || active || realGate || hub_->txArmed() || uartArmed) {
        if (storyRunning_) health += QStringLiteral("   ·   验收注入");
        else if (hub_->isMockRunning()) health += QStringLiteral("   ·   Mock 采集");
        const auto txStatus = workbenchTxSummary(hub_->canStartCanTx(), uartArmed, hub_->externalCanTxMode());
        if (!txStatus.isEmpty()) health += QStringLiteral("   ·   ") + txStatus;
    }
    healthLabel_->setText(health);
    if (healthLabel_->toolTip() != drops) healthLabel_->setToolTip(drops);
    timeLabel_->setToolTip(QStringLiteral("当前本机墙钟；不是原始记录或设备时标。"));
    const auto clock = QDateTime::currentDateTime().toString("HH:mm:ss");
    timeLabel_->setText(selectedUnavailable_ ? QStringLiteral("书签 #%1 未定位  |  %2").arg(selected_).arg(clock)
                        : selected_ ? QStringLiteral("选中 #%1  |  %2").arg(selected_).arg(clock) : clock);
    if (txFocus_ && !deviceFirst_)
        updateInspector(); // Managed TX refreshes after actual workspace bindings are applied.
    if (triggerPanel_)
        triggerPanel_->setReplayMode(hub_->replayMode());
    if(deviceFirst_){
        if(workspaceReplayWasActive_&&!hub_->replayMode()){
            // Retain only the explicit project record reference; do not
            // represent an exited replay as an active recording/session.
            recordPath_.clear();liveRecordPath_.clear();openingReplayPath_.clear();
            recordScene_=recordStartSeq_=recordEndSeq_=0;
        }
        workspaceReplayWasActive_=hub_->replayMode();
    }
    syncSessionUi();
    updateModeBanner();
    updateReplayControls();
    if (deviceFirst_) { refreshWorkspaceBindings(); updateTree(); }
}
void MainWindow::stopTx() {
#ifdef RADARDESK_HAVE_SERIALPORT
    if (serialPanel_)
        serialPanel_->stopAllSerialTx();
#endif
    tx_->stopAll();
    refreshState();
}
void MainWindow::syncSessionUi(const SessionInfo *validatedReplay) {
    if (!sessions_)
        return;
    const bool recording = hub_->recording();
    // The bounded writer may stop accepting while its final footer is still being written.
    // Reconcile once, only after the writer has joined; never hash the file on the UI thread.
    if (!recording && recordScene_ == sceneGeneration_ && !liveRecordPath_.isEmpty() &&
        appliedRecordingIdentity_.isEmpty()) {
        const auto digest = hub_->finishedRecordingSha256(liveRecordPath_);
        if (digest.size() == 32) {
            appliedRecordingIdentity_ = digest;
            recordEndSeq_ = hub_->health().lastRecordedSequence;
            for (auto &m : bookmarks_)
                if (m.fileSha256.isEmpty() && m.scene == recordScene_ && m.file == liveRecordPath_ &&
                    m.seq >= recordStartSeq_ && m.seq <= recordEndSeq_)
                    m.fileSha256 = digest;
        }
    }
    if (validatedReplay || sessionUiPath_ != recordPath_ || sessionUiRecording_ != recording) {
        sessionUiPath_ = recordPath_;
        sessionUiRecording_ = recording;
        if (validatedReplay)
            sessions_->setValidatedActiveSession(recordPath_, *validatedReplay);
        else
            sessions_->setActiveSession(recordPath_, recording);
    }
}
bool MainWindow::startRecordingAt(const QString &path, QString *error) {
    if (error)
        error->clear();
    if (hub_->externalCanActive() && (!canDevicePanel_ || !canDevicePanel_->isReceiving())) {
        if (error)
            *error = QStringLiteral("真实 CAN RX 尚未确认运行，或正在停止/故障占用");
        return false;
    }
    if (hub_->replayMode() || hub_->recording()) {
        if (error)
            *error = QStringLiteral("请先停止记录并退出回放");
        return false;
    }
    QString normalized, why;
    if (!SessionCatalog::validateNewTracePath(path, &normalized, &why)) {
        if (error)
            *error = why;
        return false;
    }
    if(deviceFirst_) {
        bool online=canDevicePanel_&&canDevicePanel_->isReceiving();
#ifdef RADARDESK_HAVE_SERIALPORT
        online=online||(serialPanel_&&serialPanel_->isOpen());
#endif
        if(!online){if(error)*error=QStringLiteral("请先明确连接已配置的真实设备，再开始正常工程记录");return false;}
    }
    const auto previous = recordPath_;
    recordPath_ = normalized;
    if (!hub_->startRecording(normalized, recordingMetadata(), error)) {
        recordPath_ = previous;
        syncSessionUi();
        return false;
    }
    const auto events = hub_->snapshot();
    appliedRecordingIdentity_.clear();
    liveRecordPath_ = normalized;
    recordScene_ = sceneGeneration_;
    recordStartSeq_ = events.isEmpty() ? 1 : events.last().seq + 1;
    recordEndSeq_ = 0;
    referencedRecordPath_ = normalized;
    activateBookmarks();
    updateTree();
    updateTimeline();
    refreshState();
    return true;
}
void MainWindow::stopRecording() {
    if (!hub_->recording())
        return;
    // stopRecording emits stateChanged after the writer is joined and the
    // footer has been written. A normal recording -> idle transition already
    // refreshes the catalog there. Force it only if the UI already showed idle.
    const bool alreadyIdle = !sessionUiRecording_ && sessionUiPath_ == recordPath_;
    hub_->stopRecording();
    syncSessionUi();
    updateTree();
    refreshState();
    if (sessions_ && alreadyIdle)
        sessions_->refresh();
}
void MainWindow::chooseRecord() {
    if (hub_->recording()) {
        stopRecording();
        return;
    }
    if (hub_->replayMode())
        return;
    const QString p = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存原始 JSONL 会话"),
        QStringLiteral("CanDesk_%1.jsonl").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")),
        QStringLiteral("CanDesk trace (*.jsonl)"), nullptr, QFileDialog::DontConfirmOverwrite);
    if (p.isEmpty())
        return;
    QString error;
    if (!startRecordingAt(p, &error))
        QMessageBox::warning(this, QStringLiteral("记录失败"), error);
}
bool MainWindow::openReplayAt(const QString &path, QString *error) {
    return openReplayWithView(path, error, ReplayOpenView::ShowTrace);
}
bool MainWindow::openReplayWithView(const QString &path, QString *error, ReplayOpenView view) {
    if (error) error->clear();
    // The progress dialog runs a nested event loop. Commands arriving during
    // validation may not install a competing file or change the requested seek.
    if (replayOpening_ || replaySeeking_ || replayFinding_) {
        if (error) *error = QStringLiteral("已有回放读取/整档查找正在进行，请稍后重试。");
        return false;
    }
    QScopedValueRollback<bool> opening(replayOpening_,true);
    const auto requestedScene=sceneGeneration_;
#ifdef RADARDESK_HAVE_SERIALPORT
    if(serialPanel_&&serialPanel_->isOpen()){
        if(error)*error=QStringLiteral("请先在设备配置中结束真实串口连接，再打开历史会话");
        return false;
    }
#endif
    if(deviceFirst_)for(const auto &d:registry_.devices())if(d.kind==DeviceKind::Serial&&workspaceDeviceBusy(d)){
        if(error)*error=QStringLiteral("请先断开真实串口会话再打开回放");
        return false;
    }
    if (hub_->externalCanActive() || (canDevicePanel_ && canDevicePanel_->isBusy())) {
        if (error)
            *error = QStringLiteral("请先完成真实 CAN RX 断开；故障占用时需重启应用。");
        return false;
    }
    if (hub_->recording()) {
        if (error)
            *error = QStringLiteral("请先停止记录，完成文件校验结尾");
        return false;
    }
    if (!localPathShape(path) || !QFileInfo(path).isFile() || QFileInfo(path).isSymLink()) {
        if (error)
            *error = QStringLiteral("会话须为普通本地文件，不自动访问符号链接或远程路径");
        return false;
    }
    const auto normalized = QFileInfo(path).absoluteFilePath();
    ++replayNavigationIntent_;
    if (replaySeekDebounce_) replaySeekDebounce_->stop();
    pendingReplaySeek_ = -1;
    stopTx();
#ifdef RADARDESK_HAVE_SERIALPORT
    if (serialPanel_)
        serialPanel_->closePort();
#endif
    // Validation may fail or be cancelled. Passive rule state and its hit
    // list belong to the current scene; EventHub::reset clears them when
    // the validated replay is actually installed. TX was already stopped.
    openingReplayPath_ = normalized;
    updateReplayControls();
    // Associate attempts only with the same bounded preflight summary;
    // this observation never replaces the full EventHub validation.
    const SessionInfo quickBefore = SessionCatalog::inspect(normalized);
    QString localProblem;
    QString *problem = error ? error : &localProblem;
    bool cancelled = false;
    auto archive = runReplayWork<EventHub::ReplayArchivePtr>(
        this, QStringLiteral("验证全部原始字节、校验和并建立有界索引…"),
        [&](QString *why, EventHub::ReplayCancel cancel, EventHub::ReplayProgress progress) {
            return EventHub::prepareReplay(normalized, why, std::move(cancel), std::move(progress));
        }, problem, &cancelled);
    const bool staleAttempt = requestedScene != sceneGeneration_;
    if (archive && staleAttempt) {
        archive.reset();
        *problem = QStringLiteral("工作区已切换，未应用过期的回放读取。");
    }
    // A gate or workspace scene may change during asynchronous preparation.
    // Neither is evidence of a failed file; retain prior catalog evidence.
    const bool blockedAtInstall = archive && (hub_->recording() || hub_->externalCanActive());
    if (!archive || !hub_->installPreparedReplay(archive, problem)) {
        if (!cancelled && !blockedAtInstall && !staleAttempt)
            sessions_->markReplayFailed(normalized, *problem, &quickBefore);
        openingReplayPath_.clear();
        replayOpening_ = false;
        activateBookmarks();
        updateTree();
        refreshState();
        return false;
    }
    recordPath_ = normalized;
    referencedRecordPath_ = normalized;
    openingReplayPath_.clear();
    replayBaseNs_ = hub_->replayStartNs();
    liveRecordPath_.clear();
    recordScene_ = 0;
    recordStartSeq_ = recordEndSeq_ = 0;
    activateBookmarks();
    syncSessionUi(&quickBefore);
    // Reopening an explicit project reference restores a source, not a
    // reader. Keep every existing window, selection of the active control,
    // and hidden state; ordinary imports retain their convenient Trace.
    if (!deviceFirst_ || view == ReplayOpenView::ShowTrace)
        showTrace();
    updateTree();
    replayOpening_ = false;
    updateReplayControls();
    refreshState();
    return true;
}
bool MainWindow::seekReplayAt(qint64 relativeNs, QString *error) {
    return seekReplayResult(relativeNs, error) == ReplaySeekResult::Applied;
}
MainWindow::ReplaySeekResult MainWindow::seekReplayResult(qint64 relativeNs, QString *error) {
    if (!hub_->replayMode() || replaySeeking_ || replayOpening_ || replayFinding_)
        return ReplaySeekResult::Failed;
    ++replayNavigationIntent_;
    if (replaySeekDebounce_) replaySeekDebounce_->stop();
    pendingReplaySeek_ = -1;
    replaySeeking_ = true;
    hub_->pauseReplay();
    updateReplayControls();
    auto archive = hub_->replayArchive();
    bool cancelled = false;
    QString why;
    auto prepared = runReplayWork<EventHub::PreparedSeekPtr>(
        this, QStringLiteral("定位索引块、复核原始字节并读取有界历史…"),
        [archive, relativeNs](QString *why, EventHub::ReplayCancel cancel, EventHub::ReplayProgress progress) {
            return EventHub::prepareReplaySeek(archive, relativeNs, why, std::move(cancel), std::move(progress));
        }, &why, &cancelled);
    replaySeeking_ = false;
    if (!prepared) {
        if (!cancelled)
            hub_->rejectPreparedReplayRead(archive, why);
        if (error) *error = why;
        updateReplayControls();
        return cancelled ? ReplaySeekResult::Cancelled : ReplaySeekResult::Failed;
    }
    const bool applied = hub_->applyPreparedReplaySeek(prepared, error);
    updateReplayControls();
    return applied ? ReplaySeekResult::Applied : ReplaySeekResult::Failed;
}
MainWindow::ReplaySeekResult MainWindow::seekExactReplayResult(quint64 seq,qint64 monoNs,QString *error) {
    using Status = EventHub::ExactSeekStatus;
    const auto archive=hub_->replayArchive();
    if (!hub_->replayMode() || !archive || replaySeeking_ || replayOpening_ || replayFinding_)
        return ReplaySeekResult::Stale;
    const auto scene=sceneGeneration_;
    const auto intent=replayNavigationIntent_;
    if(replaySeekDebounce_)replaySeekDebounce_->stop();
    pendingReplaySeek_=-1;
    replaySeeking_=true;
    hub_->pauseReplay();
    updateReplayControls();
    Status outcome=Status::Missing;
    QString why,rawReason;
    bool cancelled=false;
    auto prepared=runReplayWork<EventHub::PreparedSeekPtr>(
        this,QStringLiteral("核对原始序号、纳秒时标并读取有界历史…"),
        [archive,seq,monoNs,&outcome,&rawReason](QString *problem,EventHub::ReplayCancel cancel,
                                               EventHub::ReplayProgress progress) {
            auto result=EventHub::prepareExactReplaySeek(archive,seq,monoNs,&outcome,&rawReason,
                                                         std::move(cancel),std::move(progress));
            if(problem)*problem=rawReason;
            return result;
        },&why,&cancelled);
    replaySeeking_=false;
    const bool stale=sceneGeneration_!=scene || replayNavigationIntent_!=intent ||
                     !hub_->replayMode() || hub_->replayArchive()!=archive;
    // A verified block read failure belongs to that exact archive even if
    // cancellation raced it. The existing rejection gate cannot affect a
    // replacement archive. Missing identity is not archive corruption.
    if(outcome==Status::ReadFailure) {
        hub_->rejectPreparedReplayRead(archive,rawReason);
        if(error)*error=rawReason;
        updateReplayControls();
        return stale?ReplaySeekResult::Stale:ReplaySeekResult::Failed;
    }
    if(stale) { updateReplayControls();return ReplaySeekResult::Stale; }
    if(cancelled||outcome==Status::Cancelled){
        if(error)*error=why.isEmpty()?rawReason:why;
        updateReplayControls();
        return ReplaySeekResult::Cancelled;
    }
    if(outcome==Status::Missing || !prepared) {
        if(error)*error=rawReason;
        updateReplayControls();
        return ReplaySeekResult::Missing;
    }
    const bool applied=hub_->applyPreparedReplaySeek(prepared,error);
    updateReplayControls();
    return applied?ReplaySeekResult::Applied:ReplaySeekResult::Failed;
}
bool MainWindow::updateInstallIdle() const {
    // A cancelled file task may already have left its scene but still own a
    // worker and private staging descriptor. Wait for the transaction to unwind.
    if (!hub_ || storyRunning_ || replaySeeking_ || replayOpening_ || replayFinding_ || closeAfterCan_ ||
        property("csvExportInProgress").toBool() || property("recoveryInProgress").toBool() ||
        replayFaultTaskActive() ||
        hub_->isMockRunning() || hub_->recording() || hub_->replayMode() || hub_->txArmed() || hub_->externalCanActive() ||
        (canDevicePanel_ && canDevicePanel_->isBusy())) return false;
#ifdef RADARDESK_HAVE_SERIALPORT
    if (serialPanel_ && serialPanel_->isOpen()) return false;
#endif
    const auto health = hub_->health();
    if (health.ingressDepth > 0 || health.recordDepth > 0 || health.txDepth > 0) return false;
    for (const auto &device : registry_.devices()) if (workspaceDeviceBusy(device)) return false;
    int windows = 0;
    for (auto *widget : QApplication::topLevelWidgets()) if (qobject_cast<MainWindow *>(widget)) ++windows;
    return windows == 1;
}
void MainWindow::addUpdateAction(QMenu *help) {
#if defined(Q_OS_WIN) && QT_POINTER_SIZE == 8
    if (!deviceFirst_ || acceptanceOnly_ || !help) return;
    const auto idle = [this] { return updateInstallIdle(); };
    auto *action = help->addAction(QStringLiteral("检查更新…"));
    action->setObjectName(QStringLiteral("checkForUpdates"));
    connect(action, &QAction::triggered, this, [this, idle, action] {
        // The stack-child dialog must end before closing its parent.
        std::unique_ptr<updates::PendingInstall> install;
        {
            updates::UpdateDialog dialog(this, idle, [this](QWidget *parent){return chooseSaveProject(false,parent);});
            dialog.setUpdateMenuAction(action);
            if (dialog.exec() == QDialog::Accepted) install = dialog.take();
        }
        if (!install) return;
        if (!idle() || updates::pendingInstall) {
            QMessageBox::warning(this, QStringLiteral("更新未启动"), QStringLiteral("工作台状态已变化，未关闭或安装。请重新检查。"));
            return;
        }
        updates::pendingInstall = std::move(install);
        if (!close()) {
            updates::pendingInstall.reset();
            QMessageBox::warning(this, QStringLiteral("更新未启动"), QStringLiteral("程序未正常关闭，未执行安装。"));
        }
    });
    updates::addStartupCheck(action);
#else
    Q_UNUSED(help);
#endif
}

bool MainWindow::hasCsvSource() const {
    // An empty live window and a valid zero-duration observation can both export.
    // A failed archive remains in replay mode until explicitly reopened or left.
    return hub_ && (!hub_->replayMode() || bool(hub_->replayArchive()));
}
QAction *MainWindow::addSessionCsvAction(QMenu *sessionMenu) {
    sessionCsvAction_ = sessionMenu->addAction(QStringLiteral("导出 CSV…"), this, &MainWindow::exportSession);
    sessionCsvAction_->setObjectName(QStringLiteral("sessionExportCsvAction"));
    sessionCsvAction_->setEnabled(hasCsvSource());
    return sessionCsvAction_;
}
void MainWindow::addArchiveSearchAction(QMenu *sessionMenu) {
    // The ordinary device-first menu and the isolated example have separate
    // menu builders. Each window owns exactly one shared-command entry.
    archiveSearchAction_ = sessionMenu->addAction(QStringLiteral("整档查找 CAN 帧…"), this, &MainWindow::searchReplayArchive);
    archiveSearchAction_->setObjectName("archiveCanSearchAction");
    archiveSearchAction_->setEnabled(false);
    archiveSearchAction_->setStatusTip(QStringLiteral("暂停已验证的 CAN 回放后，按完整记录查找上一/下一原始帧（仅预览，不定位）"));
    connect(sessionMenu, &QMenu::aboutToShow, this, [this] { archiveSearchAction_->setEnabled(canSearchReplayArchive()); });
}
bool MainWindow::canSearchReplayArchive() const {
    return hub_ && hub_->replayMode() && hub_->replayArchive() && !hub_->replayPlaying() &&
           !replayOpening_ && !replaySeeking_ && !replayFinding_ && pendingReplaySeek_ < 0 &&
           (!replaySlider_ || !replaySlider_->isSliderDown()) && !hub_->replaySources().can.isEmpty();
}
void MainWindow::searchReplayArchive() {
    if (!canSearchReplayArchive()) return;
    {
        QScopedValueRollback<bool> finding(replayFinding_, true);
        updateReplayControls();
        const auto archive = hub_->replayArchive();
        const quint64 generation = sceneGeneration_;
        const quint64 initialBoundary = hub_->replayCursorIndex();
        const quint64 count = hub_->replayArchiveEventCount();
        QDialog dialog(this);
        dialog.setObjectName("archiveCanSearchDialog");
        dialog.setWindowTitle(QStringLiteral("整档查找 CAN 帧 · 只读预览"));
        dialog.setWindowModality(Qt::ApplicationModal);
        dialog.resize(540, 430);
        auto *layout = new QVBoxLayout(&dialog);
        layout->setSpacing(7);
        auto *intro = new QLabel(QStringLiteral("当前回放档案 · %1 条原始事件。按档案顺序复核索引块，不改变回放位置或任何 Trace 显示/绑定。").arg(count), &dialog);
        intro->setTextFormat(Qt::PlainText);
        intro->setWordWrap(true);
        layout->addWidget(intro);
        auto *form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        auto *channel = new QComboBox(&dialog);
        channel->setObjectName("archiveSearchChannel");
        channel->setAccessibleName(QStringLiteral("原始档案实际 CAN 通道"));
        // Only actual CAN observations; declarations and UART aliases are not selectable.
        channel->addItems(hub_->replaySources().can);
        auto *format = new QComboBox(&dialog);
        format->setObjectName("archiveSearchFormat");
        format->setAccessibleName(QStringLiteral("CAN 标准或扩展帧格式"));
        format->addItem(QStringLiteral("标准 11-bit"), false);
        format->addItem(QStringLiteral("扩展 29-bit"), true);
        auto *identity = new QHBoxLayout;
        identity->addWidget(channel, 1);
        identity->addWidget(format, 1);
        form->addRow(QStringLiteral("通道 / 帧格式"), identity);
        auto *id = new QLineEdit(&dialog);
        id->setObjectName("archiveSearchId");
        // Keep the editor limit above the parser's limit so an oversized
        // pasted query is explicitly rejected, not silently accepted as a prefix.
        id->setMaxLength(64);
        id->setPlaceholderText(QStringLiteral("例 0x123 或 291"));
        id->setAccessibleName(QStringLiteral("精确 CAN ID，0x 十六进制或十进制"));
        form->addRow(QStringLiteral("精确 CAN ID"), id);
        auto *hex = new QLineEdit(&dialog);
        hex->setObjectName("archiveSearchHex");
        hex->setMaxLength(1024);
        hex->setPlaceholderText(QStringLiteral("可选，例 12 ?? 34"));
        hex->setAccessibleName(QStringLiteral("可选连续 HEX 字节模式"));
        hex->setToolTip(QStringLiteral("只在单帧载荷内找连续字节；?? 表示任意一个完整字节。空白不限制载荷，含零长度帧。"));
        form->addRow(QStringLiteral("HEX 模式"), hex);
        auto *origin = new QComboBox(&dialog);
        origin->setObjectName("archiveSearchOrigin");
        origin->setAccessibleName(QStringLiteral("档案查找起点"));
        origin->addItem(QStringLiteral("当前档案边界（前 %1 条）").arg(initialBoundary), QVariant::fromValue(initialBoundary));
        origin->addItem(QStringLiteral("记录开头"), QVariant::fromValue(quint64(0)));
        origin->addItem(QStringLiteral("记录末尾"), QVariant::fromValue(count));
        form->addRow(QStringLiteral("查找起点"), origin);
        layout->addLayout(form);
        auto *actions = new QHBoxLayout;
        auto *previous = new QPushButton(QStringLiteral("‹ 上一匹配"), &dialog);
        previous->setObjectName("archiveSearchPrevious");
        previous->setAutoDefault(false);
        auto *next = new QPushButton(QStringLiteral("下一匹配 ›"), &dialog);
        next->setObjectName("archiveSearchNext");
        next->setAutoDefault(false);
        auto *close = new QPushButton(QStringLiteral("关闭"), &dialog);
        close->setObjectName("archiveSearchClose");
        close->setAutoDefault(false);
        actions->addWidget(previous);
        actions->addWidget(next);
        actions->addStretch(1);
        actions->addWidget(close);
        layout->addLayout(actions);
        auto *status = new QLabel(&dialog);
        status->setObjectName("archiveSearchStatus");
        status->setWordWrap(true);
        status->setTextFormat(Qt::PlainText);
        // Reserve two complete status lines at the actual font/DPI; the
        // previous single-line height clipped a wrapped hit warning at 125%.
        status->setMinimumHeight(status->fontMetrics().lineSpacing() * 2 + 2);
        status->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        layout->addWidget(status);
        const auto setStatus = [status](const QString &message) {
            status->setText(message);
            status->setToolTip(message);
            status->setAccessibleName(message);
            status->updateGeometry();
        };
        auto *preview = new QPlainTextEdit(&dialog);
        preview->setObjectName("archiveSearchPreview");
        preview->setAccessibleName(QStringLiteral("经过校验的档案 CAN 原始帧预览"));
        preview->setReadOnly(true);
        preview->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        // A compact result now has five lines (including both recorded and
        // relative timestamps). Keep the short-frame HEX visible at 11pt/DPI
        // instead of requiring a scroll solely because provenance is explicit.
        preview->setMinimumHeight(qMax(95, 5 * preview->fontMetrics().lineSpacing() + 24));
        preview->setPlaceholderText(QStringLiteral("命中后在这里预览精确原始帧；不是当前 Trace 选中行。"));
        layout->addWidget(preview, 1);
        const auto clearPreview = [preview] {
            // Provenance belongs to the shown hit, not to the dialog itself.
            if (QToolTip::isVisible() && QToolTip::text() == preview->toolTip())
                QToolTip::hideText();
            preview->clear();
            preview->setToolTip(QString{});
        };

        using Result = EventHub::ReplayCanSearchResultPtr;
        using Status = EventHub::ReplayMatchStatus;
        using Direction = EventHub::ReplayMatchDirection;
        bool haveHit = false, noPrevious = false, noNext = false, busy = false, stale = false;
        quint64 hitIndex = 0, revision = 0;
        std::atomic<bool> discardWork{false};
        const auto current = [&] {
            return !stale && hub_->replayMode() && hub_->replayArchive() == archive &&
                   sceneGeneration_ == generation && hub_->replayCursorIndex() == initialBoundary && !hub_->replayPlaying();
        };
        const auto parse = [&](EventHub::ReplayCanQuery *query, QString *why) {
            bool validOrigin = false;
            const quint64 originIndex = origin->currentData().toULongLong(&validOrigin);
            if (channel->currentIndex() < 0 || format->currentIndex() < 0 ||
                !validOrigin || originIndex > count) {
                if (why) *why = QStringLiteral("请选择有效记录通道、帧格式和档案查找起点。");
                return false;
            }
            return EventHub::parseReplayCanQuery(channel->currentText(), id->text(), format->currentData().toBool(),
                                                 hex->text(), query, why);
        };
        const auto updateButtons = [&] {
            if (!current() && !stale) {
                stale = true;
                discardWork.store(true);
                haveHit = false;
                hitIndex = 0;
                clearPreview();
                setStatus(QStringLiteral("回放已切换、移动或失效，旧结果已清除。关闭此窗口后重新查找。"));
            }
            EventHub::ReplayCanQuery query;
            const bool enabled = !stale && !busy && parse(&query, nullptr);
            previous->setEnabled(enabled && !noPrevious);
            next->setEnabled(enabled && !noNext);
            channel->setEnabled(!stale && !busy);
            format->setEnabled(!stale && !busy);
            id->setEnabled(!stale && !busy);
            hex->setEnabled(!stale && !busy);
            origin->setEnabled(!stale && !busy);
            close->setEnabled(!busy);
        };
        const auto queryChanged = [&] {
            if (stale) return;
            ++revision;
            if (busy) discardWork.store(true);
            haveHit = noPrevious = noNext = false;
            hitIndex = 0;
            clearPreview();
            EventHub::ReplayCanQuery query;
            QString why;
            setStatus(parse(&query, &why)
                ? QStringLiteral("条件已就绪。上一匹配向档案开头，下一匹配向末尾；不循环。") : why);
            updateButtons();
        };
        connect(channel, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, queryChanged);
        connect(format, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, queryChanged);
        connect(origin, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, queryChanged);
        connect(id, &QLineEdit::textChanged, &dialog, queryChanged);
        connect(hex, &QLineEdit::textChanged, &dialog, queryChanged);
        connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
        const auto resetConnection = connect(hub_, &EventHub::reset, &dialog, updateButtons);
        const auto stateConnection = connect(hub_, &EventHub::stateChanged, &dialog, updateButtons);
        const auto search = [&](bool forward) {
            if (busy || !current() || (forward ? noNext : noPrevious)) { updateButtons(); return; }
            EventHub::ReplayCanQuery query;
            QString why;
            if (!parse(&query, &why)) { setStatus(why); updateButtons(); return; }
            const auto requested = revision;
            const quint64 boundary = haveHit ? hitIndex + (forward ? 1 : 0) : origin->currentData().toULongLong();
            const quint64 begin = forward ? boundary : 0;
            const quint64 end = forward ? count : boundary;
            const auto heading = forward ? QStringLiteral("向档案末尾") : QStringLiteral("向档案开头");
            busy = true;
            discardWork.store(false);
            updateButtons();
            bool cancelled = false, readFailed = false;
            QString readProblem;
            const auto answer = runReplayWork<Result>(
                &dialog, heading + QStringLiteral("复核原始字节并查找精确 CAN 帧…"),
                [archive, query, begin, end, forward, &discardWork, &readFailed, &readProblem](
                    QString *, EventHub::ReplayCancel cancel, EventHub::ReplayProgress progress) {
                    const auto found = EventHub::findReplayCan(archive, query, begin, end,
                        forward ? Direction::Next : Direction::Previous,
                        [&] { return cancel() || discardWork.load(); }, std::move(progress));
                    // A real read failure belongs to the archive, even if a
                    // cancellation arrives before the modal worker returns.
                    readFailed = found && found->status == Status::ReadFailure;
                    if (readFailed) readProblem = found->error;
                    return found;
                }, &why, &cancelled);
            busy = false;
            if (readFailed) {
                const bool sameArchive = hub_->replayArchive() == archive;
                hub_->rejectPreparedReplayRead(archive, readProblem); // no unrelated/new archive invalidation
                updateButtons();
                setStatus((sameArchive ? QStringLiteral("原始记录读取或校验失败，该回放已失效，请重新验证原文件。")
                                             : QStringLiteral("旧档案读取或校验失败，旧结果已清除，未应用到新记录。")) +
                                QStringLiteral("\n%1").arg(readProblem));
                return;
            }
            if (!current() || !dialog.isVisible() || (answer && answer->archive != archive)) {
                // Matching a superseded worker never changes an active scene.
                if (!stale) {
                    stale = true;
                    haveHit = false;
                    hitIndex = 0;
                    clearPreview();
                    setStatus(QStringLiteral("回放或窗口已切换，旧结果未应用。"));
                }
                updateButtons();
                return;
            }
            if (requested != revision) { updateButtons(); return; }
            if (cancelled || !answer || answer->status == Status::Cancelled) {
                setStatus(haveHit ? QStringLiteral("查找已取消，未完成本次读取；下方仍为上次命中预览。")
                                        : QStringLiteral("查找已取消，未完成本次读取；回放位置不变。"));
            } else if (answer->status == Status::Found) {
                const auto &hit = answer->match;
                haveHit = true;
                noPrevious = noNext = false;
                hitIndex = hit.index;
                setStatus(QStringLiteral("已在档案中命中原始 CAN 帧（检查 %1 条）；仅预览，未改变当前 Trace 或回放位置。").arg(answer->examined));
                // Search exposes a relative position, not a PC clock. Recover the original
                // event time from the already validated first-frame timestamp and offset.
                const auto times = QStringLiteral("相对档案首帧：%1 ns（%2 s）\n%3：%4 ns")
                                       .arg(hit.relativeNs)
                                       .arg(QString::number(double(hit.relativeNs) / 1e9, 'f', 9))
                                       .arg(observation::timeLabel(hub_))
                                       .arg(hub_->replayStartNs() + hit.relativeNs);
                preview->setPlainText(
                    QStringLiteral("档案第 %1 条 / #%2\n%3\n%4 · %5 · %6 · %7 · %8\n长度 %9 B · HEX：%10")
                        .arg(hit.index + 1)
                        .arg(hit.seq)
                        .arg(times)
                        .arg(hit.channel, formatId(hit.can.id),
                             hit.can.extended ? QStringLiteral("扩展") : QStringLiteral("标准"),
                             hit.can.fd
                                 ? QStringLiteral("CAN FD / BRS %1 / ESI %2")
                                       .arg(int(hit.can.brs))
                                       .arg(frame_evidence::esi(hub_, hit.can, hit.archivedEsiDeclared, true))
                                 : QStringLiteral("Classic CAN"),
                             hit.tx ? QStringLiteral("历史 TX（记录）") : QStringLiteral("历史 RX"))
                        .arg(hit.can.data.size())
                        .arg(hit.can.data.isEmpty() ? QStringLiteral("（零长度载荷）")
                                                    : hexBytes(hit.can.data)));
                preview->setToolTip(observation::timeDetail(hub_) + QStringLiteral("\n") +
                                    observation::directionDetail(hub_) + QStringLiteral("\n") +
                                    frame_evidence::summary(hub_, hit.can, hit.archivedEsiDeclared) +
                                    QStringLiteral("\n") + frame_evidence::dlcDescription());
            } else if (answer->status == Status::NotFound) {
                if (forward) noNext = true; else noPrevious = true;
                setStatus(heading + QStringLiteral("无更多匹配（检查 %1 条，不循环）。").arg(answer->examined) +
                    (haveHit ? QStringLiteral(" 下方仍为上次命中预览。") : QStringLiteral(" 回放位置不变。")));
            } else {
                setStatus(QStringLiteral("无法查找：%1").arg(answer->error));
            }
            updateButtons();
        };
        connect(previous, &QPushButton::clicked, &dialog, [&] { search(false); });
        connect(next, &QPushButton::clicked, &dialog, [&] { search(true); });
        queryChanged();
        id->setFocus();
        dialog.exec();
        disconnect(resetConnection);
        disconnect(stateConnection);
    }
    updateReplayControls();
}
void MainWindow::chooseReplay() {
    if (replayFinding_) return;
    if (hub_->replayMode()) {
        hub_->pauseReplay();
        hub_->leaveReplay();
        liveRecordPath_.clear();
        recordScene_ = 0;
        refreshState();
        updateTree();
        return;
    }
    if (hub_->recording()) {
        QMessageBox::information(this, QStringLiteral("记录正在运行"), QStringLiteral("请先停止记录再回放"));
        return;
    }
    const auto p = QFileDialog::getOpenFileName(
        this, QStringLiteral("打开离线会话"), {},
        QStringLiteral(
            "可回放会话 (*.jsonl *.asc);;外部 ASC（只读） (*.asc);;CanDesk (*.jsonl);;所有文件 (*)"));
    if (p.isEmpty())
        return;
    if (QFileInfo(p).suffix().compare("asc", Qt::CaseInsensitive) == 0) {
        QMessageBox ask(QMessageBox::NoIcon, QStringLiteral("只读打开 ASC"), QStringLiteral("原通道 1 → CAN0    原通道 2 → CAN1"),
                        QMessageBox::NoButton, this);
        ask.setObjectName("ascOpenConfirm");
        ask.setTextFormat(Qt::PlainText);
        ask.setInformativeText(QStringLiteral("使用原文件起点的时间偏移，不是墙钟或本机采集时间。\n"
                                              "保留 Rx/Tx 原方向，绝不向总线发送。遇不支持的行会取消整个导入。"));
        ask.setToolTip(asc::scopeText());
        auto *yes = ask.addButton(QStringLiteral("只读打开"), QMessageBox::AcceptRole);
        yes->setObjectName("ascConfirmOpen");
        auto *no = ask.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
        ask.setDefaultButton(no);
        ask.setEscapeButton(no);
        ask.exec();
        if (ask.clickedButton() != yes)
            return;
    }
    QString error;
    if (!openReplayAt(p, &error))
        QMessageBox::warning(this, QStringLiteral("无法回放"), error);
}
void MainWindow::chooseRecoverTrace() {
    if (property("recoveryInProgress").toBool() || property("csvExportInProgress").toBool() ||
        replayFaultTaskActive()) {
        statusBar()->showMessage(QStringLiteral("已有文件任务正在进行，请在进度窗口查看或取消。"), 4000);
        return;
    }
    if (hub_->recording()) {
        QMessageBox::information(this, QStringLiteral("记录正在运行"),
                                 QStringLiteral("请先停止记录。恢复操作不会修改原文件。"));
        return;
    }
    const QPointer<MainWindow> owner(this);
    const auto scene = sceneGeneration_;
    LocalFileWorkWatch guard;
    guard.owner = this;
    qApp->installEventFilter(&guard);
    connect(this, &QObject::destroyed, &guard, [&] { guard.invalidate(); });
    connect(qApp, &QCoreApplication::aboutToQuit, &guard, [&] { guard.invalidate(); });
    connect(hub_, &EventHub::reset, &guard, [&] { guard.invalidate(); });
    connect(hub_, &EventHub::stateChanged, &guard, [&] {
        if (owner && owner->hub_->recording()) guard.invalidate();
    });
    setProperty("recoveryInProgress", true);
    connect(&guard, &QObject::destroyed, this, [owner] {
        if (owner) owner->setProperty("recoveryInProgress", false);
    });
    const auto current = [&] {
        return owner && !guard.invalid.load() && owner->sceneGeneration_ == scene && !owner->hub_->recording();
    };
    const auto choose = [&](bool saving, const QString &initial = QString()) {
        // Set the initial directory when constructing the dialog, rather than
        // selecting an absolute default after its directory model has started.
        const QFileInfo suggestion(initial);
        QFileDialog picker(nullptr, saving ? QStringLiteral("另建恢复前缀文件（禁止覆盖）")
                                           : QStringLiteral("选择中断或损坏的原始会话"),
                           saving ? suggestion.absolutePath() : QString());
        if (qApp->property("radarTestMode").toBool())
            picker.setOption(QFileDialog::DontUseNativeDialog);
        picker.setNameFilter(QStringLiteral("CanDesk trace (*.jsonl)"));
        picker.setFileMode(saving ? QFileDialog::AnyFile : QFileDialog::ExistingFile);
        picker.setAcceptMode(saving ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
        if (saving) {
            picker.setOption(QFileDialog::DontConfirmOverwrite);
            picker.selectFile(suggestion.fileName());
        }
        makeTransient(picker, owner);
        guard.picker = &picker;
        return picker.exec() == QDialog::Accepted && !picker.selectedFiles().isEmpty()
                   ? picker.selectedFiles().first() : QString();
    };
    const auto input = choose(false);
    if (input.isEmpty() || !current()) return;
    QString error, normalized;
    RecoverySource source;
    if (!EventHub::inspectRecoverySource(input, &source, &error)) {
        QMessageBox::warning(owner, QStringLiteral("未恢复"), error);
        return;
    }
    const auto info = QFileInfo(input);
    const auto output = choose(true, info.absoluteDir().filePath(info.completeBaseName() + "_recovered.jsonl"));
    if (output.isEmpty() || !current()) return;
    if (!SessionCatalog::validateNewTracePath(output, &normalized, &error)) {
        QMessageBox::warning(owner, QStringLiteral("输出路径无效"), error);
        return;
    }
    bool ok = false, cancelled = false;
    RecoveryResult result;
    {
        QTemporaryFile stage;
        if (EventHub::beginRecoveredPrefix(normalized, stage, &error)) {
            const int fd = stage.handle();
            ok = runReplayWork<bool>(owner,
                QStringLiteral("正在校验并复制原记录的有效前缀。你可以继续使用工作台。\n取消或切换会话不会生成恢复文件，原记录不变。"),
                [source, fd, &result](QString *why, EventHub::ReplayCancel cancel, EventHub::ReplayProgress progress) {
                    return EventHub::writeRecoveredPrefix(source, fd, &result, why, std::move(cancel), std::move(progress));
                }, &error, &cancelled, &guard.invalid, FileProgress::Recovery);
            if (!owner) return;
            if (ok && current())
                ok = EventHub::publishRecoveredPrefix(source, stage, normalized, &error);
            else if (!current())
                cancelled = true;
        }
    }
    if (!owner) return;
    if (cancelled) {
        if (owner->isVisible())
            owner->statusBar()->showMessage(QStringLiteral("已取消恢复，没有生成新文件，也没有修改原记录。"), 5000);
        return;
    }
    if (!ok) {
        QMessageBox::warning(owner, QStringLiteral("未恢复"), error);
        return;
    }
    owner->sessions_->addSessionPath(normalized);
    QMessageBox question(QMessageBox::Question, QStringLiteral("恢复前缀已写入独立文件"),
        QStringLiteral("恢复文件：%1\n有效连续前缀：%2 个事件。\n%3\n原文件未修改。原始完整性和遗失数据未知，新文件校验仅覆盖恢复前缀。\n现在打开只读回放？")
            .arg(QDir::toNativeSeparators(normalized)).arg(result.eventCount).arg(result.reason),
        QMessageBox::Yes | QMessageBox::No);
    question.setTextFormat(Qt::PlainText); // show the actual path literally, even when it contains markup
    question.setDefaultButton(QMessageBox::No);
    makeTransient(question, owner);
    connect(owner, &QObject::destroyed, &question, &QDialog::reject);
    connect(qApp, &QCoreApplication::aboutToQuit, &question, &QDialog::reject);
    const auto answer = question.exec();
    if (answer == QMessageBox::Yes && current() && !owner->openReplayAt(normalized, &error) && owner)
        QMessageBox::warning(owner, QStringLiteral("无法回放"), error);
}

void MainWindow::chooseDbcForChannel(const QString &channel) {
    if (acceptanceOnly_ || (channel != QStringLiteral("CAN0") && channel != QStringLiteral("CAN1")))
        return;
    // Both entry points identify a logical project channel, not a unique adapter.
    const QString ch = channel;
    const QString current = tx_->configuredDbcPath(ch);
    const QString initial = current.isEmpty() ? QString() : QFileInfo(current).absolutePath();
    const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("选择 DBC · 工程通道 ") + ch, initial,
        QStringLiteral("CAN database (*.dbc);;所有文件 (*)"), nullptr,
        qApp->property("radarTestMode").toBool() ? QFileDialog::Options(QFileDialog::DontUseNativeDialog)
                                               : QFileDialog::Options());
    if (path.isEmpty())
        return;
    stopTx();
    QString error;
    if (!tx_->loadDbc(ch, path, &error)) {
        // TxPanel parses a candidate before replacing the current channel mapping.
        QMessageBox box(QMessageBox::Warning, QStringLiteral("DBC 导入失败 · ") + ch, error, QMessageBox::Ok, this);
        box.setTextFormat(Qt::PlainText);
        box.exec();
        return;
    }
    // dbcMappingChanged refreshes Trace, provenance, watches and the tree.
    dbcBrowser_->setChannel(ch);
    showDbcBrowser();
    statusBar()->showMessage(QStringLiteral("%1 已映射 %2").arg(ch, QFileInfo(path).fileName()), 4000);
}
bool MainWindow::saveProject(const QString &path, QString *error) {
    if (error)
        error->clear();
    if (!localPathShape(path) || QFileInfo(path).isSymLink()) {
        if (error)
            *error = QStringLiteral("工程须保存为普通本地文件");
        return false;
    }
    // A missing DBC still names a resource; Save As must never create a
    // project at that expected definition path.
    QStringList sources{tx_->configuredDbcPath(QStringLiteral("CAN0")),
                        tx_->configuredDbcPath(QStringLiteral("CAN1"))};
    // Raw sessions have the same lifetime and format in both workspaces.
    // Saving a demo project over an active/linked replay would silently
    // replace its source bytes just as it would in a device-first project.
    sources << recordPath_ << liveRecordPath_ << referencedRecordPath_;
    for (const auto &mark : bookmarks_)
        if (!mark.file.isEmpty()) sources.append(mark.file);
    for (const auto &source : sources)
        if (sameLocalFile(path, source)) {
            if (error) *error = QStringLiteral("工程文件不得覆盖已关联原始记录或 DBC 文件");
            return false;
        }
    QJsonObject o{
        {"version", deviceFirst_ ? 5 : 4},
        {"workspace", workspaceName_},
        {"namedLayouts", namedLayouts_},
        {"layout",
         QString::fromLatin1(
             (deviceFirst_ ? workspaceDockState() : (workspaceFocus_ && !layoutBeforeTx_.isEmpty() ? layoutBeforeTx_ : saveState(2))).toBase64())},
        {"geometry", QString::fromLatin1(saveGeometry().toBase64())},
        {"dbc", dbcPath_},
        {"physicalCanAutoConnect", false},
        {"txAuthorizationPersisted", false}};
    QJsonArray docks;
    for (auto *d : extraDocks_)
        docks.append(QJsonObject{{"id", d->objectName()}, {"title", d->windowTitle()}});
    o["extraDocks"] = docks;
    if (deviceFirst_) {
        o["deviceWorkspace"] = registry_.toJson();
        o["deviceSettings"] = workspaceDeviceSettings();
        o["managedViewSettings"] = workspaceViewSettings();
        o["workspacePresentation"] = workspacePresentation();
    }
    const auto savedPanelConfig=[&](QJsonObject config){
        // In the device workspace, the registry owns durable bindings. Do
        // not serialize a file-only alias as a legacy physical channel.
        if(deviceFirst_&&hub_->replayMode())config.remove("channel");
        return config;
    };
    o["trace"] = savedPanelConfig(trace_->config());
    auto tc = tx_->config();
    auto mappings = tc.value("dbcPaths").toObject();
    const auto base = QFileInfo(path).absoluteDir();
    for (const auto &key : mappings.keys()) {
        const auto src = mappings.value(key).toString();
        if (!src.isEmpty() && QDir::isAbsolutePath(src)) {
            const auto rel = base.relativeFilePath(src);
            if (!rel.startsWith("..") && !QDir::isAbsolutePath(rel))
                mappings[key] = rel;
        }
    }
    tc["dbcPaths"] = mappings;
    tc["dbcPath"] = mappings.value("CAN0");
    o["dbc"] = mappings.value("CAN0"); // legacy alias mirrors the portable primary mapping
    o["tx"] = tc;
    o["primaryView"] = deviceFirst_?o.value("workspacePresentation").toObject().value("selected").toString():currentPrimaryView();
    o["scope"] = scope_->config();
    o["faultRules"] = triggerPanel_->config();
    o["timelineVisible"] = timelineAction_ && timelineAction_->isChecked();
    QJsonObject terms;
    for (auto *d : findChildren<QDockWidget *>())
        if (auto *panel = terminalForDock(d))
            terms[d->objectName()] = savedPanelConfig(panel->config());
    o["terminals"] = terms;
    const auto portableRef = [&](const QString &file) {
        if (file.isEmpty())
            return QString();
        const auto rel = base.relativeFilePath(file);
        return !rel.startsWith("..") && !QDir::isAbsolutePath(rel) ? rel : file;
    };
    QJsonArray marks;
    for (const auto &m : bookmarks_) {
        if (m.file.isEmpty()) continue;
        QJsonObject mark{{"seq", QString::number(m.seq)}, {"monoNs", QString::number(m.monoNs)},
                         {"file", portableRef(m.file)}, {"label", m.label}};
        if (m.fileSha256.size() == 32)
            mark["recordSha256"] = QString::fromLatin1(m.fileSha256.toHex());
        if (!m.viewId.isEmpty()) mark["sourceView"] = m.viewId;
        if (m.viewRemoved) mark["sourceViewRemoved"] = true;
        marks.append(mark);
    }
    o["bookmarksV3"] = marks;
    o["recordPath"] = portableRef(recordPath_.isEmpty() ? referencedRecordPath_ : recordPath_);
    QJsonArray wa;
    for (const auto &w : watches_)
        wa.append(QJsonObject{{"channel", w.channel},
                              {"id", QString::number(w.id)},
                              {"extended", w.extended},
                              {"signal", w.signalName}});
    o["watches"] = wa;
    const auto bytes = QJsonDocument(o).toJson(QJsonDocument::Indented);
    if (bytes.size() > 1048576) {
        if (error)
            *error = QStringLiteral("工程配置超过 1MB");
        return false;
    }
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    if (f.write(bytes) != bytes.size() || !f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    projectPath_ = QFileInfo(path).absoluteFilePath();
    updateTree();
    statusBar()->showMessage(
        QStringLiteral("已保存工程、布局、草稿、规则与关联记录书签；不保存授权或原始数据"), 4500);
    return true;
}
bool MainWindow::openProject(const QString &path, QString *error) {
    if (error) error->clear();
#ifdef RADARDESK_HAVE_SERIALPORT
    if(deviceFirst_&&serialPanel_&&serialPanel_->isOpen()){
        if(error)*error=QStringLiteral("请先断开真实串口，再载入工程；工程载入不会隐式关闭设备");
        return false;
    }
#endif
    if(deviceFirst_)for(const auto &d:registry_.devices())if(d.kind==DeviceKind::Serial&&workspaceDeviceBusy(d)){
        if(error)*error=QStringLiteral("请先结束真实串口会话再载入工程");
        return false;
    }
    if (hub_->externalCanActive() || (canDevicePanel_ && canDevicePanel_->isBusy())) {
        if (error)
            *error = QStringLiteral("请先完成真实 CAN RX 断开再载入工程；工程不会自动连接设备。");
        return false;
    }
    if (hub_->recording() || hub_->replayMode()) {
        if (error)
            *error = QStringLiteral("请先停止原始录制并退出回放，再载入工程。");
        return false;
    }
    if (!localPathShape(path) || !QFileInfo(path).isFile() || QFileInfo(path).isSymLink()) {
        if (error)
            *error = QStringLiteral("工程须为普通本地文件");
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    if (f.size() > 1048576) {
        if (error)
            *error = QStringLiteral("项目配置文件超过 1MB 上限");
        return false;
    }
    QJsonParseError pe{};
    auto doc = QJsonDocument::fromJson(f.readAll(), &pe);
    const int version = doc.object()["version"].toInt(-1);
    if (pe.error != QJsonParseError::NoError || !doc.isObject() || version < 1 || version > (deviceFirst_ ? 5 : 4)) {
        if (error)
            *error = QStringLiteral("不支持的项目配置");
        return false;
    }
    WorkspaceRegistry incoming;
    if (deviceFirst_) {
        const auto object = doc.object();
        if (version == 5) {
            if (!incoming.fromJson(object["deviceWorkspace"].toObject(), error)) return false;
        } else {
            const QList<QPair<ViewKind, QString>> legacy{{ViewKind::Trace,"trace"},{ViewKind::Tx,"tx"},
                {ViewKind::Scope,"scope"},{ViewKind::Dbc,"dbc"},{ViewKind::Statistics,"stats"},
                {ViewKind::Sessions,"sessions"},{ViewKind::Console,"consoleDock"},{ViewKind::Log,"logDock"},
                {ViewKind::Uart,"uartDock"}};
            for (const auto &v : legacy) incoming.addView(v.first, v.second, v.second);
            for (const auto &v : object["extraDocks"].toArray()) {
                const auto s = v.isObject() ? v.toObject()["id"].toString() : v.toString();
                const auto title = v.toObject()["title"].toString().left(80);
                if (s.startsWith("logDock") || s.startsWith("consoleDock"))
                    incoming.addView(s.startsWith("logDock") ? ViewKind::Log : ViewKind::Console,
                                     s, title.isEmpty() ? s : title);
            }
        }
    }
    if (deviceFirst_ && !validateWorkspaceRegistry(incoming,error)) return false;
    const auto inputObject=doc.object();
    if (version >= 3)
        for (const auto &entry : inputObject.value("bookmarksV3").toArray()) {
            const auto m = entry.toObject();
            if (!m.contains("recordSha256"))
                continue;
            const auto v = m.value("recordSha256");
            const auto hex = v.toString().toLatin1();
            if (!v.isString() || hex.size() != 64 || QByteArray::fromHex(hex).toHex() != hex.toLower()) {
                if (error)
                    *error = QStringLiteral("工程书签的原始记录 SHA-256 无效；没有载入工程或降级为旧书签。");
                return false;
            }
        }
    if(deviceFirst_&&version==5){
        const auto reject=[&](const QString &text){if(error)*error=text;return false;};
        if(inputObject.contains("workspacePresentation")&&
           !validateWorkspacePresentation(inputObject.value("workspacePresentation"),incoming,false,error))return false;
        if(inputObject.contains("layout")&&!decodeProjectState(inputObject.value("layout"),524288,nullptr,true))
            return reject(QStringLiteral("工程停靠布局无效；未改变当前工作区"));
        if(inputObject.contains("geometry")&&!decodeProjectState(inputObject.value("geometry"),65536,nullptr,false))
            return reject(QStringLiteral("工程窗口尺寸记录无效；未改变当前工作区"));
        if(inputObject.contains("primaryView")&&!inputObject.value("primaryView").isString())
            return reject(QStringLiteral("工程焦点标识无效"));
        if(inputObject.contains("managedViewSettings")){
            const auto value=inputObject.value("managedViewSettings");const auto cfg=value.toObject();
            if(!value.isObject()||cfg.size()>32)return reject(QStringLiteral("控件设置结构无效"));
            for(auto it=cfg.begin();it!=cfg.end();++it){
                const auto v=it.value().toObject();
                if(!incoming.view(it.key())||!it.value().isObject()||
                   (v.contains("visible")&&!v.value("visible").isBool())||
                   (v.contains("dockPrimary")&&!v.value("dockPrimary").isBool())||
                   (v.contains("trace")&&!v.value("trace").isObject())||
                   (v.contains("terminal")&&!v.value("terminal").isObject()))
                    return reject(QStringLiteral("控件设置包含未知标识或无效字段"));
                const auto terminal = v.value("terminal").toObject();
                if (terminal.contains("highlightRules")) {
                    HighlightRules rules;
                    QString reason;
                    const auto value = terminal.value("highlightRules");
                    if (!value.isArray() || !TerminalHighlightEngine::fromJson(value.toArray(), &rules, &reason))
                        return reject(QStringLiteral("关键词高亮规则无效，未改变当前工程：%1").arg(reason));
                }
            }
        }
        if(inputObject.contains("deviceSettings")){
            const auto value=inputObject.value("deviceSettings");const auto cfg=value.toObject();
            if(!value.isObject()||cfg.size()>32)return reject(QStringLiteral("设备参数结构无效"));
            for(auto it=cfg.begin();it!=cfg.end();++it){
                const auto profile=incoming.device(it.key());
                if(!profile||!it.value().isObject())
                    return reject(QStringLiteral("设备参数包含未知标识或无效字段"));
                // Reject malformed persisted values before resetIdleWorkspace
                // or any UI/device replacement. This is pure JSON validation
                // even when this build lacks the corresponding adapter.
                const auto settings=it.value().toObject();
                QString reason;
                if((profile->kind==DeviceKind::Zlg200U&&!parseWorkspaceCanFormat(settings,nullptr,&reason))||
                   (profile->kind==DeviceKind::Serial&&!parseWorkspaceSerialFormat(settings,nullptr,&reason)))
                    return reject(QStringLiteral("设备 %1 参数无效；未改变当前工程：%2").arg(profile->label,reason));
            }
        }
        if(inputObject.contains("namedLayouts")){
            const auto layoutMap=inputObject.value("namedLayouts");
            if(!layoutMap.isObject()||layoutMap.toObject().size()>8)return reject(QStringLiteral("命名布局结构或数量无效"));
            const auto entries=layoutMap.toObject();
            for(auto it=entries.begin();it!=entries.end();++it){
                const auto entry=it.value().toObject();
                if(!it.value().isObject()||it.key().isEmpty()||it.key().size()>40||
                   !decodeProjectState(entry.value("layout"),65536,nullptr,true)||
                   !entry.value("view").isString()||!entry.value("timeline").isBool()||
                   (entry.contains("topologyChanged")&&!entry.value("topologyChanged").isBool()))
                    return reject(QStringLiteral("命名布局内容无效；未改变当前工作区"));
                if(entry.contains("presentation")&&!validateWorkspacePresentation(entry.value("presentation"),incoming,true,error))
                    return false;
            }
        }
    }
    // This is the last preflight: reset only an idle normal scene. If a
    // source not represented in the project is still active, fail closed.
    if(deviceFirst_&&!hub_->resetIdleWorkspace()){
        if(error)*error=QStringLiteral("当前仍有活动数据源或会话，不能载入工程");
        return false;
    }
    stopTx();
    if (canDevicePanel_)
        canDevicePanel_->resetSafetyState();
#ifdef RADARDESK_HAVE_SERIALPORT
    if (serialPanel_)
        serialPanel_->closePort();
#endif
    triggerPanel_->resetScene();
    if (!deviceFirst_) showTrace();
    auto o = doc.object();
    restoring_ = true;
    if (deviceFirst_) { replaceWorkspaceRegistry(incoming); restoreWorkspaceDeviceSettings(o.value("deviceSettings").toObject()); }
    else {
    for (auto *d : extraDocks_) {
        removeDockWidget(d);
        delete d;
    }
    extraDocks_.clear();
    logCount_ = consoleCount_ = 1;
    for (const auto &v : o["extraDocks"].toArray()) {
        auto s = v.isObject() ? v.toObject().value("id").toString() : v.toString();
        const QString title = v.isObject() ? v.toObject().value("title").toString().left(80) : QString();
        if (extraDocks_.size() >= 10)
            break;
        if (findChild<QDockWidget *>(s))
            continue;
        if (s.startsWith("logDock")) {
            bool ok = false;
            int n = s.mid(7).toInt(&ok);
            if (ok && n > 1 && n < 100) {
                logCount_ = qMax(logCount_, n);
                extraDocks_.append(
                    addTerminal("log", s, title.isEmpty() ? QStringLiteral("CAN Log #%1").arg(n) : title));
            }
        } else if (s.startsWith("consoleDock")) {
            bool ok = false;
            int n = s.mid(11).toInt(&ok);
            if (ok && n > 1 && n < 100) {
                consoleCount_ = qMax(consoleCount_, n);
                extraDocks_.append(addTerminal(
                    "console", s, title.isEmpty() ? QStringLiteral("CAN Console #%1").arg(n) : title));
            }
        }
    }
    }
    namedLayouts_ = QJsonObject();
    const auto layouts = o.value("namedLayouts").toObject();
    for (auto it = layouts.begin(); it != layouts.end() && namedLayouts_.size() < 8; ++it) {
        const auto name = it.key();
        const auto entry = it.value().toObject();
        const auto raw = entry.value("layout").toString();
        const auto view = entry.value("view").toString();
        if (name.trimmed() != name || name.isEmpty() || name.size() > 40 || name.contains(QChar(0)) ||
            raw.size() > 90000 || QByteArray::fromBase64(raw.toLatin1()).isEmpty() ||
            QByteArray::fromBase64(raw.toLatin1()).size() > 65536 ||
            (!deviceFirst_ && !QStringList{"trace", "tx", "scope", "dbc", "sessions", "stats"}.contains(view)))
            continue;
        QJsonObject retained{{"layout",raw},{"view",view},{"timeline",entry.value("timeline").toBool()}};
        if(deviceFirst_&&version==5&&entry.value("presentation").isObject()){
            retained["presentation"]=entry.value("presentation");
            retained["topologyChanged"]=entry.value("topologyChanged").toBool();
        }else if(deviceFirst_&&entry.contains("topologyChanged"))retained["topologyChanged"]=entry.value("topologyChanged").toBool();
        namedLayouts_[name]=retained;
    }
    workspaceName_ = o["workspace"].toString("daily");
    if (!QStringList{"daily", "fault", "dual", "signal", "measurement"}.contains(workspaceName_) &&
        !(workspaceName_.startsWith("custom:") && namedLayouts_.contains(workspaceName_.mid(7))))
        workspaceName_ = "daily";
    if (deviceFirst_ && !workspaceName_.startsWith("custom:")) workspaceName_ = "device";
    refreshWorkspaceList();
    if (!deviceFirst_) { setWorkspace(workspaceName_); showTrace(); }
    const QJsonObject presentation=deviceFirst_?o.value("workspacePresentation").toObject():QJsonObject();
    if(deviceFirst_){
        if(!presentation.isEmpty())prepareWorkspacePresentation(presentation);
        else {
            const auto settings=o.value("managedViewSettings").toObject();
            for(const auto &v:registry_.views()){
                const auto config=settings.value(v.id).toObject();
                if(config.value("dockPrimary").toBool())placeWorkspaceMainView(v.id,true);
            }
        }
    }
    // Project docking is portable; retain the current outer window and monitor.
    // Restoring the recorded desktop geometry on another monitor can shrink the
    // viewport and make otherwise valid terminal splits overlap.
    const auto layout = QByteArray::fromBase64(o["layout"].toString().toLatin1());
    if (!layout.isEmpty() && layout.size() < 524288 && !restoreState(layout, 2) && !defaultLayout_.isEmpty())
        restoreState(defaultLayout_, 2);
    if (deviceFirst_) hideUnregisteredDocks();
    ensureActivityRail();
    if (o["trace"].isObject())
        trace_->applyConfig(o["trace"].toObject());
    if(timelineAction_&&(!deviceFirst_||presentation.isEmpty())){
        const bool allowed=!deviceFirst_||std::any_of(registry_.views().cbegin(),registry_.views().cend(),[](const ViewProfile &v){return v.kind==ViewKind::Timeline;});
        timelineAction_->setChecked(allowed&&o["timelineVisible"].toBool(!deviceFirst_&&height()>=860));
    }
    // One precedence rule for all supported project versions: a channel's
    // explicit value (including an empty string) beats the legacy CAN0 aliases.
    // Resolve relatives against the opened project, not the process directory.
    auto tc = o.value("tx").toObject();
    auto maps = tc.value("dbcPaths").toObject();
    if (!maps.contains("CAN0")) {
        const auto legacy = tc.contains("dbcPath") ? tc.value("dbcPath") : o.value("dbc");
        maps["CAN0"] = legacy.isUndefined() ? QJsonValue(QString()) : legacy;
    }
    if (!maps.contains("CAN1"))
        maps["CAN1"] = QString();
    tc["dbcPaths"] = maps;
    tx_->applyConfig(tc, QFileInfo(path).absoluteDir().absolutePath());
    dbcPath_ = tx_->dbcPath();
    QStringList failedDbc;
    for (const auto &channel : {QStringLiteral("CAN0"), QStringLiteral("CAN1")}) {
        const auto problem = tx_->dbcLoadError(channel);
        if (problem.isEmpty()) continue;
        failedDbc.append(channel);
        appendDiagnostic(QStringLiteral("工程 DBC 映射加载失败 · %1：%2 · %3")
                             .arg(channel, tx_->configuredDbcPath(channel), problem));
    }
    if(deviceFirst_&&!std::any_of(registry_.views().cbegin(),registry_.views().cend(),[](const ViewProfile &p){return p.kind==ViewKind::Tx;}))
        tx_->clearWorkspaceDrafts(); // DBC maps remain project-level; removed TX jobs are not resurrected.
    const QJsonObject terms = o["terminals"].toObject();
    for (auto *d : findChildren<QDockWidget *>())
        if (auto *panel = terminalForDock(d))
            if (terms.value(d->objectName()).isObject())
                panel->applyConfig(terms.value(d->objectName()).toObject());
    if(deviceFirst_){
        syncWorkspaceViewSettings(o["managedViewSettings"].toObject(),presentation.isEmpty());
        if(!presentation.isEmpty())applyWorkspacePresentation(presentation);
        hideUnregisteredDocks();
        refreshWorkspaceBindings();
    }
    bookmarks_.clear();
    const auto base = QFileInfo(path).absoluteDir();
    const auto localReference = [&](const QString &p) -> QString {
        if (p.size() > 2048 || !localPathShape(p))
            return {};
        // Explicit path only; no file access or auto-opening here.
        return QDir::isAbsolutePath(p) ? QDir::cleanPath(p) : base.absoluteFilePath(p);
    };
    if (version >= 3) {
        for (const auto &v : o["bookmarksV3"].toArray()) {
            if (bookmarks_.size() >= 500)
                break;
            const auto m = v.toObject();
            bool seqOk = false, timeOk = false;
            const auto seq = m["seq"].toString().toULongLong(&seqOk);
            const auto ns = m["monoNs"].toString().toLongLong(&timeOk);
            const auto file = localReference(m["file"].toString());
            if (seqOk && seq && timeOk && ns >= 0 && !file.isEmpty()) {
                const auto id = m["sourceView"].toString();
                const bool missing = m["sourceViewRemoved"].toBool() ||
                                     (!id.isEmpty() && !isBookmarkView(id));
                bookmarks_.append(Bookmark{
                    seq, ns, file, m["label"].toString().left(128), 0, isBookmarkView(id) ? id : QString(),
                    missing, QByteArray::fromHex(m.value("recordSha256").toString().toLatin1())});
            }
        }
    } else {
        const auto legacyFile = localReference(o["markSession"].toString());
        const auto times = o["markerTimes"].toObject();
        for (const auto &v : o["bookmarks"].toArray()) {
            if (bookmarks_.size() >= 500)
                break;
            bool seqOk = false, timeOk = false;
            const auto seq = v.toString().toULongLong(&seqOk);
            const auto ns = times[v.toString()].toString().toLongLong(&timeOk);
            if (seqOk && seq && timeOk && ns >= 0 && !legacyFile.isEmpty())
                bookmarks_.append(
                    Bookmark{seq, ns, legacyFile, QStringLiteral("旧版书签"), 0, {}, false, {}});
        }
    }
    referencedRecordPath_ = localReference(o["recordPath"].toString());
    // Project load never opens an archived recording or relabels live event IDs.
    recordPath_.clear();
    liveRecordPath_.clear();
    recordScene_ = recordStartSeq_ = recordEndSeq_ = 0;
    activateBookmarks();
    watches_.clear();
    watchProgress_.clear();
    scope_->clear();
    for (const auto &v : o["watches"].toArray()) {
        if (watches_.size() >= 16)
            break;
        const auto y = v.toObject();
        bool ok = false;
        auto id = y.value("id").toString().toUInt(&ok);
        const auto ch = y.value("channel").toString();
        const auto name = y.value("signal").toString().left(128);
        const bool ext = y.value("extended").toBool();
        if (ok && id <= (ext ? 0x1fffffffU : 0x7ffU) && (ch == "CAN0" || ch == "CAN1") && !name.isEmpty() &&
            !std::any_of(watches_.cbegin(), watches_.cend(), [&](const Watch &w) {
                return w.channel == ch && w.id == id && w.extended == ext && w.signalName == name;
            })) {
            Watch w;
            w.channel = ch;
            w.id = id;
            w.extended = ext;
            w.signalName = name;
            w.value = QStringLiteral("—");
            w.status = QStringLiteral("等待事件");
            watches_.append(w);
        }
    }
    syncScopeSeries();
    scope_->applyConfig(o["scope"].toObject());
    updateWatches(hub_->snapshot(), -1, true);
    refreshWatchTable();
    QString ruleError;
    if (!triggerPanel_->applyConfig(o["faultRules"].toObject(), &ruleError))
        appendDiagnostic(QStringLiteral("被动规则配置无效（保持关闭）：") + ruleError);
    projectPath_ = QFileInfo(path).absoluteFilePath();
    restoring_ = false;
    updateTree();
    updateTimeline();
    refreshState();
    if(deviceFirst_)selectVisibleWorkspaceView(presentation.isEmpty()?o["primaryView"].toString():presentation.value("selected").toString(),true);
    else setPrimaryView(o["primaryView"].toString());
    const auto restoredMessage = deviceFirst_ && version < 5
        ? QStringLiteral("旧版工程已迁移；设备为空，控件未绑定。")
        : QStringLiteral("工程已恢复；不自动打开真实 CAN/串口，不恢复 TX 或自动规则。");
    statusBar()->showMessage(
        (failedDbc.isEmpty() ? restoredMessage
                             : QStringLiteral("工程部分恢复；%1 DBC 映射加载失败，所列通道无有效解码，DBC 草稿需复核。不自动连接设备或恢复 TX。").arg(failedDbc.join("、"))) +
            (o["watches"].toArray().size() > 16 ? QStringLiteral(" 仅恢复前16个信号。") : QString()),
        5500);
    return true;
}

void MainWindow::addReplayPlayAction(QMenu *sessionMenu) {
    replayPlayAction_ = sessionMenu->addAction(QStringLiteral("播放 / 暂停回放"), this,
                                               &MainWindow::toggleReplayPlayback);
    replayPlayAction_->setObjectName("playPauseReplayAction");
    replayPlayAction_->setShortcut(QKeySequence("Ctrl+Shift+P"));
    replayPlayAction_->setEnabled(canToggleReplayPlayback());
}
bool MainWindow::canToggleReplayPlayback() const {
    return hub_ && hub_->replayMode() && hub_->replayArchive() && hub_->replayDurationNs() > 0 &&
           !replayOpening_ && !replaySeeking_ && !replayFinding_ && pendingReplaySeek_ < 0 &&
           (!replaySlider_ || !replaySlider_->isSliderDown());
}
void MainWindow::toggleReplayPlayback() {
    if (!canToggleReplayPlayback()) return;
    // An accepted explicit Play/Pause is newer than a queued Curve seek.
    // A blocked command neither changes playback nor supersedes navigation.
    ++replayNavigationIntent_;
    if (hub_->replayPlaying()) hub_->pauseReplay();
    else hub_->playReplay();
    updateReplayControls();
}
void MainWindow::buildReplayControls(QVBoxLayout *layout, QWidget *parent) {
    auto *transport = new ReplayTransportStrip(parent);
    replayBar_ = transport;
    playReplay_ = transport->playPause();
    previousMarker_ = transport->previousMarker();
    nextMarker_ = transport->nextMarker();
    replaySlider_ = transport->positionSlider();
    replaySpeed_ = transport->speedBox();
    exportCsv_ = transport->exportButton();
    layout->addWidget(replayBar_);
    replayBar_->hide();
    connect(playReplay_, &QPushButton::clicked, this, &MainWindow::toggleReplayPlayback);
    connect(replaySpeed_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { hub_->setReplaySpeed(replaySpeed_->currentData().toDouble()); });
    const auto target = [this](int v) {
        return qint64(static_cast<long double>(hub_->replayDurationNs()) * v / 10000.0L);
    };
    auto seek = [this] {
        if (!hub_->replayMode() || pendingReplaySeek_ < 0 || replaySeeking_ || replayOpening_ || replayFinding_)
            return;
        const qint64 pos = pendingReplaySeek_;
        pendingReplaySeek_ = -1;
        if (pos != hub_->replayPositionNs() || !hub_->replayCursorIndexConfirmed()) {
            // Exact ordinal navigation may intentionally stop within this
            // displayed time. An explicit ordinary time request still means
            // the complete inclusive time prefix, even at the same value.
            QString error;
            if (!seekReplayAt(pos, &error))
                statusBar()->showMessage(replaySeekNotice(hub_, error), 6000);
        }
        updateReplayControls();
    };
    replaySeekDebounce_ = new QTimer(this);
    replaySeekDebounce_->setSingleShot(true);
    replaySeekDebounce_->setInterval(85);
    connect(replaySeekDebounce_, &QTimer::timeout, this, seek);
    connect(replaySlider_, &QSlider::sliderPressed, this, [this] {
        if (hub_->replayMode() && !replaySeeking_ && !replayOpening_ && !replayFinding_) {
            ++replayNavigationIntent_;
            replaySeekDebounce_->stop();
            pendingReplaySeek_ = -1;
            hub_->pauseReplay();
            updateReplayControls();
        }
    });
    connect(replaySlider_, &QSlider::sliderReleased, this, [this, target, seek] {
        if (!hub_->replayMode() || !hub_->replayArchive() || hub_->replayDurationNs()<=0 ||
                replaySeeking_ || replayOpening_ || replayFinding_) return;
        replaySeekDebounce_->stop();
        pendingReplaySeek_ = target(replaySlider_->value());
        seek();
    });
    const auto requestPosition = [this, target, transport](int v) {
        if (!hub_->replayMode() || !hub_->replayArchive() || hub_->replayDurationNs()<=0 ||
                replaySeeking_ || replayOpening_ || replayFinding_) return;
        ++replayNavigationIntent_;
        const qint64 pos = target(v);
        transport->setTime(pos, hub_->replayDurationNs());
        if (!replaySlider_->isSliderDown()) {
            // Snapshot the requested time before periodic UI refresh can
            // reposition the slider; rapid keyboard/wheel changes coalesce.
            pendingReplaySeek_ = pos;
            hub_->pauseReplay();
            updateReplayControls();
            replaySeekDebounce_->start();
        }
    };
    connect(replaySlider_, &QSlider::valueChanged, this, requestPosition);
    connect(replaySlider_, &QSlider::actionTriggered, this, [this, requestPosition](int action) {
        // Home/End at an unchanged numeric endpoint normally needs no work.
        // With a deliberately incomplete same-time ordinal prefix, the
        // unchanged explicit time command is still meaningful.
        if ((action==QAbstractSlider::SliderToMinimum || action==QAbstractSlider::SliderToMaximum) &&
                !replaySlider_->isSliderDown() && replaySlider_->sliderPosition()==replaySlider_->value() &&
                hub_->replayMode() && !hub_->replayCursorIndexConfirmed())
            requestPosition(replaySlider_->value());
    });
    connect(previousMarker_, &QPushButton::clicked, this, [this] { markerStep(-1); });
    connect(nextMarker_, &QPushButton::clicked, this, [this] { markerStep(1); });
    connect(exportCsv_, &QPushButton::clicked, this, &MainWindow::exportSession);
}
void MainWindow::updateReplayControls() {
    const bool canExport = hasCsvSource();
    if (sessionCsvAction_) sessionCsvAction_->setEnabled(canExport);
    if (!replayBar_ || !timeline_)
        return;
    const bool on = hub_->replayMode();
    auto *transport = static_cast<ReplayTransportStrip *>(replayBar_);
    transport->setReplayActive(on, canExport);
    const bool canPlay = canToggleReplayPlayback();
    playReplay_->setEnabled(canPlay);
    if (replayPlayAction_) replayPlayAction_->setEnabled(canPlay);
    const bool timeAvailable = on && hub_->replayArchive() && hub_->replayDurationNs() > 0;
    // The modal read dialog blocks gestures; do not disable a valid slider
    // just for that transient state and lose its native keyboard focus.
    replaySlider_->setEnabled(timeAvailable);
    replaySpeed_->setEnabled(timeAvailable);
    if (archiveSearchAction_) archiveSearchAction_->setEnabled(canSearchReplayArchive());
    replayBar_->setVisible(on && (deviceFirst_ || !txFocus_));
    if (!on) {
        pendingReplaySeek_ = -1;
        if (replaySeekDebounce_) replaySeekDebounce_->stop();
        return;
    }
    const bool validArchive = bool(hub_->replayArchive());
    const bool staticArchive = validArchive && !timeAvailable;
    const auto playExplanation = staticArchive
        ? QStringLiteral("档案事件具有同一时标，无需推进时间；可直接浏览报文、查找原始帧或定位书签。")
        : !validArchive ? QStringLiteral("回放记录已失效；请退出后重新打开已验证的原始记录。")
        : !canPlay ? QStringLiteral("等待当前位置确认或回放读取完成。")
        : QStringLiteral("播放或暂停历史记录（Ctrl+Shift+P）");
    if (playReplay_->toolTip() != playExplanation) {
        playReplay_->setToolTip(playExplanation);
        playReplay_->setAccessibleName(playExplanation);
        if (replayPlayAction_) replayPlayAction_->setStatusTip(playExplanation);
    }
    playReplay_->setText(staticArchive ? QStringLiteral("静态")
                             : !validArchive ? QStringLiteral("失效")
                             : hub_->replayPlaying() ? QStringLiteral("暂停") : QStringLiteral("播放"));
    const qint64 dur = hub_->replayDurationNs(), pos = hub_->replayPositionNs();
    const auto metadata = hub_->replayConfig();
    const auto title = metadata.value("workspace").toString();
    const QString sessionTip = hub_->replayDeclaredLosses().recoveredPrefix
        ? QStringLiteral("恢复前缀；原记录完整性和原始丢失未知，新校验仅覆盖派生数据。")
        : title.isEmpty() ? QStringLiteral("只读回放；会话未保存工程配置")
                          : QStringLiteral("会话工作区：%1；仅展示元数据，未应用设备/发送配置").arg(title);
    const auto replayTip = sessionTip + replayDbcTooltip_;
    if (replayBar_->toolTip() != replayTip) replayBar_->setToolTip(replayTip);
    if (!replaySlider_->isSliderDown() && pendingReplaySeek_ < 0 && !replaySeeking_) {
        QSignalBlocker block(replaySlider_);
        replaySlider_->setValue(dur > 0 ? qBound(0, int(static_cast<long double>(pos) * 10000 / dur), 10000)
                                        : 0);
        transport->setTime(pos, dur);
    }
    const auto neighbors = bookmarkNeighbors();
    transport->setBookmarkTargets(neighbors.previous, neighbors.next, sceneGeneration_, selected_);
    const int n = replaySpeed_->findData(hub_->replaySpeed());
    if (n >= 0) {
        QSignalBlocker b(replaySpeed_);
        replaySpeed_->setCurrentIndex(n);
    }
}
void MainWindow::exportSession() {
    if (replayFaultTaskActive()) {
        statusBar()->showMessage(QStringLiteral("片段正在导出，请先完成或取消。"), 4000);
        return;
    }
    if (property("csvExportInProgress").toBool() || property("recoveryInProgress").toBool()) {
        statusBar()->showMessage(property("csvExportInProgress").toBool()
            ? QStringLiteral("已有 CSV 导出正在进行，请在进度窗口查看或取消。")
            : QStringLiteral("正在恢复中断记录，请先完成或取消这项任务。"), 4000);
        return;
    }
    if (!hasCsvSource()) {
        statusBar()->showMessage(QStringLiteral("回放来源已失效，请重新打开并校验后再导出 CSV。"), 5000);
        return;
    }
    const QPointer<MainWindow> owner(this);
    const bool replay = hub_->replayMode();
    const auto archive = hub_->replayArchive();
    const auto scene = sceneGeneration_;
    LocalFileWorkWatch guard;
    guard.owner = this;
    qApp->installEventFilter(&guard);
    connect(this, &QObject::destroyed, &guard, [&] { guard.invalidate(); });
    connect(qApp, &QCoreApplication::aboutToQuit, &guard, [&] { guard.invalidate(); });
    connect(hub_, &EventHub::reset, &guard, [&] { guard.invalidate(); });
    setProperty("csvExportInProgress", true);
    connect(&guard, &QObject::destroyed, this, [owner] {
        if (owner)
            owner->setProperty("csvExportInProgress", false);
    });
    const auto current = [&] {
        return owner && !guard.invalid.load() && scene == owner->sceneGeneration_ &&
               replay == owner->hub_->replayMode() && archive == owner->hub_->replayArchive();
    };
    QString path;
    {
        QFileDialog picker(nullptr, replay
                                        ? QStringLiteral("导出完整离线会话 CSV（不改变原始记录）")
                                        : QStringLiteral("导出当前有界内存历史 CSV（完整原始流请使用记录）"));
        if (qApp->property("radarTestMode").toBool())
            picker.setOption(QFileDialog::DontUseNativeDialog);
        picker.setOption(QFileDialog::DontConfirmOverwrite); // no overwrite operation exists
        picker.setAcceptMode(QFileDialog::AcceptSave);
        picker.setNameFilter(QStringLiteral("CSV (*.csv)"));
        picker.selectFile(QStringLiteral("CanDesk_trace.csv"));
        makeTransient(picker, this);
        guard.picker = &picker;
        if (picker.exec() == QDialog::Accepted && !picker.selectedFiles().isEmpty())
            path = picker.selectedFiles().first();
    }
    if (path.isEmpty() || !current())
        return;
    QString error;
    bool ok = false, cancelled = false;
    if (replay) {
        QTemporaryFile stage;
        if (archive && EventHub::beginReplayCsv(path, stage, &error)) {
            const int fd = stage.handle();
            ok = runReplayWork<bool>(
                this,
                QStringLiteral(
                    "正在导出已校验的完整记录。你可以继续使用工作台。\n取消或切换会话不会生成新 CSV；导出不会改动原记录。"),
                [archive, fd](QString *why, EventHub::ReplayCancel cancel,
                              EventHub::ReplayProgress progress) {
                    return EventHub::writeReplayCsv(archive, fd, why, std::move(cancel), std::move(progress));
                },
                &error, &cancelled, &guard.invalid);
            if (!owner)
                return;
            // GUI thread is the sole publisher. No event loop or callback runs between this gate and commit.
            if (ok && current())
                ok = EventHub::publishReplayCsv(stage, path, &error);
            else if (!current()) {
                ok = false;
                cancelled = true;
            }
        } else if (error.isEmpty()) {
            error = QStringLiteral("原始记录已失效，请重新打开并校验。");
        }
    } else {
        ok = hub_->exportCsv(path, &error); // bounded live history; never export a later scene
    }
    if (!owner)
        return;
    if (cancelled) {
        if (owner->isVisible())
            owner->statusBar()->showMessage(QStringLiteral("已取消导出。没有生成新 CSV，也没有改动已有文件。"), 5000);
    } else if (!ok) {
        QMessageBox::warning(owner, QStringLiteral("CSV 导出失败"), error);
    } else {
        owner->statusBar()->showMessage(QStringLiteral("CSV 导出完成，未改变原始会话"), 5000);
    }
}
QJsonObject MainWindow::recordingMetadata() const {
    QJsonObject terms;
    for (auto *d : findChildren<QDockWidget *>())
        if (auto *t = terminalForDock(d)) {
            auto config = t->config();
            config.remove("filter");
            terms.insert(d->objectName(), config);
        }
    QJsonObject maps;
    for (const QString &ch : QStringList{"CAN0", "CAN1"})
        maps[ch] = tx_->databaseForChannel(ch) ? QStringLiteral("mapped") : QStringLiteral("unmapped");
    QJsonObject metadata{
        {"workspace", workspaceName_},
        {"project", QFileInfo(projectPath_).completeBaseName()},
        {"productVersion", QStringLiteral(RADARDESK_VERSION)},
        {"canMode", hub_->externalCanActive() ? (hub_->externalCanTxMode() ? QStringLiteral("physical-active") : QStringLiteral("physical-rx")) : (deviceFirst_ ? QStringLiteral("offline") : QStringLiteral("mock"))},
        {"profiles", terms},
        {"dbcChannels", maps},
        {"dbcProvenanceAtStart", writeDbcStartMappings({{
            dbcStartFingerprint(tx_->databaseForChannel(QStringLiteral("CAN0"))),
            dbcStartFingerprint(tx_->databaseForChannel(QStringLiteral("CAN1")))}})},
        {"trace", trace_->config()},
        {"txPermissionPersisted", false}};
    if (acceptanceOnly_ && !storyToken_.isEmpty())
        metadata["acceptance"] = QJsonObject{{"fixture", "CanDesk synthetic evidence walkthrough"},
                                             {"run", storyToken_},
                                             {"hardware", false}};
    return metadata;
}
void MainWindow::exportFaultWindow() {
    if (replayFaultTaskActive()) {
        statusBar()->showMessage(QStringLiteral("已有片段正在导出，可从“会话”菜单取消。"), 4000);
        return;
    }
    if (hub_->replayCanMode() == "imported-asc") {
        statusBar()->showMessage(QStringLiteral("外部 ASC 可导出 CSV，不生成伪装成本机录制的故障片段。"),
                                 5000);
        return;
    }
    if (selectedUnavailable_) {
        statusBar()->showMessage(QStringLiteral("书签原始事件未定位，请先打开匹配记录再导出故障片段。"),
                                 4000);
        return;
    }
    if (faultExportPending_) {
        statusBar()->showMessage(QStringLiteral("已有故障片段待写入，请等待后3秒采集完成"), 3500);
        return;
    }
    const auto es = hub_->snapshot();
    if (es.isEmpty()) {
        statusBar()->showMessage(QStringLiteral("当前没有可导出的原始事件"), 3500);
        return;
    }
    qint64 center = es.last().monoNs;
    bool found = selected_ == 0;
    for (const auto &e : es)
        if (e.seq == selected_) {
            center = e.monoNs;
            found = true;
            break;
        }
    if (!found && markerTimes_.contains(selected_)) {
        center = markerTimes_.value(selected_);
        found = true;
    }
    if (!found) {
        statusBar()->showMessage(QStringLiteral("所选事件已不在当前会话历史中，请选择可用事件"), 4500);
        return;
    }
    if (hub_->replayMode()) {
        exportReplayFaultWindow(center);
        return;
    }
    // Pin the request before the native picker enters a nested event loop.
    // Selecting another row does not retarget the export. Device replacement,
    // project changes or leaving the scene do invalidate the original request.
    const auto liveSerials = [this] {
        QMap<QString, quint64> ports;
#ifdef RADARDESK_HAVE_SERIALPORT
        if (serialPanel_)
            for (const auto &source : serialPanel_->activeSources())
                ports.insert(source, serialPanel_->sourceGeneration(source));
#endif
        return ports;
    };
    const auto ports = liveSerials();
    const auto canGeneration = hub_->externalCanGeneration();
    const auto wasReplay = hub_->replayMode();
    const auto wasMock = hub_->isMockRunning();
    const auto sameScene = [this, liveSerials, ports, canGeneration, wasReplay, wasMock,
                            generation = sceneGeneration_, rec = recordPath_, project = projectPath_] {
        return generation == sceneGeneration_ && rec == recordPath_ && project == projectPath_ &&
               wasReplay == hub_->replayMode() && wasMock == hub_->isMockRunning() &&
               canGeneration == hub_->externalCanGeneration() && ports == liveSerials();
    };
    const auto cancelChanged = [this] {
        statusBar()->showMessage(QStringLiteral("采集连接、会话或工程已切换，取消故障片段写入"), 5000);
    };
    constexpr qint64 postNs = 3000000000LL;
    const bool capturing = !wasReplay && (wasMock || canGeneration || !ports.isEmpty());
    const qint64 waitNs = capturing
        ? postNs - qBound<qint64>(0, es.last().monoNs - center, postNs) : 0;
    QElapsedTimer elapsed;
    elapsed.start();
    faultExportPending_ = true;
    const auto path =
        QFileDialog::getSaveFileName(this, QStringLiteral("导出原始故障片段（前5s/后3s，可用历史范围）"),
                                     QStringLiteral("CanDesk_fault_%1.jsonl")
                                         .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")),
                                     QStringLiteral("CanDesk trace (*.jsonl)"));
    if (path.isEmpty() || !sameScene()) {
        faultExportPending_ = false;
        if (!path.isEmpty()) cancelChanged();
        return;
    }
    // Time spent choosing the destination already counts towards the post-
    // trigger window. Round up; a coarse timer may otherwise fire early.
    const auto remainingNs = qMax<qint64>(0, waitNs - elapsed.nsecsElapsed());
    const int delay = int((remainingNs + 999999) / 1000000);
    statusBar()->showMessage(delay ? QStringLiteral("正在等待后3秒的可用事件，随后写入原始片段…")
                                   : QStringLiteral("正在导出可用原始故障片段…"),
                             qMax(3500, delay + 1000));
    QTimer::singleShot(delay, Qt::PreciseTimer, this, [this, path, center, sameScene, cancelChanged] {
        faultExportPending_ = false;
        if (!sameScene()) {
            cancelChanged();
            return;
        }
        QString error;
        if (!hub_->exportWindow(path, center, 5000000000LL, 3000000000LL, &error))
            QMessageBox::warning(this, QStringLiteral("原始片段导出失败"), error);
        else
            statusBar()->showMessage(
                QStringLiteral("故障片段已写入。文件元数据标明实际可用时间范围与可能的截断。"), 6500);
    });
}
void MainWindow::addFaultCancelAction(QMenu *menu) {
    // Both menu layouts use the same window-owned QAction. Rebuilding the
    // active menu must not leave cancellation attached to a hidden old menu.
    if (!cancelFaultWindow_) {
        cancelFaultWindow_ = new QAction(QStringLiteral("取消片段导出"), this);
        cancelFaultWindow_->setObjectName("cancelReplayFaultWindowAction");
        cancelFaultWindow_->setVisible(false);
    }
    menu->addAction(cancelFaultWindow_);
}
// Unlike live capture there is no three-second post-trigger wait: this
// source is immutable. Only the selected, already-indexed blocks are copied.
void MainWindow::exportReplayFaultWindow(qint64 center) {
    if (property("recoveryInProgress").toBool() || property("csvExportInProgress").toBool()) {
        statusBar()->showMessage(QStringLiteral("已有文件任务正在进行，请先完成或取消。"), 4000);
        return;
    }
    QString error;
    const auto archive = hub_->replayArchive();
    const auto frozen = hub_->captureReplayFaultWindowSource(&error);
    if (!frozen) {
        QMessageBox::warning(this, QStringLiteral("原始片段导出失败"), error);
        return;
    }
    const QPointer<MainWindow> owner(this);
    const auto request = ++faultWindowRequest_, scene = sceneGeneration_;
    const auto project = projectPath_, record = recordPath_;
    const auto canGeneration = hub_->externalCanGeneration();
    const bool mockRunning = hub_->isMockRunning();
    const auto serialGenerations = [owner] {
        QMap<QString, quint64> ports;
#ifdef RADARDESK_HAVE_SERIALPORT
        if (owner && owner->serialPanel_)
            for (const auto &source : owner->serialPanel_->activeSources())
                ports.insert(source, owner->serialPanel_->sourceGeneration(source));
#endif
        return ports;
    };
    const auto ports = serialGenerations();
    LocalFileWorkWatch guard;
    guard.owner = this;
    qApp->installEventFilter(&guard);
    connect(this, &QObject::destroyed, &guard, [&] { guard.invalidate(); });
    connect(qApp, &QCoreApplication::aboutToQuit, &guard, [&] { guard.invalidate(); });
    connect(hub_, &EventHub::reset, &guard, [&] { guard.invalidate(); });
    connect(cancelFaultWindow_, &QAction::triggered, &guard, [&] { guard.invalidate(); });
    connect(&guard, &QObject::destroyed, qApp, [owner, request] {
        // All private stages declared below have already been destroyed.
        if (owner && owner->faultWindowRequest_ == request) {
            const QPointer<QAction> action = owner->cancelFaultWindow_;
            owner->setProperty("faultWindowInProgress", false);
            if (action) action->setVisible(false);
        }
        qApp->setProperty("radarReplayFaultFileActive", false);
    });
    // Install unwind handling before exposing any synchronously observable UI state.
    qApp->setProperty("radarReplayFaultFileActive", true);
    if (!owner) return;
    owner->setProperty("faultWindowInProgress", true);
    if (!owner) return;
    owner->cancelFaultWindow_->setVisible(true);
    if (!owner || guard.invalid.load()) return;
    const auto current = [&] {
        return owner && !guard.invalid.load() && request == owner->faultWindowRequest_ &&
               scene == owner->sceneGeneration_ && project == owner->projectPath_ && record == owner->recordPath_ &&
               owner->hub_->replayMode() && archive == owner->hub_->replayArchive() &&
               canGeneration == owner->hub_->externalCanGeneration() && mockRunning == owner->hub_->isMockRunning() &&
               ports == serialGenerations();
    };
    QString path;
    {
        QFileDialog picker(nullptr, QStringLiteral("导出原始故障片段（前5s/后3s，可用历史范围）"));
        if (qApp->property("radarTestMode").toBool()) picker.setOption(QFileDialog::DontUseNativeDialog);
        picker.setOption(QFileDialog::DontConfirmOverwrite); // never offers replacement
        picker.setAcceptMode(QFileDialog::AcceptSave);
        picker.setNameFilter(QStringLiteral("CanDesk trace (*.jsonl)"));
        picker.selectFile(QStringLiteral("CanDesk_fault_%1.jsonl").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")));
        makeTransient(picker, this);
        guard.picker = &picker;
        if (picker.exec() == QDialog::Accepted && !picker.selectedFiles().isEmpty())
            path = picker.selectedFiles().first();
    }
    if (!current()) {
        if (owner && owner->isVisible())
            owner->statusBar()->showMessage(QStringLiteral("操作已取消或来源已切换，未导出故障片段。"), 5000);
        return;
    }
    if (path.isEmpty()) return;
    statusBar()->showMessage(QStringLiteral("正在导出可用原始故障片段…"));
    if (!current()) { // a status observer can cancel or close synchronously
        if (owner && owner->isVisible())
            owner->statusBar()->showMessage(QStringLiteral("已取消故障片段导出，没有生成新文件。"), 5000);
        return;
    }
    bool ok = false, cancelled = false;
    {
        QTemporaryFile stage;
        if (EventHub::beginFaultWindow(path, stage, &error)) {
            const int fd = stage.handle();
            ok = runReplayWork<bool>(this, QStringLiteral("正在写入并校验所选片段。你可以继续使用工作台；取消或切换会话不会发布文件。"),
                [frozen, fd, center](QString *why, EventHub::ReplayCancel stop, EventHub::ReplayProgress progress) {
                    // No C++ exception may escape QThread and terminate the
                    // process before the GUI joins and removes its private stage.
                    try {
                        return EventHub::writeFaultWindowStage(frozen, fd, center, 5000000000LL, 3000000000LL,
                                                              why, std::move(stop), std::move(progress));
                    } catch (const std::bad_alloc &) {
                        *why = QStringLiteral("内存不足，未发布故障片段。");
                    } catch (...) {
                        *why = QStringLiteral("片段导出意外中止，未发布新文件。");
                    }
                    return false;
                }, &error, &cancelled, &guard.invalid, FileProgress::FaultWindow);
            if (!owner) return;
            if (!current()) {
                cancelled = true;
                ok = false;
            } else if (ok) {
                // One GUI publisher: no callbacks between all scene/request,
                // on-disk revision checks and the atomic no-replace commit.
                ok = EventHub::publishFaultWindow(frozen, stage, path, &error);
            }
        }
    }
    // A completed publish cannot be retrospectively marked as cancelled.
    if (!owner) return;
    if (ok)
        owner->statusBar()->showMessage(QStringLiteral("故障片段已写入。文件元数据标明实际可用时间范围与可能的截断。"), 6500);
    else if (cancelled) {
        if (owner->isVisible())
            owner->statusBar()->showMessage(QStringLiteral("已取消故障片段导出，没有生成新文件。"), 5000);
    } else {
        // The next attempt must start a new visible status transition even if
        // this warning was dismissed. Do not leave "writing" after a failure.
        owner->statusBar()->showMessage(QStringLiteral("故障片段未保存。"), 6000);
        if (owner) QMessageBox::warning(owner, QStringLiteral("原始片段导出失败"), error);
    }
}
void MainWindow::cancelPendingReplaySeek() {
    if (pendingReplaySeek_ < 0) return;
    if (replaySeekDebounce_) replaySeekDebounce_->stop();
    pendingReplaySeek_ = -1;
    updateReplayControls();
}
MainWindow::MarkerLocation MainWindow::goMarker(quint64 seq) {
    if (replaySeeking_ || replayOpening_ || replayFinding_) return MarkerLocation::Cancelled;
    // Any earlier debounce or deferred curve request belongs to the previous
    // gesture, even when this bookmark is already in the raw cache.
    ++replayNavigationIntent_;
    cancelPendingReplaySeek();
    QString origin;
    bool originRemoved = false;
    if (deviceFirst_ && markerTimes_.contains(seq)) {
        for (const auto &mark : bookmarks_) {
            const bool current = bookmarkActive(mark);
            if (current && mark.seq == seq && mark.monoNs == markerTimes_.value(seq)) {
                origin = mark.viewId;
                originRemoved = mark.viewRemoved || (!origin.isEmpty() && !isBookmarkView(origin));
                break;
            }
        }
    }
    const auto locate = [this,seq,origin,originRemoved] {
        if (originRemoved) {
            chooseEvent(seq);
            statusBar()->showMessage(QStringLiteral("书签 #%1 的原始事件已定位；来源窗口已删除，未打开替代窗口").arg(seq), 5000);
        } else if (!origin.isEmpty()) {
            chooseEvent(seq);
            // A historical seek may refresh the workspace. Restore the same
            // instance at the end, retaining the current layout and binding.
            if (!isBookmarkView(origin)) return;
            showWorkspaceView(origin);
            const auto m = workspaceViews_.constFind(origin);
            const bool visible = m->trace ? m->trace->revealEvent(seq, false)
                               : m->terminal ? m->terminal->revealLine(seq) : true;
            if(freeWorkspaceMode_&&freeCanvas_)revealBookmarkSourceTitle(freeCanvas_,origin);
            selectedEventView_ = origin;
            if (!visible) statusBar()->showMessage(QStringLiteral("已打开书签来源窗口；事件 #%1 不在该窗口当前筛选、绑定或缓存中，未选择替代事件").arg(seq), 5500);
        } else if (!navigateExactCan(seq, false)) {
            // Old projects/marks lack window identity; retain event-only navigation.
            chooseEvent(seq);
        }
    };
    const auto find = [this, seq] {
        const auto time=hub_->retainedEventTime(seq);
        return time && (!markerTimes_.contains(seq)||markerTimes_.value(seq)==*time);
    };
    if (find()) {
        locate();
        return MarkerLocation::Cached;
    }
    QString exactFailure;
    if (hub_->replayMode() && markerTimes_.contains(seq)) {
        const auto originalTime=markerTimes_.value(seq);
        const auto ns = originalTime - hub_->replayStartNs();
        if (hub_->replayArchive() && ns >= 0 && ns <= hub_->replayDurationNs()) {
            const auto archive = hub_->replayArchive();
            const quint64 scene = sceneGeneration_;
            QString why;
            const auto result = seekExactReplayResult(seq, originalTime, &why);
            if(result==ReplaySeekResult::Missing) exactFailure=why;
            if (result == ReplaySeekResult::Cancelled) {
                // No prepared data was applied. Do not reopen a view or replace
                // the operator's actual selection with an unavailable bookmark.
                if (sceneGeneration_ == scene && hub_->replayArchive() == archive)
                    statusBar()->showMessage(QStringLiteral("已取消书签定位，保留当前选择"), 3500);
                return MarkerLocation::Cancelled;
            }
            if(result==ReplaySeekResult::Stale) return MarkerLocation::Cancelled;
            if(result==ReplaySeekResult::Failed && hub_->replayArchive()!=archive)
                return MarkerLocation::Unavailable; // a real integrity failure already cleared the invalid scene
            if (result == ReplaySeekResult::Applied && find()) {
                locate();
                return MarkerLocation::Sought;
            }
        }
    }
    if (!originRemoved && !origin.isEmpty() && isBookmarkView(origin))
        showWorkspaceView(origin); // still show the historical window, never invent a replacement row
    // Keep the requested bookmark identity, but clear every exact event selection.
    // A same sequence in a different scene/time must not be selected as a substitute.
    selected_ = seq;
    selectedUnavailable_ = true;
    terminalEvidenceSeq_ = nearbyAnchorSeq_ = 0;
    terminalEvidence_.clear();
    trace_->syncSharedCursor(0);
    trace_->selectSeq(0);
    if(deviceFirst_)for(const auto &v:workspaceViews_)if(v.trace && v.trace!=trace_){
        v.trace->syncSharedCursor(0);v.trace->selectSeq(0);
    }
    for (auto *panel : findChildren<TerminalPanel *>())
        panel->selectSeq(0);
    scope_->syncExternalEvent(0, -1);
    updateInspector();
    updateTimeline();
    refreshState();
    const auto message=exactFailure.isEmpty()
        ? QStringLiteral("书签 #%1：原始事件不在当前有界历史；请打开匹配的原始记录定位").arg(seq)
        : QStringLiteral("书签 #%1：%2；未选择替代帧").arg(seq).arg(exactFailure);
    statusBar()->showMessage(replaySeekNotice(hub_,message), 5500);
    return MarkerLocation::Unavailable;
}
MainWindow::BookmarkNeighbors MainWindow::bookmarkNeighbors() const {
    if (markers_.isEmpty() || !openingReplayPath_.isEmpty()) return {};
    // Only a truly unselected scene starts from either end. Do not substitute
    // the first/last bookmark for an unmarked row somewhere in the middle.
    if (!selected_) return {markers_.last(), markers_.first()};
    auto anchor = selectedUnavailable_ ? std::optional<qint64>{} : hub_->retainedEventTime(selected_);
    if (!anchor) {
        const auto it = markerTimes_.constFind(selected_);
        if (it == markerTimes_.cend()) return {}; // no original time left in this scene
        anchor = it.value();
    }
    // activateBookmarks sorts the active archive only, by (original time, sequence).
    // Equal timestamps therefore remain independently navigable.
    const auto key = std::make_pair(*anchor, selected_);
    const auto first = markers_.cbegin(), end = markers_.cend();
    auto it = std::lower_bound(first, end, key, [this](quint64 seq, const auto &key) {
        return std::make_pair(markerTimes_.value(seq), seq) < key;
    });
    const auto previous = it == first ? quint64(0) : *(it - 1);
    if (it != end && *it == selected_ && markerTimes_.value(*it) == *anchor) ++it;
    return {previous, it == end ? quint64(0) : *it};
}
void MainWindow::markerStep(int delta) {
    const auto neighbors = bookmarkNeighbors();
    const auto target = delta < 0 ? neighbors.previous : neighbors.next;
    if (target) goMarker(target);
}
void MainWindow::buildHealthDock() {
    healthDock_ = new QDockWidget(QStringLiteral("健康 · 队列 / 性能"), this);
    healthDock_->setObjectName("healthDock");
    healthDock_->setAllowedAreas(Qt::AllDockWidgetAreas);
    auto *panel = new QWidget(healthDock_);
    auto *l = new QVBoxLayout(panel);
    l->setContentsMargins(5, 5, 5, 5);
    l->setSpacing(5);
    auto *mockRow = new QWidget(panel);
    mockRow->setObjectName("mockHealthRateRow");
    auto *row = new QHBoxLayout(mockRow);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(new QLabel(QStringLiteral("Mock 目标帧/s"), mockRow));
    rateControl_ = new QSpinBox(mockRow);
    rateControl_->setObjectName("mockRateControl");
    rateControl_->setRange(1, 10000);
    rateControl_->setValue(qBound(1, hub_->mockRate(), 10000));
    rateControl_->setToolTip(QStringLiteral("仅后台模拟产生速率，不是实车总线带宽；超容量时明确计数。"));
    row->addWidget(rateControl_, 1);
    auto *apply = new QPushButton(QStringLiteral("应用"), mockRow);
    apply->setObjectName("applyMockRate");
    row->addWidget(apply);
    l->addWidget(mockRow);
    mockRow->setVisible(hub_->mockAllowed());
    rateControl_->setEnabled(hub_->mockAllowed());
    apply->setEnabled(hub_->mockAllowed());
    connect(apply, &QPushButton::clicked, this, [this] {
        if (!hub_->mockAllowed() || hub_->replayMode() || hub_->externalCanActive())
            return;
        hub_->setMockRate(rateControl_->value());
        appendDiagnostic(QStringLiteral("Mock 目标速率已设置为 %1 帧/s").arg(rateControl_->value()));
        refreshHealth();
    });
    healthView_ = new QTextBrowser(panel);
    healthView_->setObjectName("pipelineHealth");
    healthView_->setOpenExternalLinks(false);
    l->addWidget(healthView_, 2);
    l->addWidget(new QLabel(QStringLiteral("诊断消息（最多 200 行）"), panel));
    diagnosticLog_ = new QPlainTextEdit(panel);
    diagnosticLog_->setObjectName("diagnosticLog");
    diagnosticLog_->setReadOnly(true);
    diagnosticLog_->setMaximumBlockCount(200);
    l->addWidget(diagnosticLog_, 1);
    healthDock_->setWidget(panel);
    healthDock_->setMinimumWidth(270);
    addDockWidget(Qt::RightDockWidgetArea, healthDock_);
}
void MainWindow::appendDiagnostic(const QString &s) {
    if (!diagnosticLog_)
        return;
    diagnosticLog_->appendPlainText(QDateTime::currentDateTime().toString("HH:mm:ss") + "  " + s.left(1000));
}
void MainWindow::refreshHealth() {
    if (!healthView_)
        return;
    if (!hub_->replayMode() && healthClock_.isValid()) {
        bool change = false;
        const auto now = healthClock_.elapsed();
        for (auto &w : watches_)
            if (w.status == QStringLiteral("已更新") && now - w.wallMs > 3000) {
                w.status = QStringLiteral("3s 未更新");
                change = true;
            }
        if (change)
            refreshWatchTable();
    }
    const auto stats = hub_->health();
    const qint64 now = healthClock_.isValid() ? healthClock_.elapsed() : 0;
    if (hub_->replayMode()) {
        // A large seek/prefix is not a live input rate. Reset the UI-only
        // rate baseline, without changing any EventHub counters.
        measuredRate_ = 0;
        lastHealthMs_ = now;
        lastHealthAccepted_ = 0;
    } else if (now > lastHealthMs_ + 200) {
        if (stats.accepted >= lastHealthAccepted_)
            measuredRate_ =
                double(stats.accepted - lastHealthAccepted_) * 1000.0 / double(now - lastHealthMs_);
        else
            measuredRate_ = 0;
        lastHealthMs_ = now;
        lastHealthAccepted_ = stats.accepted;
    }
    const bool mockControls = hub_->mockAllowed() && !hub_->replayMode() && !hub_->externalCanActive();
    rateControl_->setEnabled(mockControls);
    if (auto *mockRow = findChild<QWidget *>("mockHealthRateRow"))
        mockRow->setVisible(mockControls);
    if (auto *apply = findChild<QPushButton *>("applyMockRate"))
        apply->setEnabled(mockControls);
    auto size = [](qint64 b) { return QString::number(double(b) / 1048576, 'f', 2) + " MiB"; };
    const auto &p = theme::tokens();
    auto row = [&p](const QString &k, const QString &v, const QString &color = QString()) {
        return QStringLiteral("<tr><td style='padding:5px 2px;color:%1;border-bottom:1px solid "
                              "%2'>%3</td><td style='padding:5px 2px;border-bottom:1px solid "
                              "%2;color:%4;font-family:monospace'><b>%5</b></td></tr>")
            .arg(p.secondary.name(), p.line.name(), html(k), color.isEmpty() ? p.text.name() : color,
                 html(v));
    };
    if (hub_->replayMode()) {
        const auto declared = hub_->replaySourceSessionLosses();
        QString out =
            QStringLiteral(
                "<body style='color:%1'><h3 style='margin:3px 0 7px;color:%1'>回放健康 · 只读</h3>"
                "<p style='background:%2;color:%3;padding:6px'>%4<br/>入口 / 显示 / 记录：%5</p>"
                "<table width='100%' cellspacing='0'>")
                .arg(p.text.name(), p.infoFill.name(), p.infoText.name(),
                     html(replay_health::origin(hub_, declared)), html(replay_health::compact(declared)));
        out += row(QStringLiteral("档案事件总量"), declared.archiveAvailable
                                                       ? QString::number(hub_->replayArchiveEventCount())
                                                       : QStringLiteral("未知"));
        out +=
            row(QStringLiteral("当前回放分发前缀（条）"),
                declared.archiveAvailable
                    ? QString::number(hub_->replayCursorIndex()) +
                          (hub_->replayCursorIndexConfirmed() ? QString() : QStringLiteral(" · 尚未确认当前时标的完整档案前缀"))
                    : QStringLiteral("不可核验"));
        const auto value = [&](const std::optional<quint64> &n) { return replay_health::number(n); };
        const auto color = [&](const std::optional<quint64> &n) {
            return n && *n ? p.warningText.name() : QString();
        };
        out += row(QStringLiteral("声明入口丢弃"), value(declared.ingress), color(declared.ingress));
        out += row(QStringLiteral("声明显示丢弃"), value(declared.display), color(declared.display));
        out += row(QStringLiteral("声明记录丢弃"), value(declared.record), color(declared.record));
        if (declared.faultWindow)
            out += row(QStringLiteral("本次片段写入丢弃"), value(hub_->replayDeclaredLosses().record));
        if (hub_->replayCanMode().startsWith("physical-"))
            out += row(QStringLiteral("声明 ZLG 软件丢弃（入口子集）"), value(declared.externalCan),
                       color(declared.externalCan));
        out +=
            QStringLiteral("</table><h4>当前回放缓存（非源端采集）</h4><table width='100%' cellspacing='0'>");
        out += row(QStringLiteral("当前历史缓存"), size(stats.historyBytes));
        out += row(QStringLiteral("累计历史裁剪（含定位重建）"), declared.archiveAvailable
                                                                     ? QString::number(stats.historyEvicted)
                                                                     : QStringLiteral("源失效，非完整观测"));
        out += row(QStringLiteral("当前待显示队列"), QString::number(stats.displayDepth));
        out += row(QStringLiteral("当前记录器"), QStringLiteral("未录制 · 原档只读"));
        out += row(QStringLiteral("当前 TX 队列 / 权限"), QStringLiteral("%1 / 禁止发送").arg(stats.txDepth));
        out += QStringLiteral(
                   "</table><p "
                   "style='background:%1;color:%2;padding:6px'>未知不是零；原档声明与当前回放缓存不同，"
                   "都不代表物理总线负载、设备丢帧或源记录完整性。定位重建可增加历史裁剪计数，不意味着新接收"
                   "丢包。"
                   "</p></body>")
                   .arg(p.warningFill.name(), p.warningText.name());
        if (lastHealthHtml_ != out &&
            (deviceFirst_ ? workspaceKindVisible(ViewKind::Health) : healthDock_->isVisible())) {
            lastHealthHtml_ = out;
            healthView_->setHtml(out);
        }
        return;
    }
    QString out =
        QStringLiteral("<body style='color:%1'><h3 style='margin:3px 0 7px;color:%1'>后台采集与记录</h3><p "
                       "style='background:%2;color:%3;padding:6px'>%4 · 主机近期开收 %5 事件/s</p><table "
                       "width='100%' cellspacing='0'>")
            .arg(p.text.name(), p.infoFill.name(), p.infoText.name(),
                 hub_->externalCanActive() ? (!canDevicePanel_ || !canDevicePanel_->isReceiving()
                                                   ? QStringLiteral("ZLG 占用 · 尚未确认接收")
                                                   : hub_->externalCanTxMode() ? QStringLiteral("ZLG 正常模式")
                                                                               : QStringLiteral("ZLG 只听模式"))
                 : hub_->isMockRunning()
                     ? QStringLiteral("Mock 目标 %1 帧/s").arg(hub_->mockRate())
                     : (hub_->mockAllowed() ? QStringLiteral("合成工作台 · 未运行 Mock")
                                            : QStringLiteral("本机软件观测 · 当前无实时 CAN")))
            .arg(measuredRate_, 0, 'f', 0);
    out += row(QStringLiteral("接受事件"), QString::number(stats.accepted));
    out += row(QStringLiteral("入口队列"),
               QString::number(stats.ingressDepth) + " / " + size(stats.ingressBytes));
    out += row(QStringLiteral("ZLG软件接收丢弃（入口子集）"), QString::number(stats.externalCanDropped),
               stats.externalCanDropped ? p.dangerText.name() : p.successText.name());
    out += row(QStringLiteral("入口丢失"), QString::number(stats.ingressDropped),
               stats.ingressDropped ? p.dangerText.name() : p.successText.name());
    out += row(QStringLiteral("显示队列 / 丢失"),
               QStringLiteral("%1 / %2").arg(stats.displayDepth).arg(stats.displayDropped),
               stats.displayDropped ? p.warningText.name() : p.successText.name());
    out += row(QStringLiteral("滚动历史 / 淘汰"),
               size(stats.historyBytes) + "/" + QString::number(stats.historyEvicted));
    out +=
        row(QStringLiteral("录制队列"), QString::number(stats.recordDepth) + " / " + size(stats.recordBytes));
    out += row(QStringLiteral("已写入 / 录制丢失"),
               QStringLiteral("%1 / %2").arg(stats.recorded).arg(stats.recordDropped),
               stats.recordDropped ? p.dangerText.name() : p.successText.name());
    out += row(QStringLiteral("TX 排队 / 拒绝"),
               QStringLiteral("%1 / %2").arg(stats.txDepth).arg(stats.txRejected));
    out += QStringLiteral("</table><p style='background:%1;color:%2;padding:6px'>仅本机软件观测，"
                          "不是物理总线利用率或设备保证。入口/"
                          "录制丢失与滚动淘汰不同；留意队列与错误提示。</p></body>")
               .arg(p.warningFill.name(), p.warningText.name());
    if (lastHealthHtml_ != out && (deviceFirst_ ? workspaceKindVisible(ViewKind::Health) : healthDock_->isVisible())) {
        lastHealthHtml_ = out;
        healthView_->setHtml(out);
    }
}
void MainWindow::buildWatchDock() {
    watchDock_ = new QDockWidget(QStringLiteral("DBC Signal Watch"), this);
    watchDock_->setObjectName("watchDock");
    watchDock_->setMinimumWidth(260);
    auto *panel = new QWidget(watchDock_);
    auto *l = new QVBoxLayout(panel);
    l->setContentsMargins(5, 5, 5, 5);
    l->setSpacing(4);
    auto *desc = new QLabel(
        QStringLiteral("显示流中的最近匹配 RX（非曲线游标）。从 DBC 字典或事件固定信号。"), panel);
    desc->setObjectName("signalWatchObservationHint");
    desc->setWordWrap(true);
    desc->setToolTip(QStringLiteral("本表显示接收或回放显示流中，每个信号最近匹配的 RX 观测；曲线游标定位历史事件，不改变本表。无效、未更新见状态。显示流可能缺样，不代表完整原始记录。"));
    l->addWidget(desc);
    watchTable_ = new QTableWidget(0, 4, panel);
    watchTable_->setObjectName("signalWatchTable");
    watchTable_->setHorizontalHeaderLabels(
        {QStringLiteral("信号"), QStringLiteral("最新值"), QStringLiteral("来源"), QStringLiteral("状态")});
    watchTable_->horizontalHeaderItem(1)->setToolTip(desc->toolTip());
    watchTable_->setAccessibleName(QStringLiteral("信号最近 RX 观测；非历史曲线游标值"));
    watchTable_->verticalHeader()->hide();
    watchTable_->setAlternatingRowColors(true);
    watchTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    watchTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    watchTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    watchTable_->setColumnWidth(0, 100);
    watchTable_->setColumnWidth(1, 74);
    watchTable_->setColumnWidth(2, 95);
    watchTable_->horizontalHeader()->setStretchLastSection(true);
    l->addWidget(watchTable_, 1);
    auto *row = new QHBoxLayout;
    auto *pin = new QPushButton(QStringLiteral("＋ 固定当前信号"), panel);
    auto *del = new QPushButton(QStringLiteral("删除选中"), panel);
    row->addWidget(pin);
    row->addWidget(del);
    l->addLayout(row);
    auto *nav = new QHBoxLayout;
    auto *dictionary = new QPushButton(QStringLiteral("DBC 字典"), panel);
    auto *curve = new QPushButton(QStringLiteral("信号曲线"), panel);
    dictionary->setObjectName("watchBrowseDbc");
    curve->setObjectName("watchShowScope");
    nav->addWidget(dictionary);
    nav->addWidget(curve);
    l->addLayout(nav);
    connect(dictionary, &QPushButton::clicked, this, &MainWindow::showDbcBrowser);
    connect(curve, &QPushButton::clicked, this, &MainWindow::showScope);
    connect(pin, &QPushButton::clicked, this, &MainWindow::pinWatch);
    connect(del, &QPushButton::clicked, this, [this] {
        const int r = watchTable_->currentRow();
        if (r >= 0 && r < watches_.size()) {
            watches_.removeAt(r);
            syncScopeSeries();
            refreshWatchTable();
        }
    });
    watchDock_->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, watchDock_);
}
void MainWindow::pinWatch() {
    if (selectedUnavailable_) {
        statusBar()->showMessage(QStringLiteral("原始事件未定位，不能从替代事件固定信号"), 3000);
        return;
    }
    const auto history = hub_->snapshot();
    auto it = std::find_if(history.cbegin(), history.cend(),
                           [this](const RawEvent &e) { return e.seq == selected_; });
    if (it == history.cend() || it->serial) {
        statusBar()->showMessage(QStringLiteral("请先选中带 DBC 映射的 CAN 帧"), 4000);
        return;
    }
    const auto *db = tx_->databaseForChannel(it->channel);
    const auto *msg = db ? db->find(it->can.id, it->can.extended) : nullptr;
    QMap<QString, double> vals;
    QString error;
    if (!msg || !db->decode(*msg, it->can.data, &vals, &error) || vals.isEmpty()) {
        statusBar()->showMessage(QStringLiteral("此事件没有可解码的 DBC 信号：") + error, 4000);
        return;
    }
    bool ok = false;
    const auto name = QInputDialog::getItem(
        this, QStringLiteral("固定 DBC 信号"),
        QStringLiteral("请选择 %1 / %2 的活动信号").arg(it->channel, msg->name), vals.keys(), 0, false, &ok);
    if (ok)
        addWatch(it->channel, it->can.id, it->can.extended, name);
}
void MainWindow::refreshReplayDbcProvenance() {
    if (!dbcBrowser_ || !tx_) return;
    const bool replay = hub_->replayMode();
    const auto start = replay && hub_->replayArchive() ? readDbcStartMappings(hub_->replayConfig()) : DbcStartMappings{};
    dbcBrowser_->setReplayProvenance(replay, start);
    QString tip;
    if (replay) {
        for (int i = 0; i < 2; ++i) {
            const auto channel = dbcStartChannelName(i);
            tip += QStringLiteral("\n\n") + channel + QStringLiteral(" · ") +
                   dbcStartDetail(start[i], dbcStartFingerprint(tx_->databaseForChannel(channel)));
        }
        tip += QStringLiteral("\n") + dbcStartBoundaryText();
    }
    if (replayDbcTooltip_ != tip) {
        replayDbcTooltip_ = tip;
        updateReplayControls();
    }
}
void MainWindow::refreshDbBrowser(const QString &channel) {
    if (!dbcBrowser_ || !tx_)
        return;
    const auto path = tx_->dbcPathForChannel(channel);
    const auto *db = tx_->databaseForChannel(channel);
    QHash<quint64, QString> names;
    if (db)
        for (const auto &message : db->messages())
            names.insert(quint64(message.id) | (message.extended ? 0x80000000ULL : 0ULL), message.name);
    if (trace_) trace_->setDbcNames(channel, names);
    if (deviceFirst_) for (const auto &v : workspaceViews_) if (v.trace && v.trace != trace_) v.trace->setDbcNames(channel,names);
    const auto problem = tx_->dbcLoadError(channel);
    if (!problem.isEmpty() && !db) {
        const auto configured = tx_->configuredDbcPath(channel);
        dbcBrowser_->setDatabase(channel, nullptr, configured.isEmpty() ? QString() : QFileInfo(configured).fileName(),
                                 configured + QStringLiteral("\n") + problem);
    } else {
        dbcBrowser_->setDatabase(channel, db,
                                 path.isEmpty()
                                     ? (db ? QStringLiteral("Demo_Radar（合成）") : QStringLiteral("未映射"))
                                     : QFileInfo(path).fileName());
    }
}
void MainWindow::syncScopeSeries() {
    if (!scope_)
        return;
    QVector<ScopeSample> descriptors;
    for (auto &w : watches_) {
        const auto *db = tx_->databaseForChannel(w.channel);
        const auto *msg = db ? db->find(w.id, w.extended) : nullptr;
        w.unit.clear();
        w.definitionKey.clear();
        if (db)
            w.definitionKey = QString::fromLatin1(db->fingerprint().toHex());
        if (msg)
            for (const auto &f : msg->fields)
                if (f.name == w.signalName) {
                    w.unit = f.unit;
                    break;
                }
        ScopeSample descriptor;
        descriptor.channel = w.channel;
        descriptor.id = w.id;
        descriptor.extended = w.extended;
        descriptor.signal = w.signalName;
        descriptor.unit = w.unit;
        descriptor.definitionKey = w.definitionKey;
        descriptors.append(descriptor);
    }
    scope_->setSeries(descriptors);
}
bool MainWindow::addWatch(const QString &channel, quint32 id, bool ext, const QString &name) {
    return addWatchTarget(channel,id,ext,name,true);
}
bool MainWindow::addWatchTarget(const QString &channel, quint32 id, bool ext, const QString &name, bool focusWatch) {
    const auto *db = tx_->databaseForChannel(channel);
    const auto *msg = db ? db->find(id, ext) : nullptr;
    if (!msg || !msg->decodable || name.isEmpty() || name.size() > 128 ||
        !std::any_of(msg->fields.cbegin(), msg->fields.cend(),
                     [&](const auto &f) { return f.name == name; })) {
        statusBar()->showMessage(QStringLiteral("信号未映射、不可解码或名称超过边界"), 4000);
        return false;
    }
    for (const auto &w : watches_)
        if (w.channel == channel && w.id == id && w.extended == ext && w.signalName == name) {
            if (focusWatch) { if(deviceFirst_) ensureWorkspaceView(ViewKind::Watch); else {watchDock_->show();watchDock_->raise();} }
            statusBar()->showMessage(QStringLiteral("信号已监视"), 2500);
            return true;
        }
    // Scope retains 16 independent signal series. Keep Watch and Scope counts
    // aligned, rather than silently dropping graph series past their limit.
    if (watches_.size() >= 16) {
        statusBar()->showMessage(QStringLiteral("信号趋势与 Watch 上限 16，请先删除"), 4000);
        return false;
    }
    Watch w;
    w.channel = channel;
    w.id = id;
    w.extended = ext;
    w.signalName = name;
    w.value = QStringLiteral("—");
    w.status = QStringLiteral("等待事件");
    watches_.append(w);
    syncScopeSeries();
    // Backfill only this newly added definition from current bounded raw
    // history. Do not duplicate/reorder or clear the other retained series.
    updateWatches(hub_->snapshot(), watches_.size() - 1, true);
    refreshWatchTable();
    if (focusWatch) { if(deviceFirst_) ensureWorkspaceView(ViewKind::Watch); else {watchDock_->show();watchDock_->raise();} }
    statusBar()->showMessage(
        QStringLiteral("已添加 RX 信号 %1 / %2；趋势使用当前保留的真实样本").arg(channel, name), 3500);
    return true;
}
void MainWindow::addDemoWatches() {
    const auto *db = tx_->databaseForChannel("CAN0");
    if (!db || !tx_->dbcPathForChannel("CAN0").isEmpty() || !db->find(0x321)) {
        statusBar()->showMessage(QStringLiteral("仅适用于内置合成 DBC；不会覆盖已导入数据库。"), 5000);
        return;
    }
    addWatch("CAN0", 0x321, false, "DemoLevel");
    addWatch("CAN0", 0x321, false, "DemoValue");
    addWatch("CAN0", 0x321, false, "Mode");
    showScope();
}
void MainWindow::updateWatches(const QVector<rd::RawEvent> &events, int onlyWatch, bool historical) {
    if (events.isEmpty())
        return;
    QHash<QString, WatchProgress> localProgress;
    auto &sourceProgress = historical ? localProgress : watchProgress_;
    QVector<ScopeSample> samples;
    samples.reserve(qMin(4096, int(events.size() * qMax(1, int(watches_.size())))));
    bool changed = false;
    auto selectedWatch = [&](int i) { return onlyWatch < 0 || i == onlyWatch; };
    for (const auto &e : events) {
        if (e.serial || e.tx)
            continue; // deliberately RX-only engineering trend
        bool sourceGap = false;
        if (e.sourceSeq > 0 && !e.sourceKey.isEmpty() && e.sourceKey != e.channel) {
            if (sourceProgress.size() >= 128 && !sourceProgress.contains(e.sourceKey)) {
                sourceProgress.erase(sourceProgress.begin());
                sourceGap = true;
            }
            auto it = sourceProgress.find(e.sourceKey);
            if (it == sourceProgress.end()) {
                sourceGap = e.sourceSeq != 1;
                sourceProgress.insert(e.sourceKey, {e.epoch, e.sourceSeq});
            } else {
                const auto prev = it.value();
                sourceGap = prev.epoch != e.epoch || e.sourceSeq <= prev.last || e.sourceSeq - prev.last != 1;
                it.value() = {e.epoch, e.sourceSeq};
            }
        }
        if (sourceGap)
            for (int i = 0; i < watches_.size(); ++i)
                if (selectedWatch(i) && watches_[i].channel == e.channel)
                    watches_[i].pendingGap = true;
        QVector<int> matching;
        for (int i = 0; i < watches_.size(); ++i) {
            const auto &w = watches_[i];
            if (selectedWatch(i) && w.channel == e.channel && w.id == e.can.id &&
                w.extended == e.can.extended && e.seq > w.lastSeq)
                matching.append(i);
        }
        if (matching.isEmpty())
            continue;
        const auto *db = tx_->databaseForChannel(e.channel);
        const auto *msg = db ? db->find(e.can.id, e.can.extended) : nullptr;
        QMap<QString, double> values;
        QMap<QString, qint64> raws;
        QString error;
        const bool decoded = msg && db->decode(*msg, e.can.data, &values, &error, &raws);
        for (int i : matching) {
            auto &w = watches_[i];
            changed = true;
            ScopeSample a;
            a.channel = e.channel;
            a.id = e.can.id;
            a.extended = e.can.extended;
            a.signal = w.signalName;
            a.unit = w.unit;
            a.definitionKey = w.definitionKey;
            a.seq = e.seq;
            a.monoNs = e.monoNs;
            a.sourceKey = e.sourceKey;
            a.sourceSeq = e.sourceSeq;
            a.epoch = e.epoch;
            a.tx = false;
            if (w.pendingGap)
                a.gapReason = QStringLiteral("源序号/边界不连续；不能归因到特定 ID");
            else if (w.lastSeq && (w.sourceKey != e.sourceKey || w.epoch != e.epoch))
                a.gapReason = QStringLiteral("源/epoch 变更");
            w.pendingGap = false;
            w.lastSeq = e.seq;
            w.sourceKey = e.sourceKey;
            w.epoch = e.epoch;
            w.timeNs = e.monoNs;
            w.wallMs = healthClock_.isValid() ? healthClock_.elapsed() : 0;
            a.valid = decoded && values.contains(w.signalName);
            if (!a.valid) {
                if (a.gapReason.isEmpty())
                    a.gapReason = !msg       ? QStringLiteral("无映射")
                                  : !decoded ? QStringLiteral("解码拒绝：") + error.left(120)
                                             : QStringLiteral("非活跃/不存在");
                w.value = QStringLiteral("—");
                w.status = !msg       ? QStringLiteral("无映射")
                           : !decoded ? QStringLiteral("解码拒绝")
                                      : QStringLiteral("非活跃/不存在");
            } else {
                a.value = values.value(w.signalName);
                a.rawKnown = raws.contains(w.signalName);
                a.raw = raws.value(w.signalName);
                w.value = QString::number(a.value, 'g', 9);
                w.status = QStringLiteral("已更新");
                if (msg)
                    for (const auto &f : msg->fields)
                        if (f.name == w.signalName) {
                            if (!f.choices.isEmpty() && a.rawKnown) {
                                if (f.choices.contains(a.raw)) {
                                    a.enumLabel = f.choices.value(a.raw);
                                    w.value = a.enumLabel;
                                } else
                                    w.status = QStringLiteral("未知枚举 (%1)").arg(a.raw);
                            }
                            break;
                        }
            }
            samples.append(a);
            if (samples.size() >= 4096) {
                scope_->ingest(samples);
                samples.clear();
            }
        }
    }
    if (!samples.isEmpty())
        scope_->ingest(samples);
    if (historical && onlyWatch < 0)
        watchProgress_ = std::move(localProgress);
    if (changed) {
        watchUiDirty_ = true;
        if (historical || !watchUiClock_.isValid() || watchUiClock_.elapsed() >= 50) {
            watchUiDirty_ = false;
            watchUiClock_.restart();
            refreshWatchTable();
        }
    }
}
void MainWindow::refreshWatchTable() {
    if (!watchTable_)
        return;
    QSignalBlocker block(watchTable_);
    if (watchTable_->rowCount() != watches_.size())
        watchTable_->setRowCount(watches_.size());
    for (int i = 0; i < watches_.size(); ++i) {
        const auto &w = watches_.at(i);
        const QStringList cells = {w.signalName,
                                   w.value + (w.unit.isEmpty() ? QString() : QStringLiteral(" ") + w.unit),
                                   w.channel + " " + formatId(w.id) +
                                       (w.extended ? QStringLiteral(" EXT") : QString()), w.status};
        const auto identity = QStringLiteral("%1 / %2 %3 / %4")
                                  .arg(w.channel, formatId(w.id), w.extended ? QStringLiteral("EXT") : QStringLiteral("STD"),
                                       w.signalName);
        const auto tip =
            w.lastSeq ? QStringLiteral(
                            "%1（非曲线游标）\n%2\n原始事件 #%3 · %4 %5 ns\n来源 %6 · epoch %7\n状态：%8\n%9")
                            .arg(hub_->replayMode() ? QStringLiteral("回放显示流最近历史 RX 观测")
                                                    : QStringLiteral("显示流最近 RX 观测"))
                            .arg(identity)
                            .arg(w.lastSeq)
                            .arg(observation::timeLabel(hub_))
                            .arg(w.timeNs)
                            .arg(w.sourceKey)
                            .arg(w.epoch)
                            .arg(w.status)
                            .arg(observation::timeDetail(hub_) + QStringLiteral(" ") +
                                 observation::sourceDetail(hub_))
                      : QStringLiteral("尚无 RX 观测（非曲线游标）\n%1\n状态：%2").arg(identity, w.status);
        for (int col = 0; col < cells.size(); ++col) {
            auto *item = watchTable_->item(i, col);
            if (!item) {
                item = new QTableWidgetItem;
                watchTable_->setItem(i, col, item);
            }
            if (item->text() != cells[col])
                item->setText(cells[col]);
            item->setToolTip(tip);
        }
    }
}
void MainWindow::treeMenu(const QPoint &pos) {
    auto *node = tree_->itemAt(pos);
    if (!node)
        return;
    const auto k = node->data(0, Qt::UserRole).toString();
    if (k.startsWith("mark:")) {
        const auto seq = k.mid(5).toULongLong();
        const auto scene = sceneGeneration_;
        const auto session = markSession_;
        const auto time = markerTimes_.value(seq, -1);
        QMenu menu(tree_);
        auto *locate = menu.addAction(QStringLiteral("定位书签"));
        bookmarkRemovalAction(&menu, seq)->setObjectName("removeTreeBookmark");
        const auto *choice = menu.exec(tree_->viewport()->mapToGlobal(pos));
        // The nested menu event loop can rebuild the tree or change session.
        if (scene != sceneGeneration_ || session != markSession_ || time < 0 ||
            markerTimes_.value(seq, -1) != time) return;
        if (choice == locate) goMarker(seq);
        return;
    }
    if (deviceFirst_) { workspaceTreeMenu(pos); return; }
    QDockWidget *dock = nullptr;
    if (k.startsWith("dock:"))
        dock = findChild<QDockWidget *>(k.mid(5));
    else if (k == "console")
        dock = consoleDock_;
    else if (k == "log")
        dock = logDock_;
    else if (k == "uart")
        dock = uartDock_;
    if (!dock)
        return;
    QMenu menu(tree_);
    auto *show = menu.addAction(QStringLiteral("显示并聚焦"));
    auto *hide = menu.addAction(QStringLiteral("隐藏面板"));
    QAction *rename = nullptr;
    QAction *remove = nullptr;
    const bool extra = extraDocks_.contains(dock);
    if (extra) {
        menu.addSeparator();
        rename = menu.addAction(QStringLiteral("重命名"));
        remove = menu.addAction(QStringLiteral("删除此附加面板"));
    }
    auto *action = menu.exec(tree_->viewport()->mapToGlobal(pos));
    if (action == show) {
        dock->show();
        dock->raise();
    } else if (action == hide)
        dock->hide();
    else if (rename && action == rename) {
        bool ok = false;
        auto name = QInputDialog::getText(this, QStringLiteral("面板名称"), QStringLiteral("新名称"),
                                          QLineEdit::Normal, dock->windowTitle(), &ok)
                        .trimmed()
                        .left(80);
        if (ok && !name.isEmpty()) {
            dock->setWindowTitle(name);
            updateTree();
        }
    } else if (remove && action == remove) {
        extraDocks_.removeAll(dock);
        hiddenForTx_.removeAll(dock);
        removeDockWidget(dock);
        delete dock;
        updateTree();
    }
}
void MainWindow::updateModeBanner() {
    bool serialOpen = false, serialTx = false;
#ifdef RADARDESK_HAVE_SERIALPORT
    serialOpen = serialPanel_ && serialPanel_->isOpen();
    serialTx = serialPanel_ && serialPanel_->anyTxAvailable();
#endif
    auto *banner = findChild<QLabel *>("simulationBanner");
    if (!banner)
        return;
    QString mode, description, status, state;
    if (scope_) {
        scope_->setProperty("externalAscTime", observation::asc(hub_));
        scope_->setProperty("recordTimeLabel", observation::timeLabel(hub_));
        scope_->setProperty("recordTimeDetail", observation::timeDetail(hub_) + QStringLiteral(" ") +
                                                    observation::sourceDetail(hub_));
        scope_->setProperty("historicalDirection", hub_->replayMode());
    }
    if (timeline_) {
        timeline_->setProperty("externalAscTime", observation::asc(hub_));
        timeline_->setProperty("recordTimeLabel", observation::timeLabel(hub_));
    }
    if (hub_->replayMode()) {
        mode = QStringLiteral("REPLAY ONLY");
        description = hub_->replayDeclaredLosses().recoveredPrefix
                          ? QStringLiteral("恢复前缀 · 原件完整性及损失未知；仅派生校验有效 · TX 禁止")
                          : QStringLiteral("历史会话只读 · 所有 TX 与真实串口禁止");
        if (hub_->replayCanMode() == "imported-asc") {
            mode = QStringLiteral("ASC · 只读");
            description = QStringLiteral("ASC 1→CAN0、2→CAN1 · 文件时标 · 源端丢失未知 · 禁止发送");
        }
        if (hub_->replayCanMode().startsWith("physical-")) {
            mode = QStringLiteral("REPLAY · ZLG 来源");
            if (!hub_->replayDeclaredLosses().recoveredPrefix)
                description = QStringLiteral("真实来源记录只读复盘 · 无设备连接 · 无任何 TX");
        }
        status = QStringLiteral("回放 · 禁发");
        state = "info";
    } else if (hub_->externalCanActive()) {
        const bool receiving = canDevicePanel_ && canDevicePanel_->isReceiving();
        const bool active = hub_->externalCanTxMode();
        // The hub reserves its requested mode before the backend opens and
        // keeps that reservation through stopping or failed cleanup. Only a
        // confirmed receiving controller justifies naming a live bus mode.
        mode = !receiving ? QStringLiteral("ZLG OCCUPIED")
                          : active ? QStringLiteral("ZLG NORMAL MODE") : QStringLiteral("ZLG LISTEN-ONLY");
        description = !receiving ? QStringLiteral("真实 CAN 占用 · 尚未确认接收 · 禁止 Mock 与 TX")
                    : active ? QStringLiteral("正常模式 · 手动单发 / Console · SDK 接受不代表送达")
                             : QStringLiteral("只听模式 · 硬件同步和丢帧情况未知");
        status = !receiving ? QStringLiteral("ZLG 占用")
                             : active ? QStringLiteral("ZLG 正常模式") : QStringLiteral("ZLG 只听模式");
        state = "warning";
    } else if (serialOpen) {
        mode = hub_->isMockRunning() ? QStringLiteral("MOCK CAN / UART") : QStringLiteral("SERIAL");
        description = (hub_->isMockRunning() ? QStringLiteral("CAN仍模拟") : QStringLiteral("CAN离线")) +
                      (serialTx ? QStringLiteral(" · 真实串口TX可用（驱动确认≠线上成功）") : QStringLiteral(" · 真实串口只收"));
        status = serialTx ? QStringLiteral("UART 可发送") : QStringLiteral("UART 只收");
        state = "warning";
    } else if (deviceFirst_) {
        mode = QStringLiteral("OFFLINE");
        // The project tree, panel titles and status bar already identify an idle workspace.
        status = QStringLiteral("未连接");
        state = "muted";
    } else if (!acceptanceOnly_ && !hub_->isMockRunning()) {
        mode = QStringLiteral("CAN IDLE");
        description = QStringLiteral("CAN 未连接 · 在设备面板手动连接 ZLG，或选择 Mock");
        status = QStringLiteral("CAN 离线");
        state = "muted";
    } else {
        mode = QStringLiteral("MOCK CAN");
        description = QStringLiteral("合成总线 · TX 仅写入虚拟事件池 · 真实串口默认关闭");
        status = QStringLiteral("MOCK · 无物理 CAN");
        state = "warning";
    }
    if (hub_->externalCanActive() && serialTx)
        description += QStringLiteral(" · UART 可发送");
    // Reserve the extra row for replay provenance and live-device warnings.
    modeChip_->parentWidget()->setVisible(!deviceFirst_ || !description.isEmpty());
    if (auto *elided=dynamic_cast<ElidedLabel*>(banner))elided->setFullText(description);
    else if (banner->text() != description){banner->setText(description);banner->setToolTip(description);}
    if (modeChip_) {
        if (modeChip_->text() != mode)
            modeChip_->setText(mode);
        theme::setState(modeChip_, state);
    }
    if (simLabel_) {
        if (simLabel_->text() != status)
            simLabel_->setText(status);
        theme::setState(simLabel_, state);
    }
}
void MainWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    if(deviceFirst_){updateDeviceDockCorners();updateDeviceToolbarDensity();}
}
MainWindow::~MainWindow() {
    QObject::disconnect(workspaceFocusTracking_);
    // QWidget/QMainWindow may hide docks and change current tabs from their
    // BASE destructors, after our derived QList/registry/QString members have
    // been freed. QObject auto-disconnect is then too late. Disconnect only
    // child -> this callbacks now; preserve child/driver/hub internal
    // connections so orderly stop and delivery cleanup can still complete.
    const auto descendants = findChildren<QObject *>();
    for (auto *child : descendants)
        QObject::disconnect(child, nullptr, this, nullptr);
    hide();
#ifdef RADARDESK_HAVE_SERIALPORT
    if (serialPanel_)
        serialPanel_->closePort();
#endif
    if (hub_) {
        hub_->stopAllTx();
        hub_->pauseReplay();
        hub_->stopMock();
        hub_->stopRecording();
    }
}
void MainWindow::closeEvent(QCloseEvent *event) {
    if (canDevicePanel_ && canDevicePanel_->isBusy()) {
        closeAfterCan_ = true;
        canDevicePanel_->requestStop();
        statusBar()->showMessage(QStringLiteral("等待真实 CAN RX 工作线程收尾与关闭；未强制中断SDK"), 5000);
        event->ignore();
        return;
    }
    if (storyRunning_)
        failStory(QStringLiteral("验收窗口关闭，保留已录制的部分证据；不是完整场景。"));
#ifdef RADARDESK_HAVE_SERIALPORT
    if (serialPanel_)
        serialPanel_->closePort();
#endif
    stopTx();
    hub_->pauseReplay();
    hub_->stopMock();
    hub_->stopRecording();
    QMainWindow::closeEvent(event);
}

} // namespace rd
#include "mainwindow.moc"
