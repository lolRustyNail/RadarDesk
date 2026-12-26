// SPDX-License-Identifier: MIT
#pragma once
#include <QHash>
#include <QString>
#include <QVector>
#include <QWidget>
#include <optional>

class QLabel;
class QPushButton;
class QProgressBar;
class QFrame;
class QScrollArea;
class QEvent;
class QShowEvent;
class QResizeEvent;

namespace rd {
enum class DemoGuideStatus { Pending, Running, Pass, Fail };
struct DemoGuideStep {
    QString key;
    DemoGuideStatus status = DemoGuideStatus::Pending;
    QString detail;
    bool enabled = false;
    quint64 seq = 0;
    std::optional<qint64> hostDeltaNs = std::nullopt;
};
struct DemoGuideSnapshot {
    QString summary, recordFile, workspaceFile;
    QVector<DemoGuideStep> steps;
    bool folderEnabled = false;
};

// A UI-only acceptance guide. It never reads a file, opens a device, transmits
// frames, or declares success. MainWindow owns every operation and observation.
class DemoStoryPanel final : public QWidget {
    Q_OBJECT
  public:
    explicit DemoStoryPanel(QWidget *parent = nullptr);
    // Replaces all displayed evidence; missing step keys become pending/disabled.
    void applySnapshot(const DemoGuideSnapshot &);
    void setStepState(const DemoGuideStep &);
    void setSummary(const QString &);
    void refreshTheme();
    // Display basenames only. Folder access is delegated via the optional action.
    void setArtifacts(const QString &recordFile, const QString &workspaceFile, bool folderEnabled = false);
  signals:
    // Keys: start, uart, can0, can1, log, console, scope, dbc, bookmark,
    // reopen, stop, and optionally folder. A click does not change evidence.
    void actionRequested(const QString &key);

  protected:
    void changeEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

  private:
    struct StepControls {
        DemoGuideStep state;
        QString hint;
        QFrame *card = nullptr;
        QWidget *marker = nullptr;
        QLabel *badge = nullptr;
        QLabel *detail = nullptr;
        QLabel *provenance = nullptr;
        QPushButton *action = nullptr;
    };
    QHash<QString, StepControls> m_steps;
    QLabel *m_summary = nullptr;
    QLabel *m_progressText = nullptr;
    QLabel *m_recordFile = nullptr;
    QLabel *m_workspaceFile = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_folder = nullptr;
    QScrollArea *m_scroll = nullptr;
    QString m_nextActionKey, m_pendingFollowKey;
    quint64 m_followGeneration = 0;
    bool m_followQueued = false;
    bool m_refreshingTheme = false;
    void updateProgress();
    void guideNextAction();
    void queueFollow();
    void finishFollow(quint64 generation);
    void cancelFollow();
    void render(StepControls &);
    void request(const QString &key);
};
} // namespace rd
