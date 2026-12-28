// SPDX-License-Identifier: MIT
#include "ui/device_workspace_widgets.h"
#include "ui/theme.h"
#include <QApplication>
#include <QAbstractItemView>
#include <QEvent>
#include <QComboBox>
#include <QFontMetrics>
#include <QResizeEvent>
#include <QRegularExpression>
#include <QStandardItemModel>
#include <QScreen>
#include <QStyleOptionComboBox>
#include <QStylePainter>
#include <QTimer>
#include <functional>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QSpinBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace rd {
namespace {
QLabel *plainLabel(const QString &text, QWidget *parent, const QString &role = {}, bool wrap = false) {
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(wrap);
    if (wrap) {
        auto policy = label->sizePolicy();
        policy.setHeightForWidth(true);
        label->setSizePolicy(policy);
        label->setMinimumWidth(0);
    }
    if (!role.isEmpty())
        theme::setRole(label, role);
    return label;
}
void updateIcon(QLabel *label, const QString &name, theme::Tone tone, int side) {
    if (label)
        label->setPixmap(theme::icon(name, tone).pixmap(QSize(side, side), label->devicePixelRatioF()));
}
QPushButton *welcomeCommand(QWidget *parent,
                            const QString &title, const QString &description,
                            const QString &objectName) {
    auto *button = new QPushButton(title, parent);
    button->setObjectName(objectName);
    button->setAccessibleName(title);
    button->setAccessibleDescription(description);
    button->setToolTip(description);
    button->setIconSize(QSize(16, 16));
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setMinimumHeight(32);
    return button;
}

// Qt's default stacked layout uses the minimum of the largest page. A hidden
// TX editor or Trace table must not force an unbound placeholder to occupy the
// width of that editor. The visible page alone determines this wrapper's hint.
class ActivePageStack final : public QStackedWidget {
  public:
    explicit ActivePageStack(QWidget *parent = nullptr) : QStackedWidget(parent) {
        // Otherwise QStackedLayout can impose the largest (hidden) editor's
        // minimum on the stack after it has been shown once. In a small MDI
        // tile that leaves the centered unbound hint outside the viewport.
        if (layout()) layout()->setSizeConstraint(QLayout::SetNoConstraint);
    }
    QSize sizeHint() const override {
        return currentWidget() ? currentWidget()->sizeHint() : QSize(0, 0);
    }
    QSize minimumSizeHint() const override {
        return currentWidget() ? currentWidget()->minimumSizeHint().expandedTo(currentWidget()->minimumSize())
                               : QSize(0, 0);
    }
    bool hasHeightForWidth() const override {
        return currentWidget() && currentWidget()->hasHeightForWidth();
    }
    int heightForWidth(int width) const override {
        return currentWidget() ? currentWidget()->heightForWidth(width) : -1;
    }
};
// Keep an open popup stable across registry refreshes. The owner remains the
// authority for binding; a late activation is validated against the latest list.
class SourceCombo final : public QComboBox {
  public:
    using QComboBox::QComboBox;
    std::function<void()> closed;
    bool popupOpen() const { return popupOpen_ && view()->isVisible(); }
    QSize minimumSizeHint() const override {
        // Reserve the actual font width of a short, complete port name plus
        // native style arrow/frame/edit-field margins. A fixed 76px minimum
        // was insufficient in some 11pt MDI/replay layouts.
        QSize result = QComboBox::minimumSizeHint();
        const auto metrics = fontMetrics();
        int labelWidth = qMax(metrics.horizontalAdvance(QStringLiteral("CAN0")),
                              metrics.horizontalAdvance(QStringLiteral("COM3")));
        const auto endpoint = compactEndpoint(currentText());
        static const QRegularExpression shortPort(QStringLiteral("^(?:CAN|COM)[0-9]{1,3}$"));
        if (shortPort.match(endpoint).hasMatch()) labelWidth = qMax(labelWidth, metrics.horizontalAdvance(endpoint));
        QStyleOptionComboBox option;
        initStyleOption(&option);
        option.rect.setWidth(qMax(100, labelWidth + 48));
        const QRect field = style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                   QStyle::SC_ComboBoxEditField, this);
        const int chrome = field.width() > 0 ? qMax(0, option.rect.width() - field.width()) : 24;
        // The base hint also reserves minimumContentsLength (six characters)
        // and can exceed the four-character endpoint's measured width. That
        // is a useful preferred width, not a compact minimum: it made the
        // 260px native Trace window scroll its entire pinned header.
        result.setWidth(qMax(76, labelWidth + chrome + 8));
        return result;
    }
    QString displayText() const {
        QStyleOptionComboBox option;
        initStyleOption(&option);
        const QRect field = style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                   QStyle::SC_ComboBoxEditField, this);
        const int available = qMax(0, field.width() - 8);
        const auto metrics = fontMetrics();
        const QString full = option.currentText;
        if (metrics.horizontalAdvance(full) <= available) return full;
        // Registry labels are device name + " / " + endpoint. An arbitrary
        // middle elide can reduce CAN0 to merely 0, which is ambiguous in
        // a dense instrument layout. Keep the complete final endpoint first.
        const int delimiter = full.lastIndexOf(QStringLiteral(" / "));
        if (delimiter >= 0) {
            const QString endpoint = compactEndpoint(full);
            const QString tail = QStringLiteral(" / ") + endpoint;
            const int prefixWidth = available - metrics.horizontalAdvance(tail);
            if (prefixWidth > 0) {
                const QString prefix = metrics.elidedText(full.left(delimiter), Qt::ElideRight, prefixWidth);
                const QString candidate = prefix + tail;
                if (!prefix.isEmpty() && prefix != QStringLiteral("…") &&
                    metrics.horizontalAdvance(candidate) <= available) return candidate;
            }
            // Even when the separator and device name cannot fit, the data
            // source itself is still immediately identifiable.
            if (metrics.horizontalAdvance(endpoint) <= available) return endpoint;
            return metrics.elidedText(endpoint, Qt::ElideLeft, available);
        }
        return metrics.elidedText(full, Qt::ElideMiddle, available);
    }
    void showPopup() override {
        // Keep the complete device/channel name readable when choosing from
        // a narrow canvas tile. Only the closed display is elided.
        int needed = width();
        for (int i = 0; i < count(); ++i)
            needed = qMax(needed, fontMetrics().horizontalAdvance(itemText(i)) + 42);
        const auto *display = screen();
        const int available = display ? qMax(width(), display->availableGeometry().width() - 24) : needed;
        view()->setMinimumWidth(qMin(needed, available));
        view()->setTextElideMode(Qt::ElideMiddle);
        popupOpen_ = true;
        QComboBox::showPopup();
        if (!view()->isVisible()) popupOpen_ = false;
    }
    void hidePopup() override {
        const bool notify = popupOpen_;
        popupOpen_ = false;
        QComboBox::hidePopup();
        if (notify && closed) closed();
    }
  protected:
    void paintEvent(QPaintEvent *) override {
        // Use the native style for frame/arrow/focus. Elide only its display
        // label, preserving the channel suffix and original model/ID.
        QStylePainter painter(this);
        QStyleOptionComboBox option;
        initStyleOption(&option);
        option.currentText = displayText();
        painter.drawComplexControl(QStyle::CC_ComboBox, option);
        painter.drawControl(QStyle::CE_ComboBoxLabel, option);
    }
  private:
    static QString compactEndpoint(const QString &label) {
        const int delimiter = label.lastIndexOf(QStringLiteral(" / "));
        QString endpoint = delimiter >= 0 ? label.mid(delimiter + 3).trimmed() : label;
        // Recorded serial sources use canonical SERIAL:COMn identities. The
        // visible short port is still COMn; keep the complete canonical value
        // in the model and tooltip, not in a width-constrained presentation.
        static const QRegularExpression recordedCom(QStringLiteral("^SERIAL:(COM[0-9]{1,3})$"));
        const auto match = recordedCom.match(endpoint);
        return match.hasMatch() ? match.captured(1) : endpoint;
    }
    bool popupOpen_ = false;
};
QString plainTooltip(const QString &text) {
    return QStringLiteral("<qt>%1</qt>").arg(text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
}
class CompactStatus final : public QLabel {
  public:
    using QLabel::QLabel;
    void setFullText(const QString &text) {
        full_ = text;
        setToolTip(plainTooltip(text));
        setAccessibleName(text);
        updateDisplay();
        updateGeometry();
    }
    QSize sizeHint() const override {
        QSize size = QLabel::sizeHint();
        // A long replay explanation is available in the tooltip/accessibility,
        // not a large preferred width that squeezes the actual source selector.
        size.setWidth(qMin(220, fontMetrics().horizontalAdvance(compactText()) + 20));
        return size;
    }
    QSize minimumSizeHint() const override {
        QSize size = QLabel::minimumSizeHint();
        size.setWidth(qMin(sizeHint().width(), qMin(116, fontMetrics().horizontalAdvance(compactText()) + 16)));
        return size;
    }
  protected:
    void resizeEvent(QResizeEvent *event) override {
        QLabel::resizeEvent(event);
        updateDisplay();
    }
    void changeEvent(QEvent *event) override {
        QLabel::changeEvent(event);
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
            updateDisplay();
    }
  private:
    QString compactText() const {
        // Explicit semantic shortening instead of cutting a safety label in
        // half. The complete authoritative text is still in tooltip and AX.
        if (full_.contains(QStringLiteral("回放")))
            return full_.contains(QStringLiteral("只收")) ? QStringLiteral("回放 · 只收") : QStringLiteral("回放 · 禁发");
        if (full_.contains(QStringLiteral("未绑定")))
            return full_.contains(QStringLiteral("只收")) ? QStringLiteral("未绑定 · 只收") : QStringLiteral("未绑定");
        if (full_ == QStringLiteral("已连接 · TX 已授权")) return QStringLiteral("在线 · TX授权");
        if (full_ == QStringLiteral("离线 · TX 锁定")) return QStringLiteral("离线 · TX锁定");
        if (full_ == QStringLiteral("已连接 · TX 锁定")) return QStringLiteral("在线 · TX锁定");
        if (full_ == QStringLiteral("离线 · 只收")) return QStringLiteral("离线 · 只收");
        if (full_ == QStringLiteral("已连接 · 只收")) return QStringLiteral("在线 · 只收");
        if (full_.contains(QStringLiteral("工程级控件"))) return QStringLiteral("工程级");
        return full_;
    }
    void updateDisplay() {
        const int available = qMax(0, width() - 16);
        const QString chosen = fontMetrics().horizontalAdvance(full_) <= available ? full_ : compactText();
        // Preserve the end in an exceptionally narrow viewport. Full status
        // stays available outside the visual abbreviation.
        const QString display = fontMetrics().elidedText(chosen, Qt::ElideMiddle, available);
        if (text() != display) setText(display);
    }
    QString full_;
};
} // namespace

QSpinBox *createCanDeviceIndex(QWidget *parent, const QString &objectName, int value) {
    auto *index = new QSpinBox(parent);
    index->setObjectName(objectName);
    // Device identifiers use ASCII decimal digits even when Windows supplies 〇, 一, 二, ...
    index->setLocale(QLocale::c());
    index->setRange(0, 31);
    index->setValue(value);
    theme::setRole(index, "deviceIndex");
    return index;
}
QString workbenchTxSummary(bool canArmed, bool uartArmed, bool physicalCan) {
    if (!canArmed) return uartArmed ? QStringLiteral("UART 已授权") : QStringLiteral("锁定");
    const auto can = physicalCan ? QStringLiteral("CAN 已授权") : QStringLiteral("仿真已许可");
    return uartArmed ? can + QStringLiteral(" / UART 已授权") : can;
}

WorkspaceWelcome::WorkspaceWelcome(QWidget *parent) : QWidget(parent) {
    setObjectName("welcomePage");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName("welcomeScrollArea");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    auto *body = new QWidget(scroll);
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(14, 16, 14, 16);
    bodyLayout->setSpacing(0);
    bodyLayout->addStretch(1);
    auto *outer = new QHBoxLayout;
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addStretch(1);
    auto *panel = new QGroupBox(body);
    panel->setObjectName("welcomeInstructions");
    panel->setMaximumWidth(360);
    panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto *mark = new QLabel(panel);
    mark->setObjectName("welcomeMark");
    layout->addWidget(mark, 0, Qt::AlignCenter);
    auto *title = plainLabel({}, panel, "title", true);
    title->setObjectName("welcomeTitle");
    title->setAlignment(Qt::AlignCenter);
    layout->addWidget(title);
    auto *subtitle = plainLabel({}, panel, "muted", true);
    subtitle->setObjectName("welcomeInstructionsText");
    subtitle->setAlignment(Qt::AlignCenter);
    layout->addWidget(subtitle);
    layout->addSpacing(8);

    device_ = welcomeCommand(panel, QStringLiteral("添加设备"),
                             QStringLiteral("配置 CAN FD 或串口设备"), "welcomeAddDevice");
    view_ = welcomeCommand(panel, QStringLiteral("添加控件"),
                           QStringLiteral("添加 Trace、CLI、Log、TX 或其他控件"), "welcomeAddView");
    open_ = welcomeCommand(panel, QStringLiteral("打开工程"),
                           QStringLiteral("恢复设备配置和工作区布局"), "welcomeOpenProject");
    demo_ = welcomeCommand(panel, QStringLiteral("离线演示"),
                           QStringLiteral("在独立窗口使用合成数据，不连接真实设备"), "welcomeDemo");
    theme::setRole(open_, "primary");
    auto *commands = new QGridLayout;
    commands->setSpacing(8);
    commands->setColumnStretch(0, 1);
    commands->setColumnStretch(1, 1);
    commands->addWidget(device_, 0, 0);
    commands->addWidget(view_, 0, 1);
    commands->addWidget(open_, 1, 0);
    commands->addWidget(demo_, 1, 1);
    layout->addLayout(commands);
    connect(device_, &QPushButton::clicked, this, &WorkspaceWelcome::addDeviceRequested);
    connect(view_, &QPushButton::clicked, this, &WorkspaceWelcome::addViewRequested);
    connect(demo_, &QPushButton::clicked, this, &WorkspaceWelcome::demoRequested);
    connect(open_, &QPushButton::clicked, this, &WorkspaceWelcome::openProjectRequested);
    counts_ = plainLabel({}, panel, "muted", true);
    counts_->setObjectName("welcomeCounts");
    counts_->setAlignment(Qt::AlignCenter);
    layout->addWidget(counts_);
    setTabOrder(device_, view_);
    setTabOrder(view_, open_);
    setTabOrder(open_, demo_);
    outer->addWidget(panel, 12);
    outer->addStretch(1);
    bodyLayout->addLayout(outer);
    bodyLayout->addStretch(1);
    scroll->setWidget(body);
    root->addWidget(scroll);
    setResourceTreeVisible(false);
    setCounts(0, 0);
    refreshTheme();
}
void WorkspaceWelcome::setResourceTreeVisible(bool visible) {
    // The canvas is an orientation guide, not a second object toolbar.
    // Only offer creation shortcuts here when the tree itself is closed.
    device_->setVisible(!visible);
    view_->setVisible(!visible);
    counts_->setVisible(!visible && !counts_->text().isEmpty());
    findChild<QLabel *>("welcomeTitle")->setText(visible
        ? QStringLiteral("从工程树添加设备或控件") : QStringLiteral("调试工作区"));
    findChild<QLabel *>("welcomeInstructionsText")->setText(visible
        ? QStringLiteral("仅保存配置，不会自动连接或发送")
        : QStringLiteral("Ctrl+B 展开工程树 · 不会自动连接或发送"));
}
void WorkspaceWelcome::setCounts(int devices, int views) {
    const QString text = devices > 0 || views > 0
        ? QStringLiteral("%1 个设备 · %2 个控件").arg(qMax(0, devices)).arg(qMax(0, views))
        : QString();
    if (counts_->text() != text) counts_->setText(text);
    counts_->setVisible(!device_->isHidden() && !text.isEmpty());
}
void WorkspaceWelcome::refreshTheme() {
    updateIcon(findChild<QLabel *>("welcomeMark"), "trace", theme::Tone::Primary, 44);
    device_->setIcon(theme::icon("connect"));
    view_->setIcon(theme::icon("grid"));
    demo_->setIcon(theme::icon("play"));
    open_->setIcon(theme::icon("folder", theme::tokens().foregroundOnAccent));
}

SourcePane::SourcePane(QWidget *content, bool requiresBinding, QWidget *parent)
    : QWidget(parent), content_(content ? content : new QWidget), requiresBinding_(requiresBinding) {
    setObjectName("sourcePane");
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    auto *header = new QWidget(this);
    header->setObjectName("sourcePaneHeader");
    theme::setRole(header, "toolbar");
    auto *bar = new QHBoxLayout(header);
    bar->setContentsMargins(3, 1, 3, 1);
    bar->setSpacing(3);
    if (requiresBinding_) {
        auto *source = plainLabel(QStringLiteral("来源"), header, "muted");
        bar->addWidget(source);
        auto *combo = new SourceCombo(header);
        sources_ = combo;
        combo->closed = [this] {
            // Activation is delivered after hidePopup on some platform styles.
            // Let its synchronous authoritative binding callback run first.
            QTimer::singleShot(0, this, [this] { if (pendingSources_) applySources(); });
        };
        sources_->setObjectName("sourceBindingCombo");
        sources_->setAccessibleName(QStringLiteral("控件数据来源"));
        source->setBuddy(sources_);
        sources_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        sources_->setMinimumContentsLength(6);
        sources_->setMaxVisibleItems(12);
        sources_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        sources_->setToolTip(QStringLiteral("选择数据来源；绑定不会自动连接设备。"));
        bar->addWidget(sources_, 1);
        connect(sources_, qOverload<int>(&QComboBox::activated), this,
                [this](int index) {
                    if (index < 0 || !(sources_->model()->flags(sources_->model()->index(index, 0)) & Qt::ItemIsEnabled)) return;
                    const QString id = sources_->itemData(index).toString();
                    // The popup may still show a recently removed registry item.
                    // Never emit that stale ID or silently select another source.
                    if (!id.isEmpty() && !hasSource(id)) { pendingSources_ = true; QTimer::singleShot(0, this, [this] { if (pendingSources_) applySources(); }); return; }
                    if (id != sourceSelected_)
                        emit bindingRequested(id);
                });
    } else {
        auto *project = plainLabel(QStringLiteral("工作区级控件"), header, "muted");
        bar->addWidget(project, 1);
    }
    status_ = new CompactStatus(header);
    status_->setTextFormat(Qt::PlainText);
    theme::setRole(status_, "muted");
    status_->setObjectName("sourceBindingStatus");
    status_->setAlignment(Qt::AlignCenter);
    status_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    bar->addWidget(status_);
    root->addWidget(header);
    stack_ = new ActivePageStack(this);
    stack_->setObjectName("sourcePaneStack");
    stack_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    placeholder_ = new QWidget(stack_);
    placeholder_->setObjectName("sourceUnboundPlaceholder");
    auto *empty = new QVBoxLayout(placeholder_);
    empty->setContentsMargins(8, 6, 8, 6);
    empty->setSpacing(4);
    empty->addStretch(1);
    emptyIcon_ = new QLabel(placeholder_);
    emptyIcon_->setAlignment(Qt::AlignCenter);
    empty->addWidget(emptyIcon_);
    emptyTitle_ = plainLabel(QStringLiteral("请在上方选择通道"), placeholder_, "section", true);
    emptyTitle_->setObjectName("sourceUnboundTitle");
    emptyTitle_->setAlignment(Qt::AlignCenter);
    empty->addWidget(emptyTitle_);
    emptyHint_ = plainLabel({}, placeholder_, "muted", true);
    emptyHint_->setObjectName("sourceUnboundHint");
    emptyHint_->setAlignment(Qt::AlignCenter);
    empty->addWidget(emptyHint_);
    empty->addStretch(1);
    stack_->addWidget(placeholder_);
    stack_->addWidget(content_.data()); // Ownership transferred via Qt; preserves its original layout/state.
    root->addWidget(stack_, 1);
    connect(stack_, &QStackedWidget::currentChanged, this, [this] {
        stack_->updateGeometry();
        updateGeometry();
    });
    if (requiresBinding_)
        setSources({}, {});
    setBound(!requiresBinding_);
    setStatus(requiresBinding_ ? QStringLiteral("未绑定") : QStringLiteral("就绪"),
              requiresBinding_ ? QStringLiteral("warning") : QStringLiteral("muted"));
    refreshTheme();
}
SourcePane::~SourcePane() {
    // These callbacks capture the derived object. QWidget's base destructor
    // deletes children and may cause stack currentChanged. Disconnect while
    // all member state is still valid; queued calls use this as their context.
    if (sources_) {
        static_cast<SourceCombo *>(sources_)->closed = {};
        disconnect(sources_, nullptr, this, nullptr);
    }
    if (stack_) disconnect(stack_, nullptr, this, nullptr);
}
QString SourcePane::displayedSourceText() const {
    return sources_ ? static_cast<SourceCombo *>(sources_)->displayText() : QString();
}
bool SourcePane::hasSource(const QString &id) const {
    for (const auto &entry : sourceOptions_) if (entry.first == id) return true;
    return false;
}
void SourcePane::setSources(const QList<QPair<QString, QString>> &options, const QString &selectedId,
                            const QStringList &informationRows, const QString &replayHint) {
    if (!sources_) return;
    QList<QPair<QString, QString>> normalized;
    QSet<QString> seen;
    for (const auto &option : options) {
        if (option.first.isEmpty() || seen.contains(option.first)) continue;
        seen.insert(option.first);
        normalized.append({option.first, option.second.isEmpty() ? option.first : option.second});
    }
    if (sourcesInitialized_ && sourceOptions_ == normalized && sourceSelected_ == selectedId && sourceNotes_ == informationRows && replayHint_ == replayHint &&
        !pendingSources_ && sources_->currentData().toString() == selectedId) return;
    sourceOptions_ = normalized;
    sourceSelected_ = selectedId;
    sourceNotes_ = informationRows;
    replayHint_ = replayHint;
    pendingSources_ = true;
    updateSourcePresentation();
    if (!static_cast<SourceCombo *>(sources_)->popupOpen()) applySources();
}
void SourcePane::applySources() {
    if (!sources_ || static_cast<SourceCombo *>(sources_)->popupOpen()) return;
    const QSignalBlocker blocked(sources_);
    const QString missing = !sourceSelected_.isEmpty() && !hasSource(sourceSelected_) ? sourceSelected_ : QString();
    if (!sourcesInitialized_ || displayedOptions_ != sourceOptions_ || displayedMissing_ != missing || displayedNotes_ != sourceNotes_) {
        sources_->clear();
        sources_->addItem(QStringLiteral("未绑定"), QString());
        for (const auto &entry : sourceOptions_) {
            sources_->addItem(entry.second, entry.first);
            sources_->setItemData(sources_->count() - 1, plainTooltip(entry.second), Qt::ToolTipRole);
        }
        if (!missing.isEmpty()) {
            const int row = sources_->count();
            sources_->addItem(QStringLiteral("来源不可用（已保留绑定）"), missing);
            if (auto *model = qobject_cast<QStandardItemModel *>(sources_->model()))
                if (auto *item = model->item(row)) item->setEnabled(false);
        }
        // Informational rows (e.g. legacy profile-only declarations) have no
        // binding ID and are not sources. Keep them out of hasSource().
        for (const auto &note : sourceNotes_) {
            const int row = sources_->count();
            sources_->addItem(note);
            sources_->setItemData(row, plainTooltip(note), Qt::ToolTipRole);
            if (auto *model = qobject_cast<QStandardItemModel *>(sources_->model()))
                if (auto *item = model->item(row)) item->setEnabled(false);
        }
        displayedNotes_ = sourceNotes_;
        displayedOptions_ = sourceOptions_;
        displayedMissing_ = missing;
    }
    const int selected = sourceSelected_.isEmpty() ? 0 : sources_->findData(sourceSelected_);
    sources_->setCurrentIndex(selected);
    sourcesInitialized_ = true;
    pendingSources_ = false;
    updateSourcePresentation();
}
void SourcePane::updateSourcePresentation() {
    if (!sources_) return;
    const bool missing = !sourceSelected_.isEmpty() && !hasSource(sourceSelected_);
    QString title, hint, selectedName = QStringLiteral("未绑定");
    if (missing) {
        title = QStringLiteral("来源已不可用");
        hint = QStringLiteral("原绑定已保留，不会自动切换。请重新选择或解绑。");
        selectedName = QStringLiteral("来源不可用（已保留绑定）");
    } else if (sourceOptions_.isEmpty()) {
        title = QStringLiteral("尚无兼容来源");
        hint = QStringLiteral("请先添加兼容设备，添加后不会自动连接");
    } else {
        title = QStringLiteral("请在上方选择通道");
        hint = QStringLiteral("绑定不会自动连接设备");
        for (const auto &entry : sourceOptions_) if (entry.first == sourceSelected_) { selectedName = entry.second; break; }
    }
    if (!replayHint_.isEmpty()) {
        title = QStringLiteral("尚无可显示的回放来源");
        hint = replayHint_;
    }
    if (emptyTitle_->text() != title) emptyTitle_->setText(title);
    if (emptyHint_->text() != hint) emptyHint_->setText(hint);
    const QString detail = QStringLiteral("当前来源：%1\n选择数据来源；绑定不会自动连接设备。").arg(selectedName);
    sources_->setToolTip(plainTooltip(detail));
    sources_->setAccessibleDescription(detail);
}
void SourcePane::setBound(bool bound) {
    const bool value = (bound || !requiresBinding_) && content_ && stack_->indexOf(content_.data()) >= 0;
    if (!content_ || stack_->indexOf(content_.data()) < 0) {
        bound_ = false;
        stack_->setCurrentWidget(placeholder_);
        return;
    }
    if (bound_ == value && content_->isEnabled() == value &&
        stack_->currentWidget() == (value ? content_.data() : placeholder_)) return;
    if (!value && sources_ && sources_->isVisible() && sources_->isEnabled()) {
        auto *focused = QApplication::focusWidget();
        if (focused && (focused == content_.data() || content_->isAncestorOf(focused)))
            sources_->setFocus(Qt::OtherFocusReason);
    }
    bound_ = value;
    // A hidden unbound editor must not receive keyboard input or allow send.
    content_->setEnabled(bound_);
    stack_->setCurrentWidget(bound_ ? content_.data() : placeholder_);
    stack_->updateGeometry();
    if (!bound_ && bodyScroll_) {
        // A user who scrolled the old editor must see the new empty-state
        // instructions, not inherit the old scroll offsets.
        bodyScroll_->horizontalScrollBar()->setValue(0);
        bodyScroll_->verticalScrollBar()->setValue(0);
        // QScrollArea may cache the former page's computed height until its
        // viewport receives a resize event. Refit the current page immediately.
        const auto viewport = bodyScroll_->viewport()->size();
        const int height = qMax(viewport.height(), placeholder_->heightForWidth(viewport.width()));
        stack_->resize(viewport.width(), height);
    }
    updateGeometry();
}
void SourcePane::setCompactBodyScrolling(bool enabled) {
    if (enabled == bool(bodyScroll_) || !stack_) return;
    auto *root = qobject_cast<QVBoxLayout *>(layout());
    if (!root) return;
    QPointer<QWidget> focused = QApplication::focusWidget();
    if (focused && !stack_->isAncestorOf(focused)) focused.clear();
    if (enabled) {
        root->removeWidget(stack_);
        bodyScroll_ = new QScrollArea(this);
        bodyScroll_->setObjectName("sourceBodyScroll");
        bodyScroll_->setFrameShape(QFrame::NoFrame);
        bodyScroll_->setWidgetResizable(true);
        bodyScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        bodyScroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        bodyScroll_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        bodyScroll_->setWidget(stack_);
        root->addWidget(bodyScroll_, 1);
        bodyScroll_->show();
    } else {
        auto *scroll = bodyScroll_;
        bodyScroll_ = nullptr;
        scroll->takeWidget();
        root->removeWidget(scroll);
        stack_->setParent(this);
        root->addWidget(stack_, 1);
        delete scroll;
    }
    stack_->show();
    updateGeometry();
    if (focused && focused->isEnabled() && focused->isVisible())
        focused->setFocus(Qt::OtherFocusReason);
}
void SourcePane::setStatus(const QString &text, const QString &tone) {
    const QString effective = QStringList{"success", "warning", "danger", "error", "info", "muted", "neutral"}
                                  .contains(tone) ? tone : QStringLiteral("info");
    if (statusText_ == text && statusTone_ == effective) return;
    statusText_ = text;
    statusTone_ = effective;
    static_cast<CompactStatus *>(status_)->setFullText(text);
    status_->setVisible(!text.isEmpty());
    theme::setState(status_, effective);
}
void SourcePane::refreshTheme() {
    updateIcon(emptyIcon_, "disconnect", theme::Tone::Muted, 20);
}
} // namespace rd
