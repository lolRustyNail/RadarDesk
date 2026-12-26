// SPDX-License-Identifier: MIT
#pragma once
#include <QMainWindow>
#include <QVector>
#include <QString>
#include <QStringList>
#include <QMap>
#include <QHash>
#include <QElapsedTimer>
#include <QJsonObject>
#include "core/engine.h"
#include "core/demo_story.h"
#include "ui/demo_story_panel.h"
#include "ui/theme.h"
class QAction;
class QLabel;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QDockWidget;
class QTextBrowser;
class QTimer;
class QComboBox;
class QMenu;
class QSlider;
class QPushButton;
class QSpinBox;
class QPlainTextEdit;
class QTableWidget;
class QCloseEvent;
class QToolButton;
class QToolBar;
class QLineEdit;
class QVBoxLayout;
class QPoint;
namespace rd {
class TracePanel;
class TerminalPanel;
class TxPanel;
class TimelineWidget;
class SignalScope;
class DbcBrowser;
class SessionManager;
class FaultTriggerPanel;
class ChannelStatsPanel;
struct TriggerHit;
struct TerminalLine;
namespace drivers {
class SerialPanel;
class CanDevicePanel;
} // namespace drivers
class MainWindow final : public QMainWindow {
    Q_OBJECT
  public:
    explicit MainWindow(QWidget *parent = nullptr, bool acceptanceOnly = false);
    ~MainWindow() override;
    EventHub *hub() const {
        return hub_;
    }
    TracePanel *trace() const {
        return trace_;
    }
    TxPanel *txPanel() const {
        return tx_;
    }
    void showTrace();
    void showTx();
    void showScope();
    void showDbcBrowser();
    void showSessions();
    void showStats();
    void showCanDevice();
    void refreshAppearance();
    void setWorkbenchAppearance(rd::theme::Appearance appearance, bool persist = false);
    // Isolated synthetic evidence walkthrough. The standard workspace is never
    // overwritten by the example. The API is also used by the actual GUI smoke.
    bool startAcceptanceStory(const QString &parentFolder, QString *error = nullptr);
    bool runAcceptanceAction(const QString &key, QString *error = nullptr);
    bool acceptanceRunning() const {
        return storyRunning_;
    }
    bool acceptancePassed() const {
        return storyVerified_;
    }
    QString acceptanceRecordPath() const {
        return storyTracePath_;
    }
    QString acceptanceProjectPath() const {
        return storyProjectPath_;
    }
    QString acceptanceFolder() const {
        return storyFolder_;
    }
    DemoStoryResult acceptanceResult() const {
        return storyResult_;
    }
    QVector<quint64> nearbyCanSequences(quint64 anchor, qint64 withinNs = 500000000LL, int limit = 12) const;
    bool saveNamedWorkspace(const QString &name, bool replace = false);
    bool applyNamedWorkspace(const QString &name);
    void resetWorkspaceLayout();
    QStringList namedWorkspaces() const;
    bool addWatch(const QString &channel, quint32 id, bool extended, const QString &signal);
    bool startRecordingAt(const QString &path, QString *error = nullptr);
    bool openReplayAt(const QString &path, QString *error = nullptr);
    bool seekReplayAt(qint64 relativeNs, QString *error = nullptr);
    void stopRecording();
    void mark();
    void addLogWindow();
    void addConsoleWindow();
    bool saveProject(const QString &path, QString *error = nullptr);
    bool openProject(const QString &path, QString *error = nullptr);
    void setWorkspace(const QString &name);
    quint64 selectedSeq() const {
        return selected_;
    }

  protected:
    void closeEvent(QCloseEvent *) override;
  private slots:
    void chooseEvent(quint64 seq);
    void refreshState();
    void refreshBatch(const QVector<rd::RawEvent> &events);
    void updateReplayControls();

  private:
    EventHub *hub_ = nullptr;
    const bool acceptanceOnly_;
    DemoStoryPanel *storyPanel_ = nullptr;
    QDockWidget *storyDock_ = nullptr;
    QTimer *storyTimer_ = nullptr;
    bool storyStarted_ = false, storyRunning_ = false, storyVerified_ = false;
    bool storyFilterObserved_ = false;
    QString storyToken_, storyFolder_, storyTracePath_, storyProjectPath_, storyDbcPath_;
    QVector<DemoStoryStep> storySteps_;
    QVector<RawEvent> storyEvents_;
    DemoStoryResult storyResult_;
    DemoGuideSnapshot storyGuide_;
    int storyIndex_ = 0;
    quint64 nearbyAnchorSeq_ = 0;
    QString terminalEvidence_;
    quint64 terminalEvidenceSeq_ = 0;
    void buildStoryDock();
    void showStoryGuide();
    void launchAcceptanceWindow();
    void storyNext();
    void finishStory();
    void failStory(const QString &reason);
    void updateStoryStep(const DemoGuideStep &step);
    bool storyEvent(const QString &role, RawEvent *out, QString *error);
    bool revealStoryTerminal(const QString &role, QDockWidget *dock, const QString &line, QString *detail,
                             QString *error);
    bool navigateExactCan(quint64 seq, bool adjust);
    void showNearbyCanMenu(quint64 anchor);
    void rememberTerminalLine(const rd::TerminalLine &line);
    TracePanel *trace_ = nullptr;
    TxPanel *tx_ = nullptr;
    QTabWidget *tabs_ = nullptr;
    QWidget *txPage_ = nullptr;
    SignalScope *scope_ = nullptr;
    DbcBrowser *dbcBrowser_ = nullptr;
    SessionManager *sessions_ = nullptr;
    ChannelStatsPanel *stats_ = nullptr;
    FaultTriggerPanel *triggerPanel_ = nullptr;
    QDockWidget *triggerDock_ = nullptr;
    QTreeWidget *tree_ = nullptr;
    QLineEdit *projectSearch_ = nullptr;
    QLabel *modeChip_ = nullptr;
    QTextBrowser *inspector_ = nullptr;
    TimelineWidget *timeline_ = nullptr;
    QDockWidget *projectDock_ = nullptr, *propertyDock_ = nullptr, *consoleDock_ = nullptr,
                *logDock_ = nullptr, *uartDock_ = nullptr;
    QDockWidget *healthDock_ = nullptr, *watchDock_ = nullptr, *serialDock_ = nullptr,
                *canDeviceDock_ = nullptr;
    drivers::SerialPanel *serialPanel_ = nullptr;
    drivers::CanDevicePanel *canDevicePanel_ = nullptr;
    bool closeAfterCan_ = false;
    QTextBrowser *healthView_ = nullptr;
    QPlainTextEdit *diagnosticLog_ = nullptr;
    QSpinBox *rateControl_ = nullptr;
    QTableWidget *watchTable_ = nullptr;
    QWidget *replayBar_ = nullptr;
    QPushButton *playReplay_ = nullptr, *previousMarker_ = nullptr, *nextMarker_ = nullptr,
                *exportCsv_ = nullptr;
    QSlider *replaySlider_ = nullptr;
    QTimer *replaySeekDebounce_ = nullptr;
    qint64 pendingReplaySeek_ = -1;
    bool replaySeeking_ = false;
    QComboBox *replaySpeed_ = nullptr;
    QLabel *replayTime_ = nullptr;
    QElapsedTimer healthClock_;
    quint64 lastHealthAccepted_ = 0;
    qint64 lastHealthMs_ = 0;
    double measuredRate_ = 0;
    QString lastHealthHtml_, lastInspectorHtml_;
    struct Watch {
        QString channel;
        quint32 id = 0;
        bool extended = false;
        QString signalName, unit, value, status;
        qint64 timeNs = 0;
        qint64 wallMs = 0;
        quint64 lastSeq = 0;
        QString sourceKey, definitionKey;
        quint64 epoch = 0;
        bool pendingGap = false;
    };
    QVector<Watch> watches_;
    struct WatchProgress {
        quint64 epoch = 0, last = 0;
    };
    QHash<QString, WatchProgress> watchProgress_;
    QElapsedTimer watchUiClock_;
    bool watchUiDirty_ = false;
    QMenu *viewMenu_ = nullptr;
    QComboBox *workspaceCombo_ = nullptr;
    QAction *startAction_ = nullptr, *recordAction_ = nullptr, *replayAction_ = nullptr,
            *armAction_ = nullptr, *freezeAction_ = nullptr, *timelineAction_ = nullptr;
    QLabel *simLabel_ = nullptr, *healthLabel_ = nullptr, *timeLabel_ = nullptr;
    QVector<QDockWidget *> extraDocks_;
    quint64 selected_ = 0;
    bool selectedUnavailable_ = false;
    QVector<quint64> markers_;
    QMap<quint64, qint64> markerTimes_;
    QMap<quint64, QString> markerLabels_;
    struct Bookmark {
        quint64 seq = 0;
        qint64 monoNs = 0;
        QString file, label;
        quint64 scene = 0;
    };
    QVector<Bookmark> bookmarks_;
    qint64 replayBaseNs_ = 0;
    QString markSession_, openingReplayPath_;
    QString liveRecordPath_, sessionUiPath_, referencedRecordPath_;
    quint64 recordStartSeq_ = 0, recordEndSeq_ = 0, recordScene_ = 0;
    bool sessionUiRecording_ = false, wasRecording_ = false;
    bool faultExportPending_ = false;
    quint64 sceneGeneration_ = 1;
    int logCount_ = 1, consoleCount_ = 1;
    QString projectPath_, dbcPath_, recordPath_, workspaceName_ = "daily";
    bool restoring_ = false, selectingEvent_ = false;
    int treeMockMode_ = -1;
    void arrangeTerminals(bool tabbed);
    QJsonObject namedLayouts_;
    QByteArray defaultLayout_, layoutBeforeTx_;
    QVector<QDockWidget *> hiddenForTx_;
    bool txFocus_ = false, workspaceFocus_ = false;
    void updateFocus();
    void refreshWorkspaceList();
    void filterTree(const QString &);
    QString currentPrimaryView() const;
    void setPrimaryView(const QString &);
    QDockWidget *addTerminal(const QString &kind, const QString &objectName, const QString &title);
    void buildTree();
    void buildMenusAndToolbar();
    void buildActivityRail();
    void syncActivityRail();
    void toggleExplorer();
    void toggleInspectorSidebar();
    void showPreferences();
    void updateWorkspaceHeader();
    void ensureActivityRail();
    QToolBar *activityRail_ = nullptr;
    QAction *activityExplorer_ = nullptr, *activityInspector_ = nullptr, *activityTheme_ = nullptr;
    QVector<QAction *> activityViews_;
    QVector<QDockWidget *> inspectorRestore_;
    QLabel *workspaceHeader_ = nullptr;
    bool inspectorCollapsed_ = false;
    bool explorerSelected_ = true;
    QDockWidget *lastRightDock_ = nullptr;
    bool changingInspector_ = false;
    bool refreshingAppearance_ = false;

    void buildStatus();
    void updateInspector();
    void updateTimeline();
    void updateTree();
    void stopTx();
    void chooseRecord();
    void chooseReplay();
    void chooseDbc();
    void buildHealthDock();
    void buildWatchDock();
    void buildReplayControls(QVBoxLayout *layout, QWidget *parent);
    void refreshHealth();
    void updateWatches(const QVector<rd::RawEvent> &, int onlyWatch = -1, bool historical = false);
    void refreshDbBrowser(const QString &channel);
    void syncScopeSeries();
    void addDemoWatches();
    void refreshWatchTable();
    void pinWatch();
    void goMarker(quint64 seq);
    void markerStep(int delta);
    void exportSession();
    void exportFaultWindow();
    void chooseRecoverTrace();
    void syncSessionUi();
    void activateBookmarks();
    bool addBookmark(quint64 seq, qint64 monoNs, const QString &label);
    void addAutoBookmark(const TriggerHit &);
    QJsonObject recordingMetadata() const;
    void treeMenu(const QPoint &pos);
    void updateModeBanner();
    void appendDiagnostic(const QString &);
};
} // namespace rd
