// SPDX-License-Identifier: MIT
#include "app/mainwindow.h"
#include "ui/replay_observation.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>
#include <QTimer>
#include <QUrl>
#include <QCursor>
#include <algorithm>
#include <limits>

namespace rd {
namespace {
const QString WorkspaceName = QStringLiteral("五分钟合成验收");
QString deltaText(qint64 delta) {
    return QStringLiteral("%1%2 ms").arg(delta >= 0 ? "+" : "").arg(double(delta) / 1e6, 0, 'f', 3);
}
bool sameRaw(const RawEvent &a, const RawEvent &b) {
    return a.seq == b.seq && a.monoNs == b.monoNs && a.channel == b.channel && a.serial == b.serial &&
           a.tx == b.tx && a.sourceKey == b.sourceKey && a.sourceSeq == b.sourceSeq && a.epoch == b.epoch &&
           a.note == b.note && a.can.id == b.can.id && a.can.fd == b.can.fd &&
           a.can.extended == b.can.extended && a.can.brs == b.can.brs && a.can.esi == b.can.esi &&
           a.can.data == b.can.data && a.data == b.data && a.deviceTimestampNs == b.deviceTimestampNs &&
           a.captureMonoNs == b.captureMonoNs && a.txOwner == b.txOwner;
}
bool localFolder(const QString &path) {
    QString p = path;
    p.replace('\\', '/');
    QFileInfo f(path);
    return !p.isEmpty() && !p.startsWith("//") && !p.contains("://") && !p.contains(QChar(0)) && f.isDir() &&
           !f.isSymLink();
}
bool writeNewFile(const QString &path, const QByteArray &bytes, QString *why) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (why)
            *why = f.errorString();
        return false;
    }
    if (f.write(bytes) != bytes.size() || !f.flush()) {
        if (why)
            *why = f.errorString();
        return false;
    }
    f.close();
    return true;
}
const QStringList StepKeys{"uart",  "can0", "can1",     "log",    "console",
                           "scope", "dbc",  "bookmark", "reopen", "stop"};
} // namespace

void MainWindow::buildStoryDock() {
    storyDock_ = new QDockWidget(QStringLiteral("验收路线 · 5 min"), this);
    storyDock_->setObjectName("acceptanceStoryDock");
    storyDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    storyDock_->setMinimumWidth(265);
    storyPanel_ = new DemoStoryPanel(storyDock_);
    storyPanel_->setObjectName("acceptanceStoryPanel");
    storyDock_->setWidget(storyPanel_);
    addDockWidget(Qt::LeftDockWidgetArea, storyDock_);
    tabifyDockWidget(projectDock_, storyDock_);
    storyGuide_.summary = QStringLiteral(
        "独立合成验收窗口。创建新的本地目录，演示 18 条可核验原始 RX 事件；不修改原工程，不打开任何设备。");
    storyGuide_.steps.append(DemoGuideStep{
        "start", DemoGuideStatus::Pending, QStringLiteral("选择输出目录并生成独立工作区"), true, 0, {}});
    for (const auto &key : StepKeys)
        storyGuide_.steps.append(DemoGuideStep{key, DemoGuideStatus::Pending, {}, false, 0, {}});
    storyPanel_->applySnapshot(storyGuide_);
    storyTimer_ = new QTimer(this);
    storyTimer_->setSingleShot(true);
    storyTimer_->setTimerType(Qt::PreciseTimer);
    connect(storyTimer_, &QTimer::timeout, this, &MainWindow::storyNext);
    connect(storyPanel_, &DemoStoryPanel::actionRequested, this, [this](const QString &key) {
        QString error;
        if (!runAcceptanceAction(key, &error) && !error.isEmpty())
            statusBar()->showMessage(QStringLiteral("验收：") + error, 5500);
    });
}
void MainWindow::showStoryGuide() {
    if (!storyDock_)
        return;
    storyDock_->show();
    storyDock_->raise();
    explorerSelected_ = false;
    syncActivityRail();
    if (width() <= 1450)
        resizeDocks({storyDock_, propertyDock_}, {270, 248}, Qt::Horizontal);
    else
        resizeDocks({storyDock_, propertyDock_}, {300, 278}, Qt::Horizontal);
}
void MainWindow::launchAcceptanceWindow() {
    const auto base = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择独立合成验收输出目录（新建子目录，不覆盖任何文件）"),
        projectPath_.isEmpty() ? QDir::currentPath() : QFileInfo(projectPath_).absolutePath(),
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (base.isEmpty())
        return;
    auto *window = new MainWindow(nullptr, true);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->resize(size());
    window->show();
    QTimer::singleShot(120, window, [window, base] {
        QString why;
        if (!window->startAcceptanceStory(base, &why)) {
            if (window->storyStarted_)
                window->failStory(why);
            else {
                window->updateStoryStep(DemoGuideStep{"start", DemoGuideStatus::Fail, why, true, 0, {}});
                window->statusBar()->showMessage(why, 6000);
            }
        }
    });
}
void MainWindow::updateStoryStep(const DemoGuideStep &step) {
    bool found = false;
    for (auto &item : storyGuide_.steps)
        if (item.key == step.key) {
            item = step;
            found = true;
            break;
        }
    if (!found)
        storyGuide_.steps.append(step);
    if (storyPanel_)
        storyPanel_->setStepState(step);
}
bool MainWindow::startAcceptanceStory(const QString &parentFolder, QString *error) {
    if (error)
        error->clear();
    auto reject = [&](const QString &s) {
        if (error)
            *error = s;
        return false;
    };
    if (!acceptanceOnly_ || !storyPanel_)
        return reject(QStringLiteral("必须在独立验收窗口运行，以保护当前工程"));
    if (storyStarted_)
        return reject(QStringLiteral("此窗口已有验收证据；请创建新的独立验收窗口"));
    if (hub_->recording() || hub_->replayMode() || hub_->isMockRunning() || hub_->txArmed() ||
        !hub_->snapshot().isEmpty())
        return reject(QStringLiteral("独立验收必须从空闲、空白的 Mock 会话开始"));
    if (!localFolder(parentFolder))
        return reject(QStringLiteral("请选择普通本地目录（不接受网络路径或目录符号链接）"));
    const auto base = QFileInfo(parentFolder).canonicalFilePath();
    if (base.isEmpty())
        return reject(QStringLiteral("无法确定本地输出目录"));
    storyToken_ = DemoStory::makeToken();
    storySteps_ = DemoStory::create(storyToken_);
    if (storySteps_.isEmpty())
        return reject(QStringLiteral("合成验收夹具无有效步骤"));
    const QString sub =
        QStringLiteral("RadarDesk_Acceptance_%1_%2")
            .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"), storyToken_.left(8));
    QDir root(base);
    if (!root.mkdir(sub))
        return reject(QStringLiteral("无法创建独立验收子目录（不会覆盖已有文件）"));
    storyFolder_ = root.absoluteFilePath(sub);
    storyTracePath_ = QDir(storyFolder_).filePath("acceptance.jsonl");
    storyProjectPath_ = QDir(storyFolder_).filePath("acceptance.rdp");
    storyDbcPath_ = QDir(storyFolder_).filePath("Acceptance_Sensor.dbc");
    storyStarted_ = true;
    storyGuide_.recordFile = QFileInfo(storyTracePath_).fileName();
    storyGuide_.workspaceFile = QFileInfo(storyProjectPath_).fileName();
    storyGuide_.folderEnabled = true;
    storyGuide_.summary =
        QStringLiteral("正在建立独立合成会话；不启动连续 Mock，不打开真实串口，不授权 TX。");
    storyPanel_->setSummary(storyGuide_.summary);
    storyPanel_->setArtifacts(QString(), QString(), true);
    updateStoryStep(DemoGuideStep{"start",
                                  DemoGuideStatus::Running,
                                  QStringLiteral("生成双通道夹具、独立订阅与新原始记录"),
                                  false,
                                  0,
                                  {}});
    QString why;
    if (!writeNewFile(storyDbcPath_, DemoStory::dbcText().toUtf8(), &why) ||
        !tx_->loadDbc("CAN0", storyDbcPath_, &why) || !tx_->loadDbc("CAN1", storyDbcPath_, &why))
        return reject(QStringLiteral("合成 DBC 无法建立：") + why);
    // Explicitly isolated window: reset only its own display filters.
    showTrace();
    auto resetTrace = trace_->config();
    resetTrace["channel"] = QStringLiteral("全部");
    resetTrace["direction"] = QStringLiteral("全部");
    resetTrace["id"] = "";
    resetTrace["hex"] = "";
    resetTrace["idMode"] = 0;
    resetTrace["aggregate"] = false;
    resetTrace["frameType"] = 0;
    resetTrace["idFormat"] = 0;
    resetTrace["changedOnly"] = false;
    resetTrace["follow"] = true;
    trace_->applyConfig(resetTrace);
    auto prepareTerminal = [&](QDockWidget *dock, const QString &channel, const QString &rx,
                               const QString &tx) {
        auto *p = dock ? qobject_cast<TerminalPanel *>(dock->widget()) : nullptr;
        if (!p)
            return false;
        auto c = p->config();
        c["channel"] = channel;
        c["filter"] = dock == logDock_    ? QStringLiteral("bench")
                      : dock == uartDock_ ? QStringLiteral("WARN")
                                          : QString();
        c["follow"] = true;
        c["hex"] = false;
        if (!rx.isEmpty())
            c["rx"] = rx;
        if (!tx.isEmpty())
            c["tx"] = tx;
        c["rxIdFormat"] = 0;
        c["rxFrameFormat"] = 0;
        p->applyConfig(c);
        dock->show();
        return true;
    };
    if (!prepareTerminal(consoleDock_, "CAN0", "0x580", "0x581") ||
        !prepareTerminal(logDock_, "CAN0", "0x100", {}) || !prepareTerminal(uartDock_, "COM7", {}, {}))
        return reject(QStringLiteral("缺少验收终端"));
    if (!addWatch("CAN0", 0x321, false, "DemoLevel") || !addWatch("CAN1", 0x321, false, "DemoLevel"))
        return reject(QStringLiteral("合成双通道观察信号未能建立"));
    scope_->setScaleMode(1);
    scope_->setWindowSeconds(2);
    scope_->setFollow(true);
    propertyDock_->show();
    propertyDock_->raise();
    showStoryGuide();
    if (!saveNamedWorkspace(WorkspaceName, true))
        return reject(QStringLiteral("无法保存验收命名布局"));
    if (!startRecordingAt(storyTracePath_, &why))
        return reject(QStringLiteral("无法创建新原始记录：") + why);
    storyRunning_ = true;
    storyIndex_ = 0;
    storyFilterObserved_ = false;
    trace_->setChannelFilter("CAN1");
    storyPanel_->setArtifacts(storyTracePath_, QString(), true);
    storyGuide_.summary = QStringLiteral(
        "正在注入 18 条固定字节的合成 RX；Trace 仅显示 CAN1，独立原始记录仍保留双通道与 UART。");
    storyPanel_->setSummary(storyGuide_.summary);
    updateStoryStep(DemoGuideStep{"stop",
                                  DemoGuideStatus::Pending,
                                  QStringLiteral("可随时停止，部分证据不会冒充完整验收"),
                                  true,
                                  0,
                                  {}});
    storyTimer_->start(qMax(0, storySteps_.first().offsetMs));
    return true;
}
void MainWindow::storyNext() {
    if (!storyRunning_)
        return;
    if (storyIndex_ >= storySteps_.size()) {
        finishStory();
        return;
    }
    const auto step = storySteps_.at(storyIndex_);
    // Relative host timer requests; EventHub attaches real PC monotonic time.
    if (hub_->recording() && trace_->config()["channel"].toString() == "CAN1" && step.event.channel == "CAN0")
        storyFilterObserved_ = true;
    hub_->injectMock(step.event);
    ++storyIndex_;
    if (storyIndex_ == storySteps_.size()) {
        storyTimer_->start(120); // let queued display batches arrive before verification
    } else
        storyTimer_->start(qMax(0, storySteps_.at(storyIndex_).offsetMs - step.offsetMs));
}
void MainWindow::failStory(const QString &reason) {
    if (storyTimer_)
        storyTimer_->stop();
    storyRunning_ = false;
    storyVerified_ = false;
    stopTx();
    hub_->stopMock();
    hub_->pauseReplay();
    stopRecording();
    if (storyPanel_) {
        storyGuide_.summary = QStringLiteral("验收未完成：") + reason +
                              QStringLiteral("。保留已生成的合成证据；没有实际发送。");
        storyPanel_->setSummary(storyGuide_.summary);
        storyPanel_->setArtifacts(QFileInfo::exists(storyTracePath_) ? storyTracePath_ : QString(),
                                  QFileInfo::exists(storyProjectPath_) ? storyProjectPath_ : QString(),
                                  !storyFolder_.isEmpty());
        updateStoryStep(DemoGuideStep{"start", DemoGuideStatus::Fail, reason, !storyStarted_, 0, {}});
        for (const auto &key : StepKeys)
            if (key != "stop")
                updateStoryStep(DemoGuideStep{
                    key, DemoGuideStatus::Pending, QStringLiteral("完整验收尚未确认"), false, 0, {}});
        updateStoryStep(DemoGuideStep{
            "stop", DemoGuideStatus::Pass, QStringLiteral("已锁定并停止；部分记录非完整验收"), true, 0, {}});
    }
}
void MainWindow::finishStory() {
    if (!storyRunning_)
        return;
    storyRunning_ = false;
    stopTx();
    hub_->stopMock();
    stopRecording();
    const auto actual = hub_->snapshot();
    const auto health = hub_->health();
    const auto result = DemoStory::verify(actual, storyToken_);
    if (!storyFilterObserved_ || !result.valid || actual.size() != storySteps_.size() ||
        health.recorded != quint64(storySteps_.size()) || health.ingressDropped || health.recordDropped ||
        health.displayDropped || hub_->txArmed() || health.txDepth) {
        failStory(QStringLiteral("实际原始事件/录制/锁定验证失败：") + result.error);
        return;
    }
    // Independent strict file verification integral to the actual acceptance,
    // not merely a widget counter. No physical or external source involved.
    EventHub verify;
    QString why;
    if (!verify.loadReplay(storyTracePath_, &why)) {
        failStory(QStringLiteral("录制完整性校验失败：") + why);
        return;
    }
    const auto replay = verify.snapshot();
    if (replay.size() != actual.size() || !DemoStory::verify(replay, storyToken_).valid ||
        verify.health().recordDropped || verify.health().ingressDropped || verify.health().displayDropped) {
        failStory(QStringLiteral("独立回放条数/夹具/损失校验失败"));
        return;
    }
    for (int i = 0; i < actual.size(); ++i)
        if (!sameRaw(actual.at(i), replay.at(i))) {
            failStory(QStringLiteral("录制回放原始事件不一致 #%1").arg(actual.at(i).seq));
            return;
        }
    trace_->setChannelFilter(QStringLiteral("全部"));
    storyEvents_ = actual;
    storyResult_ = result;
    auto markExact = [&](quint64 seq, const QString &label) {
        for (const auto &e : actual)
            if (e.seq == seq)
                return addBookmark(e.seq, e.monoNs, label);
        return false;
    };
    if (!markExact(result.warnFinalSeq, QStringLiteral("验收 · UART WARN 最终分片")) ||
        !markExact(result.can0Seq, QStringLiteral("验收 · CAN0 合成观测"))) {
        failStory(QStringLiteral("精确书签建立失败"));
        return;
    }
    const auto bookmarkBound = [&](quint64 seq) {
        return std::any_of(bookmarks_.cbegin(), bookmarks_.cend(), [&](const Bookmark &b) {
            return b.seq == seq &&
                   QFileInfo(b.file).absoluteFilePath() == QFileInfo(storyTracePath_).absoluteFilePath();
        });
    };
    if (!bookmarkBound(result.warnFinalSeq) || !bookmarkBound(result.can0Seq)) {
        failStory(QStringLiteral("书签未绑定新验收记录"));
        return;
    }
    showTrace();
    showStoryGuide();
    if (!saveProject(storyProjectPath_, &why)) {
        failStory(QStringLiteral("验收工程保存失败：") + why);
        return;
    }
    storyVerified_ = true;
    storyPanel_->setArtifacts(storyTracePath_, storyProjectPath_, true);
    storyGuide_.summary = QStringLiteral(
        "录制期间 Trace 筛选 CAN1、Log 和 UART 独立文本筛选，18/18 原始 RX 逐项核对一致。入口/显示/录制丢弃 "
        "0；已保存工程、记录、两条准确书签；TX 锁定。请逐步查看证据。");
    storyPanel_->setSummary(storyGuide_.summary);
    updateStoryStep(DemoGuideStep{"start",
                                  DemoGuideStatus::Pass,
                                  QStringLiteral("Trace 筛选 CAN1，原始 18 条完整 · 无 TX"),
                                  false,
                                  0,
                                  {}});
    for (const auto &key : StepKeys)
        updateStoryStep(DemoGuideStep{key, DemoGuideStatus::Pending, QString(), true, 0, {}});
    updateStoryStep(DemoGuideStep{"uart",
                                  DemoGuideStatus::Pending,
                                  QStringLiteral("完整行的最终原始分片"),
                                  true,
                                  result.warnFinalSeq,
                                  {}});
    updateStoryStep(DemoGuideStep{"can0", DemoGuideStatus::Pending,
                                  result.near100to200ms
                                      ? QStringLiteral("落在计划邻近窗口；不代表因果")
                                      : QStringLiteral("实际时差偏离计划窗口；仍是独立合成事件"),
                                  true, result.can0Seq, result.warnToCan0Ns});
    updateStoryStep(DemoGuideStep{"can1",
                                  DemoGuideStatus::Pending,
                                  QStringLiteral("同 ID、不同通道、不同实际 HEX"),
                                  true,
                                  result.can1Seq,
                                  {}});
    updateStoryStep(DemoGuideStep{
        "log", DemoGuideStatus::Pending, QStringLiteral("独立 0x100 RX 订阅"), true, result.logFinalSeq, {}});
    updateStoryStep(DemoGuideStep{"console",
                                  DemoGuideStatus::Pending,
                                  QStringLiteral("独立 0x580 RX 订阅"),
                                  true,
                                  result.consoleFinalSeq,
                                  {}});
    updateStoryStep(DemoGuideStep{"bookmark",
                                  DemoGuideStatus::Pass,
                                  QStringLiteral("两条原始序号书签已关联本记录并保存工程；点击定位"),
                                  true,
                                  result.warnFinalSeq,
                                  {}});
    updateStoryStep(DemoGuideStep{"stop",
                                  DemoGuideStatus::Pass,
                                  QStringLiteral("记录已完整结束；Mock 停止 / TX 锁定 / 待发送 0"),
                                  true,
                                  0,
                                  {}});
    statusBar()->showMessage(QStringLiteral("验收数据已核验；点击左侧路线逐步定位证据"), 5500);
}
bool MainWindow::storyEvent(const QString &role, RawEvent *out, QString *error) {
    auto reject = [&](const QString &s) {
        if (error)
            *error = s;
        return false;
    };
    if (!storyVerified_ || !storyResult_.roleSeq.contains(role))
        return reject(QStringLiteral("完整验收证据尚未核实"));
    const auto seq = storyResult_.roleSeq.value(role);
    auto expected = std::find_if(storyEvents_.cbegin(), storyEvents_.cend(),
                                 [&](const RawEvent &e) { return e.seq == seq; });
    if (expected == storyEvents_.cend())
        return reject(QStringLiteral("缺少保存的原始事件身份"));
    auto find = [&]() {
        const auto events = hub_->snapshot();
        for (const auto &e : events)
            if (e.seq == seq && sameRaw(e, *expected)) {
                if (out)
                    *out = e;
                return true;
            }
        return false;
    };
    // A replay may have a different cursor, but never substitute a matching
    // number from a different file or a neighboring event.
    if (hub_->replayMode() &&
        QFileInfo(recordPath_).absoluteFilePath() != QFileInfo(storyTracePath_).absoluteFilePath())
        return reject(QStringLiteral("当前不是该验收记录；请通过路线重新打开"));
    if (find())
        return true;
    if (hub_->replayMode()) {
        const qint64 relative = expected->monoNs - hub_->replayStartNs();
        if (relative >= 0 && relative <= hub_->replayDurationNs()) {
            hub_->pauseReplay();
            hub_->seekReplay(relative);
            if (find())
                return true;
        }
    }
    return reject(QStringLiteral("精确原始事件不在当前记录/有界历史；请重新打开验收记录"));
}
bool MainWindow::revealStoryTerminal(const QString &role, QDockWidget *dock, const QString &expectedLine,
                                     QString *detail, QString *error) {
    RawEvent event;
    if (!storyEvent(role, &event, error))
        return false;
    auto *panel = dock ? qobject_cast<TerminalPanel *>(dock->widget()) : nullptr;
    if (!panel) {
        if (error)
            *error = QStringLiteral("验收终端不可用");
        return false;
    }
    showTrace();
    dock->show();
    dock->raise();
    showStoryGuide();
    propertyDock_->show();
    propertyDock_->raise();
    chooseEvent(event.seq);
    TerminalLine line;
    if (!panel->revealLine(event.seq) || !panel->currentLine(&line) || !line.complete || line.uncertain ||
        line.rawFragment || !line.fragmentRefsComplete || line.text != expectedLine ||
        line.lastSeq != event.seq) {
        if (error)
            *error = QStringLiteral("当前终端筛选/组包未显示确切完整行；核对订阅与文本筛选");
        return false;
    }
    rememberTerminalLine(line);
    if (detail)
        *detail = QStringLiteral("%1 · %2 个原始分片 #%3→#%4")
                      .arg(line.text)
                      .arg(line.fragmentSeqs.size())
                      .arg(line.firstSeq)
                      .arg(line.lastSeq);
    return true;
}
bool MainWindow::runAcceptanceAction(const QString &key, QString *error) {
    if (error)
        error->clear();
    if (!acceptanceOnly_ || !storyPanel_) {
        if (error)
            *error = QStringLiteral("请先创建独立验收窗口");
        return false;
    }
    auto bad = [&](const QString &s) {
        if (error)
            *error = s;
        if (StepKeys.contains(key) || key == "start")
            updateStoryStep(
                DemoGuideStep{key,
                              DemoGuideStatus::Fail,
                              s,
                              storyVerified_ || key == "stop" || (key == "start" && !storyStarted_),
                              0,
                              {}});
        return false;
    };
    if (key == "start") {
        const QString base =
            QFileDialog::getExistingDirectory(this, QStringLiteral("选择验收输出父目录"), QDir::currentPath(),
                                              QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
        if (base.isEmpty()) {
            updateStoryStep(DemoGuideStep{
                "start", DemoGuideStatus::Pending, QStringLiteral("尚未选择输出目录"), true, 0, {}});
            return false;
        }
        QString why;
        if (startAcceptanceStory(base, &why))
            return true;
        if (storyStarted_)
            failStory(why);
        return bad(why);
    }
    if (key == "folder") {
        if (!storyFolder_.isEmpty() && localFolder(storyFolder_))
            return QDesktopServices::openUrl(QUrl::fromLocalFile(storyFolder_));
        return bad(QStringLiteral("尚无验收输出目录"));
    }
    if (key == "stop") {
        if (storyRunning_) {
            failStory(QStringLiteral("用户主动停止，部分证据保留"));
            return true;
        }
        stopTx();
        hub_->stopMock();
        hub_->pauseReplay();
        stopRecording();
        if (hub_->txArmed() || hub_->health().txDepth || hub_->recording() || hub_->isMockRunning())
            return bad(QStringLiteral("锁定/停止状态未确认"));
        updateStoryStep(DemoGuideStep{"stop",
                                      DemoGuideStatus::Pass,
                                      QStringLiteral("TX 锁定 · 模拟采集停止 · 待 TX 0 · 未录制"),
                                      true,
                                      0,
                                      {}});
        return true;
    }
    if (!storyVerified_)
        return bad(QStringLiteral("请先完成独立录制核验"));
    RawEvent e, anchor;
    QString why, detail;
    if (key == "uart" || key == "log" || key == "console") {
        auto *dock = key == "uart" ? uartDock_ : key == "log" ? logDock_ : consoleDock_;
        const QString role = key == "uart" ? "warn_final" : key == "log" ? "log_final" : "console_final";
        const QString line = key == "uart"  ? "[WARN] sensor"
                             : key == "log" ? "[INFO] bench OK"
                                            : "ACCEPT READY";
        if (!revealStoryTerminal(role, dock, line, &detail, &why) || !storyEvent(role, &e, &why))
            return bad(why);
        updateStoryStep(DemoGuideStep{key, DemoGuideStatus::Pass, detail, true, e.seq, {}});
    } else if (key == "can0" || key == "can1") {
        if (!storyEvent(key == "can0" ? "sensor_can0" : "sensor_can1", &e, &why) ||
            !storyEvent("warn_final", &anchor, &why))
            return bad(why);
        if (!navigateExactCan(e.seq, true))
            return bad(QStringLiteral("精确 CAN 原始事件未能在 Trace 显示"));
        nearbyAnchorSeq_ = anchor.seq;
        updateInspector();
        const auto delta = e.monoNs - anchor.monoNs;
        detail = QStringLiteral("%1 · %2 · %3 B / DLC %4 · %5")
                     .arg(e.channel, formatId(e.can.id))
                     .arg(e.can.data.size())
                     .arg(dlcForLen(e.can.data.size()))
                     .arg(hexBytes(e.can.data));
        updateStoryStep(DemoGuideStep{key, DemoGuideStatus::Pass, detail, true, e.seq, delta});
    } else if (key == "scope") {
        if (!storyEvent("sensor_can0", &e, &why))
            return bad(why);
        const auto samples = scope_->retainedSampleCount();
        if (scope_->seriesCount() < 2 || samples < 8)
            return bad(QStringLiteral("双通道 8 个实际 DBC 采样点尚未观察到"));
        showScope();
        scope_->setScaleMode(1);
        scope_->setWindowSeconds(2);
        scope_->setFollow(false);
        chooseEvent(e.seq);
        showStoryGuide();
        updateStoryStep(
            DemoGuideStep{key,
                          DemoGuideStatus::Pass,
                          QStringLiteral("CAN0/CAN1 各 4 个真实保留合成采样点；共享游标为精确序号"),
                          true,
                          e.seq,
                          {}});
    } else if (key == "dbc") {
        const auto before = hub_->totalCount();
        CanPacket packet;
        if (!tx_->prepareDbcDraft("CAN1", 0x321, false, true, true,
                                  {{"DemoLevel", 25}, {"Mode", 1}, {"DemoValue", 1000}},
                                  QStringLiteral("验收草稿 · 不发送"), &why, &packet))
            return bad(why);
        if (packet.id != 0x321 || !packet.fd || packet.extended || !packet.brs ||
            packet.data != QByteArray::fromHex("320103E80000000000000000") ||
            dlcForLen(packet.data.size()) != 9 || hub_->totalCount() != before || hub_->txArmed() ||
            hub_->health().txDepth)
            return bad(QStringLiteral("DBC 目标/字节/锁定校验不一致"));
        showTx();
        showStoryGuide();
        updateStoryStep(DemoGuideStep{key,
                                      DemoGuideStatus::Pass,
                                      QStringLiteral("CAN1 · 0x321 · FD/BRS 12 B/DLC9；观测 50%/TEST/4660 → "
                                                     "草稿 25%/ACTIVE/1000，HEX 已核对，仅预填"),
                                      true,
                                      0,
                                      {}});
    } else if (key == "bookmark") {
        if (!storyEvent("warn_final", &e, &why))
            return bad(why);
        bool matched = false;
        for (const auto &b : bookmarks_)
            if (b.seq == e.seq && b.monoNs == e.monoNs &&
                QFileInfo(b.file).absoluteFilePath() == QFileInfo(storyTracePath_).absoluteFilePath())
                matched = true;
        if (!matched)
            return bad(QStringLiteral("原始记录对应的准确书签未找到"));
        showTrace();
        goMarker(e.seq);
        uartDock_->show();
        uartDock_->raise();
        showStoryGuide();
        updateStoryStep(DemoGuideStep{key,
                                      DemoGuideStatus::Pass,
                                      QStringLiteral("已定位绑定本记录的准确 UART WARN 书签"),
                                      true,
                                      e.seq,
                                      {}});
    } else if (key == "reopen") {
        stopTx();
        hub_->stopMock();
        hub_->pauseReplay();
        stopRecording();
        if (hub_->replayMode())
            hub_->leaveReplay();
        if (!openProject(storyProjectPath_, &why) || !openReplayAt(storyTracePath_, &why))
            return bad(why);
        const auto readback = hub_->snapshot();
        const auto verified = DemoStory::verify(readback, storyToken_);
        if (!verified.valid || readback.size() != storyEvents_.size() ||
            !namedWorkspaces().contains(WorkspaceName) || scope_->seriesCount() < 2 || hub_->txArmed() ||
            hub_->health().txDepth || !markers_.contains(storyResult_.warnFinalSeq) ||
            !markers_.contains(storyResult_.can0Seq))
            return bad(QStringLiteral("重新打开的记录、命名布局、信号、书签或锁定未通过"));
        for (int i = 0; i < readback.size(); ++i)
            if (!sameRaw(readback.at(i), storyEvents_.at(i)))
                return bad(QStringLiteral("重新回放的原始身份及字节不同"));
        if (!storyEvent("warn_final", &e, &why))
            return bad(why);
        goMarker(e.seq);
        uartDock_->show();
        uartDock_->raise();
        showStoryGuide();
        updateStoryStep(DemoGuideStep{
            key,
            DemoGuideStatus::Pass,
            QStringLiteral("重新载入同一工程+18 条校验记录，命名布局/2书签/观察信号恢复，回放只读锁定"),
            true,
            e.seq,
            {}});
    } else
        return bad(QStringLiteral("未知验收操作"));
    return true;
}

QVector<quint64> MainWindow::nearbyCanSequences(quint64 anchor, qint64 withinNs, int limit) const {
    QVector<quint64> result;
    if (!anchor || withinNs < 0 || limit <= 0)
        return result;
    withinNs = qMin<qint64>(withinNs, 5000000000LL);
    limit = qMin(limit, 64);
    const auto events = hub_->snapshot();
    auto origin =
        std::find_if(events.cbegin(), events.cend(), [&](const RawEvent &e) { return e.seq == anchor; });
    if (origin == events.cend())
        return result;
    QVector<QPair<qint64, quint64>> candidates;
    for (const auto &e : events)
        if (!e.serial && e.seq != anchor) {
            const qint64 delta = e.monoNs - origin->monoNs;
            const qint64 distance = qAbs(delta);
            if (distance <= withinNs)
                candidates.append({distance, e.seq});
        }
    std::sort(candidates.begin(), candidates.end(), [](const auto &a, const auto &b) {
        return a.first == b.first ? a.second < b.second : a.first < b.first;
    });
    for (int i = 0; i < qMin(limit, int(candidates.size())); ++i)
        result.append(candidates.at(i).second);
    return result;
}
bool MainWindow::navigateExactCan(quint64 seq, bool adjust) {
    const auto events = hub_->snapshot();
    for (const auto &e : events)
        if (e.seq == seq && !e.serial) {
            if(deviceFirst_) {
                // Prefer an exact retained event already accepted by a
                // view's filters, then an explicitly permitted filter change.
                // Preflight never clears the local selection in losing views.
                for(int pass=0;pass<(adjust?2:1);++pass){
                    for(const auto &profile:registry_.views()) {
                        auto it=workspaceViews_.find(profile.id);
                        if(it==workspaceViews_.end()||!it->trace||!it->trace->canRevealEvent(seq,pass!=0))
                            continue;
                        if(!it->trace->revealEvent(seq,pass!=0))
                            continue;
                        showWorkspaceView(profile.id);
                        ensureWorkspaceView(ViewKind::Inspector);
                        chooseEvent(seq);return selected_==seq;
                    }
                }
                statusBar()->showMessage(QStringLiteral("请添加/绑定与此原始事件同一会话的 CAN Trace；离线历史需打开记录。"),4500);
                return false;
            }
            showTrace();
            propertyDock_->show();
            propertyDock_->raise();
            if (!trace_->revealEvent(seq, adjust))
                return false;
            chooseEvent(seq);
            return selected_ == seq;
        }
    return false;
}
void MainWindow::rememberTerminalLine(const TerminalLine &line) {
    if (!line.lastSeq)
        return;
    terminalEvidenceSeq_ = line.fragmentSeqs.contains(selected_) ? selected_ : line.lastSeq;
    const QString qualification = line.rawFragment ? QStringLiteral("原始片段")
                                  : line.complete && !line.uncertain && line.fragmentRefsComplete
                                      ? QStringLiteral("完整行")
                                      : QStringLiteral("部分/不确定行");
    terminalEvidence_ = QStringLiteral("%1 · %2 · %3 · 原始分片 %4 个 · #%5→#%6")
                            .arg(line.panelRole, line.channel, qualification)
                            .arg(line.fragmentSeqs.size())
                            .arg(line.firstSeq)
                            .arg(line.lastSeq);
    if (!line.fragmentRefsComplete)
        terminalEvidence_ += QStringLiteral("（引用受限）");
    if (terminalEvidenceSeq_ == selected_)
        updateInspector();
}
void MainWindow::showNearbyCanMenu(quint64 anchor) {
    const auto events = hub_->snapshot();
    const auto origin =
        std::find_if(events.cbegin(), events.cend(), [&](const RawEvent &e) { return e.seq == anchor; });
    if (origin == events.cend()) {
        statusBar()->showMessage(QStringLiteral("先选择当前有界历史中的准确原始事件"), 3500);
        return;
    }
    const quint64 scene = sceneGeneration_;
    QMenu menu(this);
    menu.addAction(observation::timeLabel(hub_) + QStringLiteral(" ±500 ms · 非同一帧 / 非因果"))
        ->setEnabled(false);
    menu.addAction(QStringLiteral("锚点 #%1 · %2").arg(anchor).arg(origin->channel))->setEnabled(false);
    menu.addSeparator();
    const auto candidates = nearbyCanSequences(anchor);
    if (candidates.isEmpty())
        menu.addAction(QStringLiteral("窗口内没有其他 CAN 原始事件"))->setEnabled(false);
    for (auto seq : candidates)
        for (const auto &e : events)
            if (e.seq == seq) {
                auto *a = menu.addAction(
                    QStringLiteral("%1  #%2  %3  %4  %5")
                        .arg(deltaText(e.monoNs - origin->monoNs))
                        .arg(seq)
                        .arg(e.channel, formatId(e.can.id), observation::direction(hub_, e.tx)));
                a->setData(QString::number(seq));
                break;
            }
    auto *back = nearbyAnchorSeq_
                     ? menu.addAction(QStringLiteral("返回上个准确锚点 #%1").arg(nearbyAnchorSeq_))
                     : nullptr;
    auto *chosen = menu.exec(QCursor::pos());
    if (!chosen)
        return;
    if (scene != sceneGeneration_) {
        statusBar()->showMessage(QStringLiteral("会话已切换；未使用旧候选事件"), 3000);
        return;
    }
    if (back && chosen == back) {
        const auto seq = nearbyAnchorSeq_;
        nearbyAnchorSeq_ = 0;
        chooseEvent(seq);
        return;
    }
    bool ok = false;
    const auto seq = chosen->data().toString().toULongLong(&ok);
    if (!ok)
        return;
    nearbyAnchorSeq_ = anchor;
    if (navigateExactCan(seq, true)) {
        updateInspector();
        statusBar()->showMessage(
            QStringLiteral("明确选择邻近原始 CAN #%1；原始锚点 #%2，显示筛选已定位，不推断因果")
                .arg(seq)
                .arg(anchor),
            5000);
    } else
        statusBar()->showMessage(QStringLiteral("邻近原始事件未能定位；请检查 Trace 通道绑定和缓存，或打开对应记录"), 4000);
}
} // namespace rd
