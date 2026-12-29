// SPDX-License-Identifier: MIT
#pragma once
#include <QWidget>
#include "core/session_catalog.h"

class QTableView;
class QLineEdit;
class QComboBox;
class QLabel;
class QPushButton;
namespace rd {
class SessionTableModel;
class SessionProxy;
class SessionManager : public QWidget {
    Q_OBJECT
  public:
    explicit SessionManager(QWidget *parent = nullptr);
    bool setDirectory(const QString &path);
    QString directory() const;
    bool addSessionPath(const QString &path);
    void setActiveSession(const QString &path, bool recording = false);
    void setValidatedActiveSession(const QString &path, const SessionInfo &before);
    void markValidated(const QString &path, const SessionInfo *before = nullptr);
    void markReplayFailed(const QString &path, const QString &reason, const SessionInfo *before = nullptr);
    void refresh();
  signals:
    void openRequested(const QString &path);
    void recordPathRequested(const QString &path);
    void notice(const QString &text);

  private:
    SessionCatalog m_catalog;
    SessionTableModel *m_model = nullptr;
    SessionProxy *m_proxy = nullptr;
    QTableView *m_table = nullptr;
    QLineEdit *m_search = nullptr;
    QComboBox *m_statusFilter = nullptr;
    QLabel *m_folderLabel = nullptr;
    QLabel *m_summary = nullptr;
    QLabel *m_activeLabel = nullptr;
    QLabel *m_detail = nullptr;
    QPushButton *m_open = nullptr;
    QPushButton *m_create = nullptr;
    QString m_activePath;
    bool m_recording = false;
    void updateRows();
    void updateLossColumns();
    void updateSelection();
    QString selectedPath() const;
    const SessionInfo *selectedInfo() const;
    void chooseFolder();
    void chooseTrace();
    void chooseNewTrace();
    void openSelected();
    void feedback(const QString &message);
};
} // namespace rd
