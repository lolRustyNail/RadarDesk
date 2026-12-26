// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QString>
#include <QVector>
#include <optional>

namespace rd {
enum class SessionStatus { FooterPresent, Legacy, Incomplete, Invalid, LimitExceeded, Unavailable };
struct SessionInfo {
    QString path, reason, source, canMode, project, workspace, metadataKind, checksum;
    SessionStatus status = SessionStatus::Unavailable;
    int schema = 0;
    qint64 bytes = 0;
    QDateTime createdUtc, modifiedUtc;
    std::optional<quint64> eventCount, recordDropped, ingressDropped, displayDropped, externalCanDropped;
    bool replayOpened = false;
    bool recoveredPrefix = false;
    bool canAttemptReplay() const {
        return status == SessionStatus::FooterPresent || status == SessionStatus::Legacy;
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
    bool markValidated(const QString &path);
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
    struct Fingerprint {
        qint64 bytes = 0;
        QDateTime modified;
        QString checksum;
    };
    QString m_directory, m_scanNotice;
    QSet<QString> m_registered;
    QHash<QString, Fingerprint> m_validated;
    QVector<SessionInfo> m_rows;
    bool m_truncated = false;
};
} // namespace rd
