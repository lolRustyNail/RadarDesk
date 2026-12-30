// SPDX-License-Identifier: MIT
#pragma once
#include <QMainWindow>
#include <QVector>
#include <QString>
#include <QStringList>
#include <QMap>
#include <QHash>
#include <QSet>
#include <QElapsedTimer>
#include <QJsonObject>
#include "core/engine.h"
#include "core/workspace_registry.h"
#include "core/demo_story.h"
#include "ui/demo_story_panel.h"
#include "ui/theme.h"
class QAction;
class QLabel;
class QTabWidget;
class QStackedWidget;
class QCheckBox;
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
class QResizeEvent;
class QToolButton;
class QToolBar;
class QLineEdit;
class QVBoxLayout;
class QPoint;
namespace rd {
class TracePanel;
class SourcePane;
class WorkspaceWelcome;
class WorkspaceDesktopStrip;
class FreeWorkspaceCanvas;
class TerminalPanel;
class TxPanel;
class TimelineWidget;
class SignalScope;
class DbcBrowser;
class SessionManager;
struct SessionInfo;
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
    explicit MainWindow(QWidget *parent = nullptr, bool acceptanceOnly = false, bool demoWorkspace = false);
    ~MainWindow() override;
    bool deviceWorkspaceMode() const { return deviceFirst_; }
    const WorkspaceRegistry &workspaceRegistry() const { return registry_; }
    bool addWorkspaceDevice(DeviceKind, const QString &label, const QString &port = {},
                            int canIndex = 0, QString *id = nullptr, QString *error = nullptr);
    bool removeWorkspaceDevice(const QString &id, QString *error = nullptr);
    bool renameWorkspaceDevice(const QString &id, const QString &label, QString *error = nullptr);
    bool editWorkspaceDevice(const QString &id, const QString &label, const QString &port, int canIndex,
                             QString *resultId = nullptr, QString *error = nullptr);
    bool addWorkspaceView(ViewKind, const QString &id = {}, const QString &title = {},
                          QString *createdId = nullptr, QString *error = nullptr);
    bool bindWorkspaceView(const QString &id, const QString &endpoint, QString *error = nullptr);
    bool removeWorkspaceView(const QString &id);
    bool renameWorkspaceView(const QString &id, const QString &title, QString *error = nullptr);
    bool hideWorkspaceView(const QString &id);
    bool workspaceViewVisible(const QString &id, bool logicalBeforeFocus = false) const;
    bool setWorkspaceControlCompact(const QString &id, bool compact);
    bool workspaceControlCompact(const QString &id) const;
    void showWorkspaceView(const QString &id);
    void moveWorkspaceViewToDock(const QString &id);
    void moveWorkspaceViewToTabs(const QString &id);
    bool workspaceFreeLayout() const { return deviceFirst_ && freeWorkspaceMode_; }
    FreeWorkspaceCanvas *workspaceFreeCanvas() const { return freeCanvas_; }
    void setWorkspaceFreeLayout(bool enabled);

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
    void setWorkbenchFontSize(int points, bool persist = false);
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
    // Shared read-only installer handoff gate, including pending file-transaction cleanup.
    bool updateInstallIdle() const;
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
    void resizeEvent(QResizeEvent *) override;
    QMenu *createPopupMenu() override;
  private slots:
    void chooseEvent(quint64 seq);
    void refreshState();
    void refreshBatch(const QVector<rd::RawEvent> &events);
    void updateReplayControls();

  private:
    EventHub *hub_ = nullptr;
    const bool acceptanceOnly_;
    const bool deviceFirst_;
    WorkspaceRegistry registry_;
    struct ManagedView {
        SourcePane *pane = nullptr;
        QWidget *content = nullptr;
        QDockWidget *dock = nullptr;
        TracePanel *trace = nullptr;
        TerminalPanel *terminal = nullptr;
        TxPanel *tx = nullptr;
        QLineEdit *uartInput = nullptr;
        QPushButton *uartSend = nullptr;
        QCheckBox *uartHex = nullptr;
        QComboBox *uartSuffix = nullptr;
        QString appliedBinding;
        bool dynamicContent = false;
        bool compactTitle = false; // presentation only; never changes binding or receive state
    };
    QHash<QString, ManagedView> workspaceViews_;
    std::weak_ptr<const EventHub::ReplayArchive> workspaceReplayArchive_;
    QHash<QString, QString> replayViewBindings_; // explicit transient recorded-channel selectors
    QStackedWidget *workspacePages_ = nullptr;
    WorkspaceWelcome *welcome_ = nullptr;
    FreeWorkspaceCanvas *freeCanvas_ = nullptr;
    WorkspaceDesktopStrip *desktopStrip_ = nullptr;
    quint64 desktopRequestGeneration_ = 0;
    QAction *classicRailAction_ = nullptr;
    bool classicRailVisible_ = false;
    bool freeWorkspaceMode_ = true;
    QJsonObject freeCanvasCache_;
    QByteArray dockLayoutBeforeFree_;
    QStringList dockTabsBeforeFree_;
    QSet<QString> dockViewsBeforeFree_;
    QAction *freeLayoutAction_ = nullptr, *canvasTileAction_ = nullptr, *canvasCascadeAction_ = nullptr;
    void updateDeviceToolbarDensity();
    void updateDeviceDockCorners();
    void attachWorkspaceCanvasControl(const QString &id, bool visible);
    void detachWorkspaceCanvasControl(const QString &id);
    QByteArray workspaceDockState() const;
    QStringList logicalDockTabs() const;
    void updateCanvasActions();
    bool workspaceKindVisible(ViewKind kind) const;
    bool workspaceReady_ = false, workspaceRefreshing_ = false, workspaceRefreshPending_ = false;
    bool workspacePresentationChanging_ = false, workspaceReplayWasActive_ = false;
    QString workspaceTreeSignature_;
    QString workspaceLastView_;
    QString workspaceSerialConfigId_;
    QJsonObject dormantDeviceSettings_;
    QAction *workspaceFocusAction_ = nullptr;
    QAction *workspaceCompactActiveAction_ = nullptr;
    QMetaObject::Connection workspaceFocusTracking_;
    QString workspaceCompactTarget() const;
    void updateWorkspaceCompactAction();
    void restoreWorkspaceCompactPreferences(const QJsonObject &nodes);
    void initializeDeviceWorkspace();
    void buildDeviceMenusAndToolbar();
    void chooseWorkspaceDevice();
    void chooseEditWorkspaceDevice(const QString &id);
    void renameWorkspaceTreeSelection();
    void removeWorkspaceTreeSelection();
    QString workspaceTreeDeviceId() const;
    bool workspaceDeviceBusy(const DeviceProfile &) const;
    void refreshWorkspaceDeviceTitle(const QString &id);
    void chooseWorkspaceView();
    void showWorkspaceDevice(const QString &id);
    void ensureWorkspaceView(ViewKind kind);
    void openPhysicalEndpointTrace(const QString &endpointId);
    void updateWorkspaceTree();
    void workspaceTreeMenu(const QPoint &);
    void syncWorkspaceDevices();
    QJsonObject workspaceDeviceSettings() const;
    void restoreWorkspaceDeviceSettings(const QJsonObject &);
    void toggleWorkspaceFocus();
    void tileWorkspaceControls();
    void refreshWorkspaceBindings();
    void hideUnregisteredDocks();
    void syncWorkspaceCanvas();
    void selectVisibleWorkspaceView(const QString &preferred = {}, bool preferCentral = false);
    void placeWorkspaceMainView(const QString &id, bool docked);
    void observeWorkspaceDock(QDockWidget *dock);
    QJsonObject workspacePresentation() const;
    bool validateWorkspacePresentation(const QJsonValue &, const WorkspaceRegistry &, bool allowSubset, QString *error) const;
    void prepareWorkspacePresentation(const QJsonObject &);
    void applyWorkspacePresentation(const QJsonObject &);
    void forgetNamedWorkspaceView(const QString &id);
    bool createWorkspaceViewUi(const ViewProfile &);
    void resetWorkspaceViewBinding(ManagedView &);
    void sendWorkspaceUart(const QString &id);
    void chooseOpenProject();
    bool chooseSaveProject(bool as = false, QWidget *dialogParent = nullptr);
    void replaceWorkspaceRegistry(const WorkspaceRegistry &);
    bool validateWorkspaceRegistry(const WorkspaceRegistry &, QString *error) const;
    void openLegacyDemo();
    void syncWorkspaceViewSettings(const QJsonObject &, bool applyPresentation = true);
    QJsonObject workspaceViewSettings() const;
    TerminalPanel *terminalForDock(QDockWidget *) const;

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
    void syncEventSelection(quint64 seq, TerminalPanel *origin);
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
    // Explicit replay navigation lease: a deferred Curve cursor or indexed
    // worker must not overtake a later user request in the same scene.
    quint64 replayNavigationIntent_ = 0;
    bool replaySeeking_ = false, replayOpening_ = false, replayFinding_ = false;
    QComboBox *replaySpeed_ = nullptr;
    QElapsedTimer healthClock_;
    quint64 lastHealthAccepted_ = 0;
    qint64 lastHealthMs_ = 0;
    double measuredRate_ = 0;
    QString lastHealthHtml_, lastInspectorHtml_;
    QString replayDbcTooltip_;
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
            *freezeAction_ = nullptr, *timelineAction_ = nullptr,
            *archiveSearchAction_ = nullptr, *replayPlayAction_ = nullptr, *sessionCsvAction_ = nullptr;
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
        QString viewId; // optional, stable workspace instance; never a title/channel
        bool viewRemoved = false; // a removed ID must not resolve to a later, unrelated instance
        QByteArray fileSha256;    // 32 original-byte digest bytes; empty for legacy/unfinalized references
    };
    enum class BookmarkFileState { Other, Exact, Replaced, Legacy, MovedCopy, LegacyOther };
    BookmarkFileState bookmarkFileState(const Bookmark &) const;
    bool bookmarkActive(const Bookmark &) const;
    bool hasBookmarkSourceReview() const;
    void showBookmarkSourceReview();
    QVector<Bookmark> bookmarks_;
    QString selectedEventView_, observingEventView_;
    QString bookmarkViewFor(const QWidget *widget) const;
    bool isBookmarkView(const QString &id) const;
    void markFrom(const QWidget *widget);
    void forgetBookmarkView(const QString &id);
    qint64 replayBaseNs_ = 0;
    QString markSession_, openingReplayPath_;
    QString liveRecordPath_, sessionUiPath_, referencedRecordPath_;
    quint64 recordStartSeq_ = 0, recordEndSeq_ = 0, recordScene_ = 0;
    bool sessionUiRecording_ = false;
    QByteArray appliedRecordingIdentity_;
    bool faultExportPending_ = false;
    quint64 faultWindowRequest_ = 0;
    QAction *cancelFaultWindow_ = nullptr;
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
    QAction *addSessionCsvAction(QMenu *sessionMenu);
    bool hasCsvSource() const;
    enum class ReplayOpenView { ShowTrace, PreserveWorkspace };
    bool openReplayWithView(const QString &path, QString *error, ReplayOpenView view);
    void addArchiveSearchAction(QMenu *sessionMenu);
    void addUpdateAction(QMenu *help);
    bool canSearchReplayArchive() const;
    void searchReplayArchive();
    void chooseDbcForChannel(const QString &channel);
    void buildHealthDock();
    void buildWatchDock();
    void buildReplayControls(QVBoxLayout *layout, QWidget *parent);
    void addReplayPlayAction(QMenu *sessionMenu);
    bool canToggleReplayPlayback() const;
    void toggleReplayPlayback();
    void refreshHealth();
    void updateWatches(const QVector<rd::RawEvent> &, int onlyWatch = -1, bool historical = false);
    void refreshDbBrowser(const QString &channel);
    void refreshReplayDbcProvenance();
    void syncScopeSeries();
    void addDemoWatches();
    void refreshWatchTable();
    void pinWatch();
    void connectTraceSignalLink(TracePanel *);
    void inspectTraceSignals(TracePanel *, quint64 seq, quint64 scene);
    bool addWatchTarget(const QString &channel, quint32 id, bool ext, const QString &name, bool focusWatch);
    enum class ReplaySeekResult { Failed, Missing, Cancelled, Stale, Applied };
    ReplaySeekResult seekReplayResult(qint64 relativeNs, QString *error);
    ReplaySeekResult seekExactReplayResult(quint64 seq, qint64 monoNs, QString *error);
    enum class MarkerLocation { Unavailable, Cancelled, Cached, Sought };
    void cancelPendingReplaySeek();
    MarkerLocation goMarker(quint64 seq);
    void activateTreeBookmark(QTreeWidgetItem *item);
    struct BookmarkNeighbors { quint64 previous = 0, next = 0; };
    BookmarkNeighbors bookmarkNeighbors() const;
    void markerStep(int delta);
    QAction *bookmarkRemovalAction(QMenu *menu, quint64 seq);
    void removeCurrentBookmark(quint64 seq);
    void exportSession();
    void exportFaultWindow();
    void exportReplayFaultWindow(qint64 center);
    void addFaultCancelAction(QMenu *);
    void chooseRecoverTrace();
    void syncSessionUi(const SessionInfo *validatedReplay = nullptr);
    void activateBookmarks();
    bool addBookmark(quint64 seq, qint64 monoNs, const QString &label, const QString &viewId = {}, bool manual = false);
    void addAutoBookmark(const TriggerHit &);
    QJsonObject recordingMetadata() const;
    void treeMenu(const QPoint &pos);
    void updateModeBanner();
    void appendDiagnostic(const QString &);
};
} // namespace rd
