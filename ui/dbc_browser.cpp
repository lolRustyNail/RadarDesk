// SPDX-License-Identifier: MIT
#include "ui/dbc_browser.h"
#include "ui/theme.h"
#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QHeaderView>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QComboBox>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QItemSelectionModel>
#include <QScrollArea>
#include <QFontDatabase>
#include <QBrush>
#include <QColor>
#include <QRegularExpression>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionHeader>
#include <QApplication>
#include <QMenu>
#include <QAction>
#include <algorithm>
#include <QToolButton>
#include <QFrame>
#include <QSizePolicy>
#include <QSignalBlocker>
#include <cmath>

namespace rd {
class DictionaryModel final : public QAbstractTableModel {
  public:
    explicit DictionaryModel(QStringList headers, QObject *p)
        : QAbstractTableModel(p), headers_(std::move(headers)) {}
    enum { StateRole = Qt::UserRole + 1 };
    struct Row {
        QVector<QVariant> cells;
        QVector<QVariant> sort;
        QString tooltip;
        QString state;
    };
    void replace(QVector<Row> rows) {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    }
    void refreshTheme() {
        if (!rows_.isEmpty())
            emit dataChanged(index(0, 0), index(rows_.size() - 1, headers_.size() - 1), {Qt::ForegroundRole});
    }
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : rows_.size();
    }
    int columnCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : headers_.size();
    }
    QVariant headerData(int n, Qt::Orientation o, int role) const override {
        return o == Qt::Horizontal && role == Qt::DisplayRole && n >= 0 && n < headers_.size()
                   ? QVariant(headers_.at(n))
                   : QVariant();
    }
    QVariant data(const QModelIndex &idx, int role) const override {
        if (!idx.isValid() || idx.row() >= rows_.size() || idx.column() >= headers_.size())
            return {};
        const auto &r = rows_.at(idx.row());
        if (role == Qt::DisplayRole)
            return r.cells.value(idx.column());
        if (role == Qt::UserRole)
            return r.sort.size() > idx.column() ? r.sort.at(idx.column()) : r.cells.value(idx.column());
        if (role == Qt::ToolTipRole)
            return r.tooltip.isEmpty() ? r.cells.value(idx.column()) : QVariant(r.tooltip);
        if (role == StateRole)
            return r.state;
        if (role == Qt::ForegroundRole && idx.column() == headers_.size() - 1) {
            const auto &t = theme::tokens();
            if (r.state == "valid")
                return QBrush(t.successText);
            if (r.state == "decode")
                return QBrush(t.warningText);
            if (r.state == "invalid")
                return QBrush(t.dangerText);
        }
        return {};
    }

  private:
    QStringList headers_;
    QVector<Row> rows_;
};
namespace {
QString idText(quint32 id, bool extended) {
    return QStringLiteral("0x") +
           QString::number(id, 16).toUpper().rightJustified(extended ? 8 : 3, QChar('0'));
}
QString stateText(const DbcMessage &m) {
    return !m.decodable ? QStringLiteral("不可解析")
           : m.sendable ? QStringLiteral("可编码 / 解码")
                        : QStringLiteral("仅解码");
}
QString stateKey(const DbcMessage &m) {
    return !m.decodable ? QStringLiteral("invalid")
           : m.sendable ? QStringLiteral("valid")
                        : QStringLiteral("decode");
}
QString muxText(const QString &m) {
    return m.isEmpty() ? QStringLiteral("常驻")
           : m == "M"  ? QStringLiteral("选择器 M")
                       : QStringLiteral("分支 ") + m;
}
QString number(double n) {
    return QString::number(n, 'g', 12);
}
QString dlcText(int n) {
    if (n >= 0 && n <= 8)
        return QString::number(n);
    const QVector<int> lengths = {12, 16, 20, 24, 32, 48, 64};
    const int i = lengths.indexOf(n);
    return i < 0 ? QStringLiteral("—") : QString::number(i + 9);
}
QString choicesText(const DbcSignal &f, int maxLines = 100) {
    QStringList lines;
    int n = 0;
    for (auto i = f.choices.cbegin(); i != f.choices.cend(); ++i) {
        if (n++ >= maxLines) {
            lines.append(QStringLiteral("…（共 %1 项）").arg(f.choices.size()));
            break;
        }
        lines.append(QStringLiteral("%1 → %2  [物理值 %3]")
                         .arg(i.key())
                         .arg(i.value(), number(double(i.key()) * f.factor + f.offset)));
    }
    return lines.join(QStringLiteral("\n"));
}
bool fieldValid(const DbcSignal &f) {
    return f.startBit >= 0 && f.bitLength > 0 && f.bitLength <= 64 && std::isfinite(f.factor) &&
           f.factor != 0 && std::isfinite(f.offset) && std::isfinite(f.minimum) && std::isfinite(f.maximum) &&
           f.minimum <= f.maximum;
}
QStringList terms(const QString &q) {
    return q.trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
}
bool containsTerms(const QString &corpus, const QString &q) {
    for (const auto &part : terms(q))
        if (!corpus.contains(part, Qt::CaseInsensitive))
            return false;
    return true;
}
QString fieldCorpus(const DbcSignal &f) {
    return f.name + " " + f.unit + " " + muxText(f.mux) + " " + (f.intel ? "Intel little" : "Motorola big") +
           " " + (f.isSigned ? "signed 有符号" : "unsigned 无符号") + " " + choicesText(f);
}
QString messageCorpus(const DbcMessage &m) {
    QString text = m.name + " " + idText(m.id, m.extended) + " 0x" + QString::number(m.id, 16) + " " +
                   QString::number(m.id) + " " + (m.extended ? "EXT 扩展" : "STD 标准") + " " + stateText(m) +
                   " " + m.issue;
    for (const auto &f : m.fields)
        text += " " + f.name + " " + f.unit;
    return text;
}
QLabel *sectionTitle(const QString &title, QWidget *parent) {
    auto *l = new QLabel(title, parent);
    theme::setRole(l, "section");
    return l;
}
QLabel *smallInfo(QWidget *parent) {
    auto *l = new QLabel(parent);
    l->setTextFormat(Qt::PlainText);
    theme::setRole(l, "muted");
    l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    return l;
}
void tableSetup(QTableView *t) {
    t->setAlternatingRowColors(true);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(25);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    t->horizontalHeader()->setStretchLastSection(false);
    t->setSortingEnabled(true);
    t->setWordWrap(false);
    t->setShowGrid(false);
    t->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    t->setTextElideMode(Qt::ElideRight);
    t->setMinimumWidth(0);
}
// At large type the default minimum for a stretch section can cut through
// the second Han character even when the section itself is fully visible.
// Retain the native section and sort affordance; let the existing table
// scrollbar carry the excess width instead of losing part of the heading.
void reserveDictionaryHeading(QTableView *table, int nameColumn) {
    auto *header = table->horizontalHeader();
    const auto styledWidth = [=](int column) {
        QStyleOptionHeader option;
        option.initFrom(header);
        option.section = column;
        option.orientation = Qt::Horizontal;
        option.text = table->model()->headerData(column, Qt::Horizontal).toString();
        option.sortIndicator = QStyleOptionHeader::SortDown;
        return header->style()->sizeFromContents(QStyle::CT_HeaderSection, &option, {}, header).width();
    };
    const int width = styledWidth(nameColumn);
    if (width > 0 && width != header->minimumSectionSize())
        header->setMinimumSectionSize(width);

    // The other sections stay interactive. Fit only the current sorted
    // heading when its sort column/required styled width changes, including
    // the default 起始/位宽 column. Do not globally widen unsorted sections
    // or fight a later manual header resize by the user.
    const int sorted = header->sortIndicatorSection();
    if (!header->isSortIndicatorShown() || sorted < 0 || sorted >= header->count() ||
        sorted == nameColumn || header->isSectionHidden(sorted) ||
        header->sectionResizeMode(sorted) != QHeaderView::Interactive) {
        header->setProperty("rdFittedSortColumn", -1);
        return;
    }
    const int required = styledWidth(sorted);
    const bool changed = header->property("rdFittedSortColumn").toInt() != sorted ||
                         header->property("rdFittedSortWidth").toInt() != required;
    header->setProperty("rdFittedSortColumn", sorted);
    header->setProperty("rdFittedSortWidth", required);
    if (changed && required > header->sectionSize(sorted))
        header->resizeSection(sorted, required);
}

class StateDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QString text = opt.text;
        const QString state = index.data(DictionaryModel::StateRole).toString();
        const auto &t = theme::tokens();
        QColor bg = t.mutedFill, fg = t.mutedText;
        if (state == "valid") {
            bg = t.successFill;
            fg = t.successText;
        } else if (state == "decode") {
            bg = t.warningFill;
            fg = t.warningText;
        } else if (state == "invalid") {
            bg = t.dangerFill;
            fg = t.dangerText;
        }
        opt.text.clear();
        const auto *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
        const auto rect = option.rect.adjusted(5, 3, -5, -3);
        if (rect.width() < 10 || rect.height() < 10)
            return;
        p->save();
        p->setClipRect(option.rect);
        p->setRenderHint(QPainter::Antialiasing);
        QFont font = option.font;
        font.setWeight(QFont::Medium);
        p->setFont(font);
        const QFontMetrics fm(font);
        const QString label = fm.elidedText(text, Qt::ElideRight, std::max(0, rect.width() - 10));
        const int w = std::min(rect.width(), fm.horizontalAdvance(label) + 12);
        const QRect chip(rect.left(), rect.center().y() - std::min(21, rect.height()) / 2, w,
                         std::min(21, rect.height()));
        p->setPen(Qt::NoPen);
        p->setBrush(bg);
        p->drawRoundedRect(chip, 4, 4);
        p->setPen(fg);
        p->drawText(chip, Qt::AlignCenter, label);
        p->restore();
    }
};
} // namespace
DbcBrowser::DbcBrowser(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("dbcBrowser"));
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(10, 9, 10, 9);
    root->setSpacing(7);
    auto *head = new QHBoxLayout;
    head->setSpacing(7);
    auto *title = sectionTitle(QStringLiteral("DBC 信号字典"), this);
    head->addWidget(title);
    channel_ = new QComboBox(this);
    channel_->setObjectName(QStringLiteral("dbcChannel"));
    channel_->addItems({QStringLiteral("CAN0"), QStringLiteral("CAN1")});
    channel_->setToolTip(QStringLiteral("切换独立通道的 DBC 映射，不发送报文"));
    head->addWidget(channel_);
    import_ = new QPushButton(this);
    import_->setObjectName("dbcImportForChannel");
    import_->setToolTip(QStringLiteral("选择本地 DBC，仅应用到当前工程逻辑 CAN 通道，不连接硬件"));
    head->addWidget(import_);
    connect(import_, &QPushButton::clicked, this, [this] { emit importRequested(channel_->currentText()); });
    mappingInfo_ = smallInfo(this);
    mappingInfo_->setObjectName(QStringLiteral("dbcMappingStatus"));
    mappingInfo_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    mappingInfo_->setMaximumWidth(460);
    head->addWidget(mappingInfo_);
    head->addStretch();
    root->addLayout(head);
    provenanceInfo_ = smallInfo(this);
    provenanceInfo_->setObjectName(QStringLiteral("dbcStartProvenance"));
    provenanceInfo_->setAccessibleName(QStringLiteral("录制开始 DBC 指纹比较"));
    provenanceInfo_->hide();
    root->addWidget(provenanceInfo_);
    auto *split = new QSplitter(Qt::Horizontal, this);
    split->setChildrenCollapsible(false);
    split->setHandleWidth(5);
    root->addWidget(split, 1);
    auto *left = new QWidget(split);
    left->setMinimumWidth(252);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->setSpacing(5);
    auto *lh = new QHBoxLayout;
    lh->setSpacing(5);
    lh->addWidget(sectionTitle(QStringLiteral("报文目录"), left));
    messageInfo_ = smallInfo(left);
    messageInfo_->setObjectName(QStringLiteral("dbcMessageCount"));
    messageInfo_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    lh->addWidget(messageInfo_, 1);
    ll->addLayout(lh);
    auto *lsearch = new QHBoxLayout;
    lsearch->setSpacing(5);
    messageSearch_ = new QLineEdit(left);
    messageSearch_->setObjectName(QStringLiteral("dbcMessageSearch"));
    messageSearch_->setPlaceholderText(QStringLiteral("报文 / ID / 信号"));
    messageSearch_->setClearButtonEnabled(true);
    messageSearch_->setToolTip(
        QStringLiteral("支持多个空格分隔条件，匹配报文名称、十六进制/十进制 ID、扩展格式、字段和诊断"));
    messageSearch_->setMinimumWidth(75);
    lsearch->addWidget(messageSearch_, 1);
    stateFilter_ = new QComboBox(left);
    stateFilter_->setObjectName(QStringLiteral("dbcStateFilter"));
    stateFilter_->addItems({QStringLiteral("全部"), QStringLiteral("可编码/解码"), QStringLiteral("仅解码"),
                            QStringLiteral("不可解析")});
    stateFilter_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    stateFilter_->setMinimumContentsLength(6);
    stateFilter_->setToolTip(QStringLiteral("按数据库定义的解析/编码能力筛选；不代表实际硬件发帧许可"));
    lsearch->addWidget(stateFilter_);
    ll->addLayout(lsearch);
    messages_ = new QTableView(left);
    messages_->setObjectName(QStringLiteral("dbcMessages"));
    messageModel_ =
        new DictionaryModel({QStringLiteral("CAN ID"), QStringLiteral("报文"), QStringLiteral("B / DLC"),
                             QStringLiteral("信号"), QStringLiteral("状态")},
                            this);
    messageProxy_ = new QSortFilterProxyModel(this);
    messageProxy_->setSourceModel(messageModel_);
    messageProxy_->setSortRole(Qt::UserRole);
    messages_->setModel(messageProxy_);
    tableSetup(messages_);
    auto *mh = messages_->horizontalHeader();
    mh->setSectionResizeMode(QHeaderView::Interactive);
    mh->setSectionResizeMode(1, QHeaderView::Stretch);
    messages_->setColumnWidth(0, 115);
    messages_->setColumnWidth(2, 62);
    messages_->setColumnWidth(3, 48);
    messages_->setColumnWidth(4, 104);
    messages_->setItemDelegateForColumn(4, new StateDelegate(messages_));
    messages_->sortByColumn(0, Qt::AscendingOrder);
    ll->addWidget(messages_, 1);
    auto *right = new QWidget(split);
    right->setMinimumWidth(320);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->setSpacing(5);
    auto *rh = new QHBoxLayout;
    rh->setSpacing(5);
    contextTitle_ = sectionTitle(QStringLiteral("信号字段"), right);
    rh->addWidget(contextTitle_);
    signalInfo_ = smallInfo(right);
    signalInfo_->setObjectName(QStringLiteral("dbcSignalCount"));
    rh->addWidget(signalInfo_, 1);
    watch_ = new QPushButton(QStringLiteral("加入监视"), right);
    watch_->setObjectName(QStringLiteral("dbcWatch"));
    watch_->setEnabled(false);
    theme::setRole(watch_, "primary");
    rh->addWidget(watch_);
    rl->addLayout(rh);
    auto *rsearch = new QHBoxLayout;
    rsearch->setSpacing(5);
    signalSearch_ = new QLineEdit(right);
    signalSearch_->setObjectName(QStringLiteral("dbcSignalSearch"));
    signalSearch_->setClearButtonEnabled(true);
    signalSearch_->setPlaceholderText(QStringLiteral("信号名称 / 单位 / 枚举 / 复用"));
    signalSearch_->setToolTip(QStringLiteral("搜索当前报文的字段名称、单位、字节序、符号、分支及枚举"));
    signalSearch_->setMinimumWidth(80);
    rsearch->addWidget(signalSearch_, 1);
    columns_ = new QToolButton(right);
    columns_->setObjectName("dbcFieldsColumns");
    columns_->setText(QStringLiteral("字段列"));
    columns_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    columns_->setPopupMode(QToolButton::InstantPopup);
    theme::setRole(columns_, "tool");
    columns_->setToolTip(QStringLiteral("紧凑显示关键字段；全部字段可展开，所有属性始终位于下方详情"));
    auto *colsMenu = new QMenu(columns_);
    auto *compact = colsMenu->addAction(QStringLiteral("紧凑字段"));
    auto *full = colsMenu->addAction(QStringLiteral("全部字段"));
    compact->setCheckable(true);
    full->setCheckable(true);
    connect(colsMenu, &QMenu::aboutToShow, this, [this, compact, full] {
        compact->setChecked(!fullFields_);
        full->setChecked(fullFields_);
    });
    connect(compact, &QAction::triggered, this, [this] { setFullFields(false); });
    connect(full, &QAction::triggered, this, [this] { setFullFields(true); });
    columns_->setMenu(colsMenu);
    rsearch->addWidget(columns_);
    rl->addLayout(rsearch);
    signals_ = new QTableView(right);
    signals_->setObjectName(QStringLiteral("dbcSignals"));
    signalModel_ =
        new DictionaryModel({QStringLiteral("信号"), QStringLiteral("起始/位宽"), QStringLiteral("字节序"),
                             QStringLiteral("比例/偏移"), QStringLiteral("物理范围"), QStringLiteral("单位"),
                             QStringLiteral("枚举"), QStringLiteral("复用"), QStringLiteral("诊断")},
                            this);
    signalProxy_ = new QSortFilterProxyModel(this);
    signalProxy_->setSourceModel(signalModel_);
    signalProxy_->setSortRole(Qt::UserRole);
    signals_->setModel(signalProxy_);
    tableSetup(signals_);
    signals_->setItemDelegateForColumn(8, new StateDelegate(signals_));
    auto *sh = signals_->horizontalHeader();
    sh->setSectionResizeMode(QHeaderView::Interactive);
    sh->setSectionResizeMode(0, QHeaderView::Stretch);
    const int widths[] = {120, 82, 105, 105, 105, 54, 55, 85, 82};
    for (int i = 1; i < 9; ++i)
        signals_->setColumnWidth(i, widths[i]);
    signals_->sortByColumn(1, Qt::AscendingOrder);
    rl->addWidget(signals_, 1);
    // One concise native detail area; no external links or hidden transmission.
    auto *detailHeader = sectionTitle(QStringLiteral("字段属性"), right);
    rl->addWidget(detailHeader);
    auto *sc = new QScrollArea(right);
    sc->setWidgetResizable(true);
    sc->setMinimumHeight(94);
    sc->setMaximumHeight(134);
    sc->setFrameShape(QFrame::NoFrame);
    sc->setObjectName("dbcDetailsScroll");
    theme::setRole(sc, "card");
    details_ = new QLabel(sc);
    details_->setObjectName(QStringLiteral("dbcDetails"));
    details_->setTextFormat(Qt::PlainText);
    details_->setWordWrap(true);
    details_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    details_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details_->setContentsMargins(9, 7, 9, 7);
    theme::setRole(details_, "muted");
    details_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    sc->setWidget(details_);
    rl->addWidget(sc);
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(0, 5);
    split->setStretchFactor(1, 6);
    split->setSizes({350, 470});
    connect(mh, &QHeaderView::sortIndicatorChanged, this,
            [this] { reserveDictionaryHeading(messages_, 1); });
    connect(sh, &QHeaderView::sortIndicatorChanged, this,
            [this] { reserveDictionaryHeading(signals_, 0); });
    setFullFields(false);
    connect(channel_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { refreshMessages(); });
    connect(messageSearch_, &QLineEdit::textChanged, this, [this] { refreshMessages(); });
    connect(stateFilter_, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { refreshMessages(); });
    connect(signalSearch_, &QLineEdit::textChanged, this, [this] { refreshSignals(); });
    connect(messages_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this] { refreshSignals(); });
    connect(signals_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this] { refreshDetails(); });
    connect(watch_, &QPushButton::clicked, this, &DbcBrowser::requestWatch);
    refreshMessages();
    refreshTheme();
}
void DbcBrowser::setFullFields(bool full) {
    fullFields_ = full;
    messages_->setColumnHidden(2, !full);
    messages_->setColumnHidden(3, !full);
    for (int c : {2, 3, 6, 7})
        signals_->setColumnHidden(c, !full);
    columns_->setText(full ? QStringLiteral("全部字段") : QStringLiteral("紧凑字段"));
    reserveDictionaryHeading(messages_, 1);
    reserveDictionaryHeading(signals_, 0);
}
void DbcBrowser::refreshTheme() {
    watch_->setIcon(theme::icon("watch", theme::tokens().foregroundOnAccent));
    columns_->setIcon(theme::icon("settings"));
    // Native QLineEdit actions retain clear functionality; adorn search using a
    // non-interactive leading icon (one per edit, regenerated on theme switch).
    for (auto *edit : {messageSearch_, signalSearch_}) {
        auto *existing = edit->findChild<QAction *>("dbcSearchGlyph", Qt::FindDirectChildrenOnly);
        if (!existing) {
            existing = edit->addAction(theme::icon("search", theme::Tone::Muted), QLineEdit::LeadingPosition);
            existing->setObjectName("dbcSearchGlyph");
        } else
            existing->setIcon(theme::icon("search", theme::Tone::Muted));
    }
    reserveDictionaryHeading(messages_, 1);
    reserveDictionaryHeading(signals_, 0);
    messageModel_->refreshTheme();
    signalModel_->refreshTheme();
    messages_->viewport()->update();
    signals_->viewport()->update();
}
int DbcBrowser::currentChannel() const {
    return channel_->currentIndex() == 1 ? 1 : 0;
}
void DbcBrowser::setChannel(const QString &channel) {
    if (channel == "CAN0" || channel == "CAN1")
        channel_->setCurrentText(channel);
}
void DbcBrowser::setDatabase(const QString &channel, const DbcDatabase *db, const QString &label,
                             const QString &problem) {
    if (channel != "CAN0" && channel != "CAN1")
        return;
    const int i = (channel == "CAN1" ? 1 : 0);
    Mapping snapshot;
    snapshot.label = label;
    if (db) {
        snapshot.db = *db;
        snapshot.mapped = true;
    } else {
        snapshot.problem = problem;
    }
    mappings_[i] = std::move(snapshot);
    if (i == currentChannel())
        refreshMessages();
}
const DbcMessage *DbcBrowser::selectedMessage() const {
    const auto src = messageProxy_->mapToSource(messages_->currentIndex());
    const auto &ms = mappings_[currentChannel()].db.messages();
    if (!src.isValid() || src.row() < 0 || src.row() >= visibleMessages_.size())
        return nullptr;
    const int n = visibleMessages_.at(src.row());
    return n >= 0 && n < ms.size() ? &ms.at(n) : nullptr;
}
const DbcSignal *DbcBrowser::selectedSignal() const {
    const auto *m = selectedMessage();
    const auto src = signalProxy_->mapToSource(signals_->currentIndex());
    if (!m || !src.isValid() || src.row() < 0 || src.row() >= visibleSignals_.size())
        return nullptr;
    const int n = visibleSignals_.at(src.row());
    return n >= 0 && n < m->fields.size() ? &m->fields.at(n) : nullptr;
}
void DbcBrowser::setReplayProvenance(bool replay, const DbcStartMappings &mappings) {
    if (replay == replayProvenance_ && mappings == startMappings_) return;
    replayProvenance_ = replay;
    startMappings_ = mappings;
    refreshProvenance();
}
void DbcBrowser::refreshProvenance() {
    provenanceInfo_->setVisible(replayProvenance_);
    if (!replayProvenance_) {
        provenanceInfo_->clear();
        provenanceInfo_->setToolTip({});
        return;
    }
    const auto i = currentChannel();
    const auto &map = mappings_[i];
    const auto current = dbcStartFingerprint(map.mapped ? &map.db : nullptr);
    const auto &start = startMappings_[i];
    const auto comparison = compareDbcStart(start, current);
    const auto summary = dbcStartSummary(start, current);
    provenanceInfo_->setText(summary);
    provenanceInfo_->setToolTip(dbcStartDetail(start, current) + QStringLiteral("\n") + dbcStartBoundaryText());
    theme::setState(provenanceInfo_, comparison == DbcStartComparison::SameDefinition ||
                                     comparison == DbcStartComparison::BothUnmapped ? "success" : "warning");
}
void DbcBrowser::setImportAllowed(bool allowed) { import_->setVisible(allowed); }
void DbcBrowser::refreshMessages() {
    refreshProvenance();
    const auto &map = mappings_[currentChannel()];
    const QString label = map.label.isEmpty() ? QStringLiteral("DBC 快照") : map.label;
    const bool failed = !map.mapped && !map.problem.isEmpty();
    import_->setText(failed ? QStringLiteral("重新关联…")
                            : map.mapped ? QStringLiteral("更换 DBC…") : QStringLiteral("导入 DBC…"));
    import_->setAccessibleName(channel_->currentText() + QStringLiteral(" · ") + import_->text());
    if (failed) {
        mappingInfo_->setText(QStringLiteral("映射加载失败") +
                              (map.label.isEmpty() ? QString() : QStringLiteral(" · ") + map.label));
        mappingInfo_->setToolTip(QStringLiteral("<qt>") +
            map.problem.toHtmlEscaped().replace('\n', QStringLiteral("<br/>")) +
            QStringLiteral("</qt>"));
        // The complete configured identity and actual failure remain
        // accessible even if the free window has a narrow viewport.
        mappingInfo_->setAccessibleName(mappingInfo_->text());
        mappingInfo_->setAccessibleDescription(map.problem);
    } else {
        mappingInfo_->setText(map.mapped ? QStringLiteral("%1   ·   %2 报文   ·   %3 警告")
                                               .arg(label)
                                               .arg(map.db.messages().size())
                                               .arg(map.db.warnings().size())
                                         : QStringLiteral("未映射 DBC"));
        mappingInfo_->setToolTip(
            map.mapped ? (label + QStringLiteral("\n") + map.db.warnings().join(QStringLiteral("\n")))
                       : QStringLiteral("请在项目中导入该通道的 DBC"));
        mappingInfo_->setAccessibleName(mappingInfo_->text());
        mappingInfo_->setAccessibleDescription(mappingInfo_->toolTip());
    }
    theme::setRole(mappingInfo_, map.mapped || failed ? "pill" : "muted");
    theme::setState(mappingInfo_, failed                       ? "warning"
                                  : !map.mapped                ? "muted"
                                  : map.db.warnings().isEmpty() ? "success"
                                                                : "warning");
    messages_->selectionModel()->clear();
    visibleMessages_.clear();
    QVector<DictionaryModel::Row> rows;
    const auto &ms = map.db.messages();
    for (int i = 0; i < ms.size(); i++) {
        const auto &m = ms.at(i);
        const int f = stateFilter_->currentIndex();
        if ((f == 1 && (!m.sendable || !m.decodable)) || (f == 2 && (!m.decodable || m.sendable)) ||
            (f == 3 && m.decodable))
            continue;
        if (!containsTerms(messageCorpus(m), messageSearch_->text()))
            continue;
        visibleMessages_.append(i);
        DictionaryModel::Row row;
        const QString formatted =
            idText(m.id, m.extended) + (m.extended ? QStringLiteral(" EXT") : QStringLiteral(" STD"));
        row.cells = {formatted, m.name, QStringLiteral("%1 / %2").arg(m.length).arg(dlcText(m.length)),
                     m.fields.size(), stateText(m)};
        row.sort = {QVariant::fromValue(qulonglong(m.id) * 2 + (m.extended ? 1 : 0)), m.name, m.length,
                    m.fields.size(), stateText(m)};
        row.tooltip = formatted + QStringLiteral("  ") + m.name +
                      QStringLiteral("\n%1 B / DLC %2 · ").arg(m.length).arg(dlcText(m.length)) +
                      stateText(m) + (m.issue.isEmpty() ? QString() : QStringLiteral("\n") + m.issue);
        row.state = stateKey(m);
        rows.append(std::move(row));
    }
    messageModel_->replace(std::move(rows));
    messageInfo_->setText(QStringLiteral("%1 / %2").arg(visibleMessages_.size()).arg(ms.size()));
    messageInfo_->setToolTip(messageInfo_->text());
    // No selection is carried across mappings/filter resets; users choose a row explicitly.
    messages_->setCurrentIndex(QModelIndex());
    refreshSignals();
}
void DbcBrowser::refreshSignals() {
    signals_->selectionModel()->clear();
    visibleSignals_.clear();
    QVector<DictionaryModel::Row> rows;
    const auto *m = selectedMessage();
    if (m)
        for (int i = 0; i < m->fields.size(); i++) {
            const auto &f = m->fields.at(i);
            if (!containsTerms(fieldCorpus(f), signalSearch_->text()))
                continue;
            visibleSignals_.append(i);
            DictionaryModel::Row row;
            const bool good = fieldValid(f) && m->decodable;
            row.cells = {f.name,
                         QStringLiteral("%1 / %2").arg(f.startBit).arg(f.bitLength),
                         QStringLiteral("%1 · %2").arg(f.intel ? "Intel" : "Motorola",
                                                       f.isSigned ? QStringLiteral("有符号")
                                                                  : QStringLiteral("无符号")),
                         number(f.factor) + QStringLiteral(" / ") + number(f.offset),
                         number(f.minimum) + QStringLiteral("…") + number(f.maximum),
                         f.unit.isEmpty() ? QStringLiteral("—") : f.unit,
                         f.choices.isEmpty() ? QStringLiteral("—")
                                             : QString::number(f.choices.size()) + QStringLiteral(" 项"),
                         muxText(f.mux),
                         good ? QStringLiteral("可解码") : QStringLiteral("需核实")};
            row.sort = {f.name, f.startBit,       row.cells[2],   f.factor,    f.minimum,
                        f.unit, f.choices.size(), muxText(f.mux), row.cells[8]};
            row.tooltip = f.name + QStringLiteral("\n") + choicesText(f) +
                          (m->issue.isEmpty() ? QString() : QStringLiteral("\n") + m->issue);
            row.state = good ? QStringLiteral("valid") : QStringLiteral("invalid");
            rows.append(std::move(row));
        }
    signalModel_->replace(std::move(rows));
    signals_->setCurrentIndex(QModelIndex());
    signalInfo_->setText(
        m ? QStringLiteral("%1 · %2/%3").arg(m->name).arg(visibleSignals_.size()).arg(m->fields.size())
          : QStringLiteral("请选择报文"));
    signalInfo_->setToolTip(signalInfo_->text());
    refreshDetails();
}
void DbcBrowser::refreshDetails() {
    const auto *m = selectedMessage();
    const auto *f = selectedSignal();
    watch_->setEnabled(m && f && m->decodable && fieldValid(*f));
    if (!m) {
        theme::setRole(details_, "empty");
        // An empty selection has no field properties, even if the preceding
        // channel/filter held a valid signal. Never hover the old mapping.
        details_->setToolTip({});
        watch_->setToolTip(QStringLiteral("需选择可解码的信号"));
        details_->setText(
            mappings_[currentChannel()].mapped
                ? QStringLiteral(
                      "选择报文与信号以查看位宽、工程值转换、枚举和诊断。仅明确点击“加入监视”才创建监视项。")
                : QStringLiteral("本通道尚无数据库映射。请先在项目中导入该通道 DBC。"));
        return;
    }
    QString d = QStringLiteral("%1  %2  |  %3, %4 B / DLC %5\n状态：%6")
                    .arg(idText(m->id, m->extended), m->name,
                         m->extended ? QStringLiteral("扩展") : QStringLiteral("标准"))
                    .arg(m->length)
                    .arg(dlcText(m->length), stateText(*m));
    if (!m->issue.isEmpty())
        d += QStringLiteral("\n诊断：") + m->issue;
    if (f) {
        d += QStringLiteral("\n%1   · 位 %2 / %3  · %4 / %5\n物理值 = 原始值 × %6 + %7，范围 %8…%9 %10；%11")
                 .arg(f->name)
                 .arg(f->startBit)
                 .arg(f->bitLength)
                 .arg(f->intel ? "Intel" : "Motorola",
                      f->isSigned ? QStringLiteral("有符号") : QStringLiteral("无符号"))
                 .arg(number(f->factor), number(f->offset), number(f->minimum), number(f->maximum), f->unit,
                      muxText(f->mux));
        if (!fieldValid(*f))
            d += QStringLiteral("\n字段参数不合法，禁止加入监视。");
        if (!f->choices.isEmpty())
            d += QStringLiteral("\n枚举：\n") + choicesText(*f, 100);
    }
    theme::setRole(details_, "muted");
    details_->setText(d);
    details_->setToolTip(d.left(2000));
    watch_->setToolTip(watch_->isEnabled()
                           ? QStringLiteral("加入所选通道、帧格式、报文和信号的监视项（不发送报文）")
                           : QStringLiteral("需选择可解码的信号"));
}
void DbcBrowser::requestWatch() {
    const auto *m = selectedMessage();
    const auto *f = selectedSignal();
    if (!m || !f || !m->decodable || !fieldValid(*f))
        return;
    emit watchRequested(channel_->currentText(), m->id, m->extended, f->name);
}
} // namespace rd
