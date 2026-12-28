// SPDX-License-Identifier: MIT
#pragma once

#include <QMdiArea>
#include <QHash>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QStringList>

class QScrollArea;
class QMdiSubWindow;

namespace rd {

// A presentation-only host: moving a live control here never reconnects a
// device, changes the control's binding, or creates another data subscription.
class FreeWorkspaceCanvas final : public QMdiArea {
    Q_OBJECT
public:
    explicit FreeWorkspaceCanvas(QWidget *parent = nullptr);
    ~FreeWorkspaceCanvas() override;
    bool snappingEnabled() const { return snapping_; }
    void setSnappingEnabled(bool enabled) { snapping_ = enabled; }

    bool addControl(const QString &id, const QString &title, QWidget *content, bool visible = true,
                    const QString &glyph = QStringLiteral("layout"), QSize preferred = {});
    // Hide/detach the original widget synchronously. The caller owns it until
    // assigning a new parent. The native window and scroll host are destroyed.
    QWidget *takeControl(const QString &id);
    void setControlVisible(const QString &id, bool visible);
    bool controlVisible(const QString &id) const;
    // Presentation-only chrome preference; same native window and content.
    bool setControlCompact(const QString &id, bool compact);
    bool controlCompact(const QString &id) const;
    void activateControl(const QString &id);
    QString activeControl() const;
    QMdiSubWindow *window(const QString &id) const;
    void renameControl(const QString &id, const QString &title);
    QStringList controlIds() const;
    void refreshTheme();

    // Logical (unscrolled) window rectangles, including hidden controls.
    // Schema 1: windows {id:{x,y,w,h,visible,maximized,compact?}}, order bottom-to-top,
    // active. Rectangles are in Qt logical pixels, independent of device DPI.
    QJsonObject presentation() const;
    static bool validatePresentation(const QJsonValue &value, const QSet<QString> &allowed,
                                     bool allowSubset, QString *error = nullptr);
    bool applyPresentation(const QJsonObject &value);
    void arrangeTiled();
    // Explicit four-reader arrangement, never applied during automatic resize
    // or restoration of user-saved geometry. Order: Trace, CLI, Log, UART.
    bool arrangeDiagnosticTiled(const QStringList &ordered);
    void arrangeCascaded();
    void toggleFocused();

signals:
    // Only explicit logical visibility changes; not emitted when the host or
    // its parent is temporarily hidden, nor for intermediate restore steps.
    void controlVisibilityChanged(const QString &id, bool visible);
    void controlActivated(const QString &id);
    void controlCompactRequested(const QString &id, bool compact);

private:
    bool snapping_ = true;
    struct Entry {
        QMdiSubWindow *window = nullptr;
        QScrollArea *scroll = nullptr;
        QPointer<QWidget> content;
        bool visible = false;
        QString glyph;
        bool compact = false;
    };
    QHash<QString, Entry> entries_;
    QStringList ids_;
    QString active_;
    bool changing_ = false;
    bool destroying_ = false;

    QString idForWindow(QMdiSubWindow *) const;
    QStringList stackingIds() const;
    QRect logicalRect(QMdiSubWindow *) const;
    void setLogicalRect(QMdiSubWindow *, const QRect &);
    void chooseActive(const QString &preferred = {});
    void assignActive(const QString &id);
    void settleArrangement(const QString &preferred);
};
} // namespace rd
