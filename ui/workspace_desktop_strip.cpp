// SPDX-License-Identifier: MIT
#include "ui/workspace_desktop_strip.h"
#include "ui/theme.h"

#include <QAction>
#include <QHBoxLayout>
#include <QSet>
#include <QSignalBlocker>
#include <QTabBar>
#include <QToolButton>

namespace rd {
namespace {
class DesktopTabBar final : public QTabBar {
public:
    using QTabBar::QTabBar;

protected:
    // Keep long project layout names from monopolizing the desktop row;
    // Qt paints its native elision and provides ordinary scroll buttons.
    QSize tabSizeHint(int index) const override {
        auto result = QTabBar::tabSizeHint(index);
        result.setWidth(qBound(60, result.width(), 170));
        return result;
    }
    QSize minimumTabSizeHint(int index) const override {
        auto result = QTabBar::minimumTabSizeHint(index);
        result.setWidth(qBound(56, result.width(), tabSizeHint(index).width()));
        return result;
    }
};
} // namespace

WorkspaceDesktopStrip::WorkspaceDesktopStrip(QWidget *parent) : QWidget(parent) {
    setObjectName("workspaceDesktopStrip");
    theme::setRole(this, "desktopStrip");
    setAccessibleName(QStringLiteral("项目工作区桌面"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(4, 1, 4, 1);
    row->setSpacing(3);

    tabs_ = new DesktopTabBar(this);
    tabs_->setObjectName("workspaceDesktopTabs");
    theme::setRole(tabs_, "desktopTab");
    tabs_->setAccessibleName(QStringLiteral("当前工作区与已保存布局"));
    tabs_->setShape(QTabBar::RoundedSouth);
    tabs_->setDocumentMode(true);
    tabs_->setDrawBase(false);
    tabs_->setExpanding(false);
    tabs_->setMovable(false);
    tabs_->setTabsClosable(false);
    tabs_->setElideMode(Qt::ElideRight);
    tabs_->setUsesScrollButtons(true);
    tabs_->setFocusPolicy(Qt::StrongFocus);
    tabs_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    tabs_->setMinimumWidth(0);
    row->addWidget(tabs_, 1);

    save_ = new QToolButton(this);
    save_->setObjectName("workspaceDesktopSave");
    theme::setRole(save_, "tool");
    save_->setAccessibleName(QStringLiteral("保存当前布局为命名工作区"));
    save_->setFocusPolicy(Qt::StrongFocus);
    save_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    save_->setIconSize(QSize(15, 15));
    save_->setFixedSize(27, 25);
    auto *saveAction = new QAction(QStringLiteral("保存当前布局…"), this);
    theme::decorate(saveAction, "add", QStringLiteral("保存当前布局为命名工作区"));
    save_->setDefaultAction(saveAction);
    row->addWidget(save_, 0, Qt::AlignVCenter);
    QWidget::setTabOrder(tabs_, save_);

    connect(saveAction, &QAction::triggered, this, &WorkspaceDesktopStrip::saveRequested);
    connect(tabs_, &QTabBar::currentChanged, this, [this](int index) {
        if (index < 0) return;
        const auto name = tabs_->tabData(index).toString();
        if (index == 0) emit currentRequested();
        else if (!name.isEmpty()) emit layoutRequested(name);
    });
    setLayouts({}, {});
}

QToolButton *WorkspaceDesktopStrip::addCommand(const QString &objectName, QAction *action) {
    auto *button = new QToolButton(this);
    button->setObjectName(objectName);
    theme::setRole(button, "tool");
    button->setFocusPolicy(Qt::StrongFocus);
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setIconSize(QSize(15, 15));
    if (action) button->setDefaultAction(action);
    static_cast<QHBoxLayout *>(layout())->addWidget(button, 0, Qt::AlignVCenter);
    return button;
}

void WorkspaceDesktopStrip::setLayouts(const QStringList &names, const QString &currentName) {
    QStringList ordered;
    QSet<QString> seen;
    for (const auto &name : names) {
        // The empty key is reserved for the fixed live-workspace entry.
        // Retain exact nonempty authoritative keys, never trim/translate them.
        if (name.isEmpty() || seen.contains(name)) continue;
        seen.insert(name);
        ordered.append(name);
    }
    const QSignalBlocker block(tabs_);
    if (ordered != names_ || tabs_->count() != ordered.size() + 1) {
        while (tabs_->count()) tabs_->removeTab(tabs_->count() - 1);
        const auto live = tabs_->addTab(QStringLiteral("当前工作区"));
        tabs_->setTabData(live, QString());
        tabs_->setTabToolTip(live, QStringLiteral("当前实时工作区 · 不重置控件或设备"));
#if QT_CONFIG(accessibility)
        tabs_->setAccessibleTabName(live, QStringLiteral("当前实时工作区"));
#endif
        for (const auto &name : ordered) {
            auto display = name;
            // A user-named ampersand is literal text, not a Qt mnemonic.
            display.replace(QStringLiteral("&"), QStringLiteral("&&"));
            const auto tab = tabs_->addTab(display);
            tabs_->setTabData(tab, name);
            tabs_->setTabToolTip(tab, name);
#if QT_CONFIG(accessibility)
            tabs_->setAccessibleTabName(tab, QStringLiteral("已保存的命名布局：%1").arg(name));
#endif
        }
        names_ = ordered;
    }
    const int index = currentName.isEmpty() ? -1 : names_.indexOf(currentName);
    const auto target = index < 0 ? 0 : index + 1;
    if (tabs_->currentIndex() != target) tabs_->setCurrentIndex(target);
}

} // namespace rd
