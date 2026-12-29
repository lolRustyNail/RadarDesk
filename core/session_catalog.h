// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"
#include "core/fault_window_loss.h"
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>
#include <optional>

namespace rd {
enum class SessionStatus {
    FooterPresent,
    Legacy,
    ExternalAsc,
    Incomplete,
    Invalid,
    LimitExceeded,
    Unavailable
};
struct SessionInfo {
    QString path, reason, source, canMode, project, workspace, metadataKind, checksum;
    SessionStatus status = SessionStatus::Unavailable;
    int schema = 0;
    qint64 bytes = 0;
    QDateTime createdUtc, modifiedUtc;
    std::optional<quint64> eventCount, recordDropped, ingressDropped, displayDropped, externalCanDropped;
    // Remember the latest completed explicit replay attempt, not proof that
    // the currently inspected file's entire body is unchanged.
    bool replayOpened = false;
    QString replayFailure;
    bool recoveredPrefix = false;
    bool faultWindow = false;         // exact schema2 header type, never arbitrary config.kind
    FaultWindowLoss faultSourceLoss;  // quick header declarations only; unverified body
    bool canAttemptReplay() const {
        return status == SessionStatus::FooterPresent || status == SessionStatus::Legacy ||
               status == SessionStatus::ExternalAsc;
    }
};
QString sessionStatusText(const SessionInfo &);
bool sessionMatches(const SessionInfo &, const QString &query);
QString sessionBytesText(qint64 bytes);
// Explicit local paths only. Never opens a device, follows symlinks, writes files,
// recurses folders or reads the payload stream. Full replay owns integrity validation.
class SessionCatalog {
  public:
    static constexpr int MaxDirectoryEntries = 2048;
    static constexpr int MaxDirectorySessions = 256;
    static constexpr int MaxRegisteredSessions = 128;
    static constexpr qint64 MaxTraceBytes = EventHub::ReplayMaxFileBytes;
    bool setDirectory(const QString &path, QString *error = nullptr);
    QString directory() const {
        return m_directory;
    }
    bool addSessionPath(const QString &path, QString *error = nullptr);
    enum class Registration { ListedOnly, IncludePath };
    // The caller must report only a real completed strict replay open.
    // before is its bounded preflight observation, not a full-body proof.
    bool markValidated(const QString &path, const SessionInfo *before = nullptr,
                       Registration registration = Registration::ListedOnly);
    bool markReplayFailed(const QString &path, const QString &reason, const SessionInfo *before = nullptr,
                          Registration registration = Registration::ListedOnly);
    void refresh();
    QVector<SessionInfo> sessions() const {
        return m_rows;
    }
    QVector<SessionInfo> search(const QString &query) const;
    bool truncated() const {
        return m_truncated;
    }
    QString scanNotice() const {
        return m_scanNotice;
    }
    static SessionInfo inspect(const QString &path);
    static bool validateNewTracePath(const QString &path, QString *normalized = nullptr,
                                     QString *error = nullptr);

  private:
    struct AttemptEvidence {
        qint64 bytes = 0;
        QDateTime modified;
        QString checksum;
        int schema = 0;
        QString failure; // nonempty means a completed last attempt failed
    };
    bool registerPath(const QString &path, QString *error);
    bool recordAttempt(const QString &path, const QString &failure, const SessionInfo *before,
                       Registration registration);
    QString m_directory, m_scanNotice;
    QSet<QString> m_registered;
    QHash<QString, AttemptEvidence> m_attempts;
    QVector<SessionInfo> m_rows;
    bool m_truncated = false;
};
} // namespace rd
