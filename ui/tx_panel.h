// SPDX-License-Identifier: MIT
#pragma once
#include "ui/can_tx_inspector_state.h"
#include <QWidget>
#include <QVector>
#include <QMap>
#include <QJsonObject>
#include "core/engine.h"
#include "core/tx_draft_exchange.h"
#include "dbc/dbc.h"

class QComboBox;
class QLineEdit;
class QCheckBox;
class QSpinBox;
class QTableWidget;
class QStackedWidget;
class QLabel;
class QPushButton;
class QTimer;
class QEvent;
class QAction;

namespace rd {
namespace draftfixture { struct Access; }
class TxPanel : public QWidget {
    Q_OBJECT
  public:
    explicit TxPanel(EventHub *hub, QWidget *parent = nullptr, bool demoExamples = false);
    // Managed workspace binding: empty/unrecognized alias means unbound.
    // Generation comes only from the device registry/actual hub lifecycle.
    void setWorkspaceBinding(const QString &channel, bool online, quint64 generation = 0);
    // Inspector only: reports selected channel and existing gate without modifying them.
    TxInspectorBinding inspectorBinding() const;
    ~TxPanel() override;
    void stopAll();
    // Explicit control removal: discard drafts and permission, retain project DBC mappings.
    void clearWorkspaceDrafts();
    void refreshTheme();
    bool loadDbc(const QString &path, QString *error = nullptr);
    bool loadDbc(const QString &channel, const QString &path, QString *error = nullptr);
    const DbcDatabase &database() const {
        return databases_[0];
    }
    const DbcDatabase &database(const QString &channel) const {
        return databases_[channel == QStringLiteral("CAN1") ? 1 : 0];
    }
    QString dbcPath() const {
        return paths_[0];
    }
    QString dbcPath(const QString &channel) const {
        return paths_[channel == QStringLiteral("CAN1") ? 1 : 0];
    }
    const DbcDatabase *databaseForChannel(const QString &channel) const {
        if (channel != QStringLiteral("CAN0") && channel != QStringLiteral("CAN1"))
            return nullptr;
        const auto &db = database(channel);
        return db.messages().isEmpty() ? nullptr : &db;
    }
    QString dbcPathForChannel(const QString &channel) const {
        if (channel != QStringLiteral("CAN0") && channel != QStringLiteral("CAN1"))
            return {};
        return dbcPath(channel);
    }
    // Configuration identity is not necessarily an effective database. A
    // previously requested local file may be missing or fail parsing.
    QString configuredDbcPath(const QString &channel) const;
    QString dbcLoadError(const QString &channel) const;
    // Prefill a fresh editor draft only; values are physical DBC values.
    // Does not save, overwrite a task, authorize, schedule or send.
    bool prepareDbcDraft(const QString &channel, quint32 id, bool extended, bool fd, bool brs,
                         const QMap<QString, double> &values, const QString &name = QString(),
                         QString *error = nullptr, CanPacket *outPacket = nullptr);
    QJsonObject config() const;
    void applyConfig(const QJsonObject &, const QString &projectDirectory = {});
  signals:
    void dbcChanged(const QString &path);
    void dbcMappingChanged(const QString &channel, const QString &path);

  protected:
    void changeEvent(QEvent *event) override;
    int heightForWidth(int width) const override;

  private:
    friend struct draftfixture::Access; // native fixture invokes the same path transaction after independent picker coverage
    struct Job {
        quint64 key = 0;
        QString channel;
        QString name;
        CanPacket packet;
        bool periodic = false, sequence = false, dbcDraft = false;
        QByteArray dbcRevision;
        bool dbcSnapshotValid = false;
        int offset = 0;
        int interval = 100;
        quint64 queued = 0, published = 0;
        // One newest attempt, plus at most one older handoff (the hub has a
        // single in-flight slot). Never persisted or copied to another row.
        quint64 physicalOwner = 0, retiredOwner = 0, retiredRequest = 0;
        QString status = QStringLiteral("待命");
        QTimer *timer = nullptr;
    };
    bool readDraft(CanPacket &packet, QString &channel, QString &name, QString &error) const;
    void setMode();
    void rememberSource(int mode);
    void restoreSource(int mode);
    void syncDbcIdentity();
    void discardSourceMemory();
    void refreshMessages();
    void rebuildSignalEditors();
    void refreshPreview();
    void refreshWireTables(const CanPacket *packet);
    void moveSelected(int delta);
    void refreshGate();
    void refreshJobs();
    void stopJob(quint64 key);
    void startJob(quint64 key);
    void queueJob(quint64 key);
    void removeJob(quint64 key);
    void addJob();
    void editJob(quint64 key);
    void copyJob(quint64 key);
    bool draftExchangeIdle() const;
    void refreshDraftExchange();
    void importDraftFile(const QString &sourcePath = {});
    void exportDraftFile(bool selected, const QString &destinationPath = {});
    void exchangeFailed(const QString &why);
    txdraft::Record exchangeRecord(const Job &) const;
    bool exchangeCandidates(const QVector<txdraft::Record> &, QVector<Job> *, QString *) const;
    void runSequence();
    void cancelSequence();
    void clearEditing();
    void resetEditor();
    void updateEditorConstraints();
    quint64 selectedKey() const;
    void refreshSelection();
    void refreshSummary();
    bool conflicts(const QString &, const CanPacket &, quint64 ignore = 0) const;
    bool active(const Job &) const;
    bool dbcReady(const Job &) const;
    bool checkDbcSnapshot(const Job &) const;
    int currentDbIndex() const;
    void refreshMuxEditors();
    bool fieldValue(const QString &, double &) const;
    Job *findJob(quint64 key);
    void cancelTimers();
    void cancelQueuedFor(const Job &);
    void onPhysicalReceipt(quint64 request, quint64 owner, quint64 generation, const QString &channel,
                           const CanPacket &packet, bool accepted, const QString &detail);
    bool draftChannelAllowed(const QString &channel) const;
    bool canTransmitChannel(const QString &channel) const;
    bool gateEnabled() const;
    bool mockSequenceAllowed() const;
    EventHub *hub_;
    bool demoExamples_ = false, managedBinding_ = true, bindingOnline_ = false;
    QString bindingChannel_;
    quint64 bindingGeneration_ = 0, bindingRevision_ = 0;
    bool themeReady_ = false, refreshingTheme_ = false;
    DbcDatabase databases_[2];
    QString labels_[2], paths_[2], unresolvedPaths_[2], loadErrors_[2];
    // Transient per-source header. DBC values remain in their own table, RAW
    // text is copied verbatim (including incomplete input); no authorization is cached.
    struct SourceDraft {
        QString channel, id, name, hex;
        int ide = 0, frame = 0, trigger = 0, interval = 100, offset = 50;
        bool brs = false, present = false;
    };
    SourceDraft sourceMemory_[2];
    int displayedMode_ = -1;
    bool internalSourceUpdate_ = false;
    enum class DbcEdit { None, Ready, Review, Unresolved };
    DbcEdit dbcEdit_ = DbcEdit::None;
    quint64 nextKey_ = 1, editingKey_ = 0, lastSingleKey_ = 0, lastReceiptRequest_ = 0;
    quint64 draftRevision_ = 0;
    QVector<Job> jobs_;
    QComboBox *mode_, *channel_, *frame_, *idFormat_, *message_, *trigger_;
    QLineEdit *id_, *rawHex_, *name_;
    QCheckBox *brs_;
    QSpinBox *interval_, *offset_;
    QStackedWidget *page_;
    QTableWidget *signalTable_, *jobsTable_, *encodedBytes_, *decodedSignals_;
    QLabel *emptyList_, *triggerLabel_;
    QLabel *gate_, *validation_, *preview_, *dbInfo_, *notice_, *summary_, *selection_;
    QPushButton *add_, *single_, *stop_, *sequenceRun_, *sequenceStop_, *cancelEdit_;
    QPushButton *moveUp_, *moveDown_;
    QPushButton *selectedStart_, *selectedStop_, *selectedEdit_, *selectedCopy_, *selectedDelete_;
    QAction *importDrafts_ = nullptr, *exportSelectedDraft_ = nullptr, *exportAllDrafts_ = nullptr;
    QMap<QString, QWidget *> signalEditors_;
};
} // namespace rd
