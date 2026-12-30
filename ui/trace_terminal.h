// SPDX-License-Identifier: MIT
#pragma once
#include <QWidget>
#include <functional>
#include <QHash>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QPointer>
#include "core/engine.h"
#include "ui/terminal_highlight.h"
class QTableView;
class QComboBox;
class QLineEdit;
class QCheckBox;
class QSpinBox;
class QTimer;
class QPushButton;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QSortFilterProxyModel;
class QMenu;
class QDialog;
class QHBoxLayout;
class QGridLayout;
class QVBoxLayout;

namespace rd {
struct CanRxFilter {
    QString channel;
    quint32 id = 0;
    // 0 = any, 1 = standard / Classic, 2 = extended / FD.
    int idFormat = 0, frameFormat = 0;
    bool valid = false;
    bool matches(const QString &ch, quint32 frameId, bool extended, bool fd, bool tx) const {
        return valid && !tx && channel == ch && id == frameId &&
               (idFormat == 0 || (idFormat == 2) == extended) &&
               (frameFormat == 0 || (frameFormat == 2) == fd);
    }
    bool operator==(const CanRxFilter &other) const {
        return channel == other.channel && id == other.id && idFormat == other.idFormat &&
               frameFormat == other.frameFormat && valid == other.valid;
    }
};
struct TerminalLine {
    QString sourceKey, channel, text, panelRole;
    quint32 canId = 0;
    bool serial = false, extended = false, fd = false;
    QVector<quint64> fragmentSeqs;
    quint64 firstSeq = 0, lastSeq = 0;
    qint64 firstMonoNs = 0, lastMonoNs = 0;
    quint64 epoch = 0;
    bool complete = false, uncertain = false, replay = false;
    bool tx = false, rawFragment = false, fragmentRefsComplete = true;
    QString boundaryReason;
};
class TerminalHighlightDelegate;
class TraceModel;
class TraceProxy;
class TracePanel : public QWidget {
    Q_OBJECT
  public:
    explicit TracePanel(EventHub *, QWidget *parent = nullptr);
    ~TracePanel() override;
    void selectSeq(quint64);
    // Shared observation is a separate marker, never a selection, filter,
    // scroll/follow, freeze or aggregate-mode command.
    void syncSharedCursor(quint64 seq);
    // Preflight exact navigation without clearing or selecting rows, so a
    // failed candidate does not disturb independent Trace windows.
    bool canRevealEvent(quint64 seq, bool adjustDisplayOnly = false);
    // Route ID-level statistics to the effective binding, not a saved alias.
    bool matchesWorkspaceChannel(const QString &) const;
    bool focusIdFilter(const QString &channel, quint32 id, bool extended);
    // True only when the exact retained CAN raw event is selected.
    // adjustDisplayOnly explicitly allows replacing conflicting view filters.
    bool revealEvent(quint64 seq, bool adjustDisplayOnly = false);
    void setChannelFilter(const QString &);
    void setWorkspaceBinding(const QString &channel, bool online, quint64 generation = 0, bool replaySource = false);
    // Presentation only: the real enclosing SourcePane already identifies the bound source.
    void setOuterBindingHeader(bool provided);
    // Fresh managed instance: unbind and clear view-local settings/history; the hub is unchanged.
    void resetWorkspaceConfiguration();
    void showAggregate(bool);
    void setFrozen(bool);
    void setChangedOnly(bool);
    // Name keys: low CAN ID, set 0x80000000 for an extended ID.
    void setDbcNames(const QString &channel, const QHash<quint64, QString> &names);
    void focusFilter(const QString &channel, quint32 id, bool extended, bool fd, bool tx);
    bool signalFrame(quint64 seq, quint64 scene, RawEvent *out) const;
    using DecodeSignals = std::function<QList<QStringList>(const RawEvent &)>;
    void setSignalDecoder(DecodeSignals decoder);
    bool exportVisibleCsv(const QString &path, QString *error = nullptr) const;
    bool saveFilterPreset(const QString &name, bool replace = false);
    bool applyFilterPreset(const QString &name);
    void resetColumns();
    void refreshTheme();
    QJsonObject config() const;
    void applyConfig(const QJsonObject &);
    QSize minimumSizeHint() const override;
  signals:
    void eventSelected(quint64);
    void eventMarked(quint64);
    void signalFrameRequested(quint64 seq, quint64 scene);
    void configChanged();

  protected:
    void showEvent(QShowEvent *) override;
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    EventHub *hub_;
    TraceModel *model_;
    TraceProxy *proxy_;
    QTableView *table_;
    QComboBox *channel_, *direction_, *view_, *frameType_, *idFormat_, *idMode_, *presets_;
    QLineEdit *id_, *hex_, *timeFilter_, *nameFilter_, *lengthFilter_;
    QCheckBox *frozenCheck_, *follow_, *changedOnly_;
    QTimer *filterTimer_;
    QLineEdit *search_;
    QLabel *status_, *filterStatus_, *emptyHint_;
    QPushButton *restoreDisplay_;
    // A display boundary is local to this instance and source/session; never saved to a project.
    quint64 displayCutoff_ = 0, lastObserved_ = 0;
    int chronologicalSort_ = 0;
    Qt::SortOrder chronologicalOrder_ = Qt::AscendingOrder;
    bool switchingSort_ = false;
    void changeViewSort(bool aggregate);
    void clearDisplayedFrames();
    void restoreDisplayedFrames();
    // Same actual controls move between wide rows and compact tools. The table,
    // proxy/model, filters and selection never change as a result of layout.
    QWidget *wideFilterHost_ = nullptr, *wideActionHost_ = nullptr, *compactHost_ = nullptr;
    QHBoxLayout *wideActionRow_ = nullptr, *compactRow_ = nullptr;
    QDialog *compactTools_ = nullptr;
    QGridLayout *toolsGrid_ = nullptr;
    QLabel *channelCaption_ = nullptr, *directionCaption_ = nullptr, *compactSummary_ = nullptr, *toolsStatus_ = nullptr;
    QPushButton *clearButton_ = nullptr, *advancedButton_ = nullptr, *nextButton_ = nullptr,
                *columnButton_ = nullptr, *moreButton_ = nullptr, *toolsButton_ = nullptr;
    QList<QPointer<QWidget>> adaptiveAncestors_;
    bool outerBindingHeader_ = false, compactLayout_ = false, compactDirect_ = false, compactTight_ = false,
         adaptiveReady_ = false, adaptivePending_ = false;
    void scheduleAdaptiveLayout();
    void applyAdaptiveLayout();
    void watchAdaptiveAncestors();
    QSize availableViewport() const;
    int minimumDataTableHeight() const;
    void refreshCompactSummary(const QString &cursor = {});
    bool hideDuplicateChannel() const;
    void placeAdaptiveControls(bool compact, bool direct);
    QJsonObject savedPresets_;
    QHash<int, int> columnWidths_;
    bool restoringConfig_ = false, nameColumnTouched_ = false;
    QMenu *columns_;
    bool frozen_ = false, autoScrolling_ = false;
    quint64 lastNotifiedSeq_ = 0, sceneGeneration_ = 0, sharedCursorSeq_ = 0;
    QString linkMessage_;
    bool workspaceManaged_ = false, workspaceOnline_ = false, workspaceReplay_ = false, workspaceHadSession_ = false;
    QString workspaceChannel_;
    quint64 workspaceGeneration_ = 0, workspaceEpoch_ = 0, workspaceBindingRevision_ = 0;
    bool acceptsWorkspaceEvent(const RawEvent &) const;
    QVector<RawEvent> workspaceSnapshot() const;
    void enforceWorkspaceChannel();
    void filtersChanged();
    void refreshStatus();
    void copySelection();
    void nextMatch();
    void followLatest();
    QJsonObject filterConfig() const;
    void applyFilterConfig(const QJsonObject &);
    void refreshPresetList();
    void refreshColumnMenu();
    void updatePeriodColumns(bool aggregate);
    void contextMenu(const QPoint &);
};

class TerminalPanel : public QWidget {
    Q_OBJECT
  public:
    enum class Kind { Console, Log, Uart };
    explicit TerminalPanel(EventHub *, Kind, QWidget *parent = nullptr);
    ~TerminalPanel() override;
    void setChannel(const QString &);
    void setWorkspaceBinding(const QString &channel, bool online, quint64 generation = 0, bool replaySource = false);
    // Presentation only: an enclosing SourcePane already owns the binding and
    // connection/permission chip. Standalone terminals keep their own fields.
    void setOuterBindingHeader(bool provided);
    // The UART sender remains the workbench-owned, existing widget. Only its
    // outer row may be compressed while the actual send button is locked.
    void setWorkspaceUartCommandRow(QWidget *, QPushButton *);
    // Fresh managed instance: unbind and clear view-local settings/history; the hub is unchanged.
    void resetWorkspaceConfiguration();
    void selectSeq(quint64);
    bool revealLine(quint64 seq);
    bool currentLine(TerminalLine *out) const;
    bool requestRevealCurrent();
    bool requestNearbyCurrent();
    bool passiveLogSubscription(CanRxFilter *out) const;
    HighlightRules highlightRules() const;
    // Changes display only: no rebuilding, filtering, raw events or transport authorization.
    bool setHighlightRules(const HighlightRules &, QString *error = nullptr);
    void refreshTheme();
    QJsonObject config() const;
    void applyConfig(const QJsonObject &);
  signals:
    void eventSelected(quint64);
    void configChanged();
    void textLineReady(const rd::TerminalLine &line);
    void lineSelected(const rd::TerminalLine &line);
    void revealRequested(quint64 seq);
    void nearbyCanRequested(quint64 seq);

  protected:
    void showEvent(QShowEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void changeEvent(QEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  private:
    struct Stream {
        QByteArray pending;
        quint64 firstSeq = 0, lastSeq = 0;
        qint64 firstNs = 0;
        QVector<quint64> fragments;
        qint64 lastArrivalMs = 0;
        RawEvent lastEvent;
    };
    EventHub *hub_;
    Kind kind_;
    QComboBox *channel_, *codec_, *framing_;
    QComboBox *rxIdFormat_ = nullptr, *rxFrameFormat_ = nullptr;
    CanRxFilter appliedRx_;
    QLineEdit *rx_ = nullptr, *tx_ = nullptr, *input_ = nullptr, *filter_ = nullptr;
    QCheckBox *follow_ = nullptr;
    QSpinBox *timeout_ = nullptr;
    QTimer *timeoutTimer_ = nullptr, *filterTimer_ = nullptr;
    QElapsedTimer arrivalClock_;
    quint64 rolledLines_ = 0, partialCount_ = 0, sourceGapCount_ = 0;
    qint64 viewBytes_ = 0;
    QCheckBox *fd_ = nullptr, *brs_ = nullptr, *extended_ = nullptr, *hex_ = nullptr;
    QPushButton *send_ = nullptr, *highlightButton_ = nullptr;
    QLabel *state_, *pending_;
    QWidget *bindingBar_ = nullptr, *filterRow_ = nullptr, *filterBar_ = nullptr, *dataHost_ = nullptr;
    QWidget *settingsBody_ = nullptr, *commandRow_ = nullptr;
    QVBoxLayout *bodyLayout_ = nullptr, *settingsLayout_ = nullptr;
    QHBoxLayout *filterRowLayout_ = nullptr, *dataLayout_ = nullptr;
    QPushButton *settingsButton_ = nullptr;
    QMenu *settingsMenu_ = nullptr;
    QPointer<QWidget> observedSourcePane_, observedViewport_, uartCommandRow_;
    QPointer<QPushButton> uartCommandButton_;
    bool compactData_ = false, compactUpdateQueued_ = false;
    int ordinaryHeight_ = 0, ordinaryWidth_ = 0;
    void queueCompactPresentation();
    void updateCompactPresentation();
    void updateCompactCommandPresentation();
    void updateCompactIndicator();
    bool outerBindingHeader_ = false;
    QListWidget *lines_;
    TerminalHighlightDelegate *highlightDelegate_ = nullptr;
    QString highlightConfigWarning_;
    QHash<QString, Stream> streams_;
    struct SourceProgress {
        quint64 epoch = 0, last = 0;
        bool uncertain = false;
    };
    QHash<QString, SourceProgress> sourceProgress_;
    bool rebuilding_ = false, autoScrolling_ = false;
    quint64 highestSeenSeq_ = 0, focusedFragmentSeq_ = 0;
    QListWidgetItem *lastNotifiedItem_ = nullptr;
    quint64 lineGeneration_ = 0;
    QString linkFeedback_;
    bool workspaceManaged_ = false, workspaceOnline_ = false, workspaceReplay_ = false, workspaceHadSession_ = false;
    QString workspaceChannel_;
    quint64 workspaceGeneration_ = 0, workspaceEpoch_ = 0, workspaceBindingRevision_ = 0;
    bool acceptsWorkspaceEvent(const RawEvent &) const;
    bool managedCanSend() const;
    void enforceWorkspaceChannel();
    void updateBindingPresentation();
    bool refreshConfig();
    CanRxFilter currentRxFilter() const;
    void rebuild();
    void ingest(const QVector<RawEvent> &);
    struct LineBatch;
    void publishLines(const LineBatch &);
    void consume(LineBatch &, const RawEvent &);
    void appendLine(LineBatch &, const RawEvent &, const QString &, const QByteArray &, quint64, bool,
                    const QVector<quint64> &fragments = {}, const QString &reason = {},
                    qint64 firstMonoNs = -1);
    void applyViewFilter();
    void flushTimeouts();
    void refreshPending();
    void notifyLineSelection(QListWidgetItem *);
    void terminalContextMenu(const QPoint &);
    bool retainedRaw(quint64, RawEvent *) const;
    void followLatest();
    void copySelection();
    void saveView();
    void nextMatch();
    void updateState();
    void sendCommand();
    void showHighlightRules();
    void updateHighlightPresentation();
};
} // namespace rd

Q_DECLARE_METATYPE(rd::TerminalLine)
