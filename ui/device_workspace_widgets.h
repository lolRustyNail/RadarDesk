// SPDX-License-Identifier: MIT
#pragma once
#include <QList>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QScrollArea;
namespace rd {
QSpinBox *createCanDeviceIndex(QWidget *parent, const QString &objectName, int value = 0);
// Independently scoped authorizations; never describe an armed UART as globally locked.
QString workbenchTxSummary(bool canArmed, bool uartArmed, bool physicalCan);
class WorkspaceWelcome final : public QWidget {
    Q_OBJECT
  public:
    explicit WorkspaceWelcome(QWidget *parent = nullptr);
    void setResourceTreeVisible(bool visible);
    void setCounts(int devices, int views);
    void refreshTheme();
  signals:
    void addDeviceRequested();
    void addViewRequested();
    void demoRequested();
    void openProjectRequested();
  private:
    QLabel *counts_ = nullptr;
    QPushButton *device_ = nullptr, *view_ = nullptr, *demo_ = nullptr, *open_ = nullptr;
};

class SourcePane final : public QWidget {
    Q_OBJECT
  public:
    explicit SourcePane(QWidget *content, bool requiresBinding, QWidget *parent = nullptr);
    ~SourcePane() override;
    QWidget *content() const { return content_.data(); }
    // Actual closed selector paint label; full currentText and endpoint ID remain unchanged.
    QString displayedSourceText() const;
    // Each pair is {stable endpoint ID, human-readable name}. An empty ID is
    // unbound; missing non-empty selected IDs remain visibly unavailable.
    void setSources(const QList<QPair<QString, QString>> &options, const QString &selectedId,
                    const QStringList &informationRows = {}, const QString &replayHint = {});
    void setBound(bool bound);
    // Free-canvas tiles keep the source header pinned; scroll only the body.
    // Dock/tab hosts can switch back to their ordinary content size hints.
    void setCompactBodyScrolling(bool enabled);
    void setStatus(const QString &text, const QString &tone = QStringLiteral("info"));
    void refreshTheme();
  signals:
    void bindingRequested(const QString &endpointId);
  private:
    void applySources();
    void updateSourcePresentation();
    bool hasSource(const QString &id) const;
    QPointer<QWidget> content_;
    QComboBox *sources_ = nullptr;
    QLabel *status_ = nullptr, *emptyIcon_ = nullptr, *emptyTitle_ = nullptr, *emptyHint_ = nullptr;
    QWidget *placeholder_ = nullptr;
    QStackedWidget *stack_ = nullptr;
    QScrollArea *bodyScroll_ = nullptr;
    const bool requiresBinding_;
    bool bound_ = false;
    bool sourcesInitialized_ = false, pendingSources_ = false;
    QList<QPair<QString, QString>> sourceOptions_, displayedOptions_;
    QStringList sourceNotes_, displayedNotes_;
    QString replayHint_, sourceSelected_, displayedMissing_, statusText_, statusTone_;
};
} // namespace rd
