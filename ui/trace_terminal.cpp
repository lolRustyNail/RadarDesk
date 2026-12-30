// SPDX-License-Identifier: MIT
#include "ui/trace_terminal.h"
#include "ui/replay_observation.h"
#include "ui/can_field_provenance.h"
#include "ui/theme.h"
#include "ui/terminal_highlight_delegate.h"
#include "ui/terminal_highlight_dialog.h"
#include "ui/device_workspace_widgets.h"
#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QFontMetricsF>
#include <QMap>
#include <limits>
#include <QTableView>
#include <QTableWidget>
#include <QHeaderView>
#include <QVBoxLayout>
#include <QFrame>
#include <QAbstractScrollArea>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QEvent>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QComboBox>
#include <QIntValidator>
#include <QLineEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QFontDatabase>
#include <QLocale>
#include <QColor>
#include <QBrush>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QVariant>
#include <QRegularExpression>
#include <QScrollBar>
#include <QScrollArea>
#include <QResizeEvent>
#include <QPersistentModelIndex>
#include <QItemSelectionModel>
#include <QTimer>
#include <QSpinBox>
#include <QApplication>
#include <QClipboard>
#include <QAction>
#include <QKeySequence>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QFileDialog>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <QMenu>
#include <QWidgetAction>
#include <QSizePolicy>
#include <QInputDialog>
#include <QJsonArray>
#include <QFile>
#include <QDir>
#include <algorithm>
#include <utility>
#include <functional>

namespace rd {
namespace {
constexpr int TraceLimit = 10000, TerminalLimit = 2000, PendingLimit = 65536;
constexpr qint64 TerminalViewLimit = 4 * 1024 * 1024;
constexpr int DisplayLineLimit = 8192;
QByteArray bytesOf(const RawEvent &e) {
    return e.serial ? e.data : e.can.data;
}
QString channelOf(const RawEvent &e) {
    return e.channel;
}
QString elapsed(qint64 ns) {
    return QString::number(double(ns) / 1e9, 'f', 6);
}
QString hexText(const QByteArray &b) {
    return hexBytes(b);
}
// Some Qt platform font databases (including the Windows offscreen
// FreeType backend) can resolve FixedFont to a proportional face. Validate
// the actually resolved ASCII metrics, not just a requested family name.
// Cache the choice for the current interface font: no family scan per cell.
QFont traceFixedFont() {
    struct Cache { QFont interfaceFont, chosen; bool ready = false; };
    static Cache cache;
    const QFont interfaceFont = QApplication::font();
    if (cache.ready && cache.interfaceFont == interfaceFont) return cache.chosen;
    const auto sized = [&](QFont font) {
        if (interfaceFont.pointSizeF() > 0) font.setPointSizeF(interfaceFont.pointSizeF());
        else if (interfaceFont.pixelSize() > 0) font.setPixelSize(interfaceFont.pixelSize());
        return font;
    };
    const auto verified = [](const QFont &font) {
        const QFontMetricsF metrics(font);
        const qreal advance = metrics.horizontalAdvance(QLatin1Char('0'));
        if (advance <= 0) return false;
        for (const QChar c : QStringLiteral("0123456789ABCDEFabcdefxX .+-"))
            if (!metrics.inFont(c) || qAbs(metrics.horizontalAdvance(c) - advance) >= 0.15)
                return false;
        return true;
    };
    const QFont system = sized(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    QFont chosen = system;
    if (!verified(chosen)) {
        const auto installed = QFontDatabase::families();
        QStringList candidates;
        const QStringList preferred{
            QStringLiteral("Consolas"), QStringLiteral("Cascadia Mono"),
            QStringLiteral("DejaVu Sans Mono"), QStringLiteral("Liberation Mono"),
            QStringLiteral("Menlo"), QStringLiteral("Monaco"), QStringLiteral("Courier New"),
            QStringLiteral("Noto Sans Mono"), QStringLiteral("Ubuntu Mono"),
            QStringLiteral("Roboto Mono"), QStringLiteral("JetBrains Mono"),
            QStringLiteral("Fira Code"), QStringLiteral("IBM Plex Mono"),
            QStringLiteral("Source Code Pro"), QStringLiteral("Inconsolata")};
        for (const auto &name : preferred)
            for (const auto &family : installed)
                if (family.compare(name, Qt::CaseInsensitive) == 0 && !candidates.contains(family))
                    candidates.append(family);
        for (const auto &family : installed)
            if (QFontDatabase::isFixedPitch(family) && !candidates.contains(family))
                candidates.append(family);
        bool found = false;
        for (const auto &family : candidates) {
            QFont trial = system;
            trial.setFamily(family);
            trial.setStyleHint(QFont::Monospace);
            trial.setFixedPitch(true);
            if (verified(trial)) {
                chosen = trial;
                found = true;
                break;
            }
        }
        // No suitable installed face: keep the platform fallback readable at
        // the selected size, without claiming that it is verified monospace.
        if (!found) qWarning("Trace: no installed fixed-width face passed ASCII glyph checks");
    }
    cache = {interfaceFont, chosen, true};
    return cache.chosen;
}
// Native qwindows may keep class-specific widget defaults even after
// QApplication::setFont and a stylesheet refresh. Trace's ordinary cells and
// header must follow the same user size as its fixed-width numeric cells.
void syncTraceTableTextSize(QTableView *table) {
    const QFont requested = QApplication::font();
    const auto match = [&](QWidget *widget) {
        if (!widget) return;
        QFont current = widget->font();
        if (requested.pointSizeF() > 0 && current.pointSizeF() != requested.pointSizeF()) {
            current.setPointSizeF(requested.pointSizeF());
            widget->setFont(current);
        } else if (requested.pointSizeF() <= 0 && requested.pixelSize() > 0 &&
                   current.pixelSize() != requested.pixelSize()) {
            current.setPixelSize(requested.pixelSize());
            widget->setFont(current);
        }
    };
    // Retain each actual family's style and all existing row/column geometry.
    match(table);
    match(table->viewport());
    match(table->horizontalHeader());
    match(table->horizontalHeader()->viewport());
}
QString frameId(quint32 id) {
    return formatId(id);
}
QString direction(const RawEvent &e) {
    return e.tx ? QStringLiteral("TX") : QStringLiteral("RX");
}
bool parseId(const QString &text, quint32 *out) {
    QString s = text.trimmed();
    if (s.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive))
        s = s.mid(2);
    static const QRegularExpression allowed(QStringLiteral("^[0-9a-fA-F]{1,8}$"));
    if (!allowed.match(s).hasMatch())
        return false;
    bool ok = false;
    quint32 value = s.toUInt(&ok, 16);
    if (!ok || value > 0x1fffffffU)
        return false;
    *out = value;
    return true;
}
QLabel *label(const QString &s, QWidget *parent) {
    auto *l = new QLabel(s, parent);
    theme::setRole(l, QStringLiteral("muted"));
    return l;
}
// Preserve the complete QLabel text for accessibility, inspection and
// existing exact-link semantics. Only paint a compact candidate/ellipsis when
// space is limited. This is a local muted label, not a style override.
class ElidingStatusLabel final : public QLabel {
  public:
    explicit ElidingStatusLabel(QWidget *parent) : QLabel(parent) {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    void setFullStatus(const QString &full, const QString &compact = {}, const QString &essential = {}) {
        const bool changed = text() != full || compact_ != compact || essential_ != essential;
        compact_ = compact;
        essential_ = essential;
        if (text() != full)
            setText(full);
        if (accessibleName() != full)
            setAccessibleName(full);
        if (changed)
            update();
    }
  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        QStyleOption option;
        option.initFrom(this);
        style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
        const QRect area = contentsRect().adjusted(margin(), 0, -margin(), 0);
        if (area.width() <= 0)
            return;
        const auto metrics = fontMetrics();
        const auto full = text();
        auto candidate = metrics.horizontalAdvance(full) <= area.width() || compact_.isEmpty()
                             ? full : compact_;
        if (!essential_.isEmpty() && metrics.horizontalAdvance(candidate) > area.width())
            candidate = essential_;
        const auto shown = metrics.elidedText(candidate, Qt::ElideRight, area.width());
        style()->drawItemText(&painter, area, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                              palette(), isEnabled(), shown, QPalette::WindowText);
    }
  private:
    QString compact_, essential_;
};
QLabel *elidingStatusLabel(const QString &text, QWidget *parent) {
    auto *result = new ElidingStatusLabel(parent);
    theme::setRole(result, QStringLiteral("muted"));
    result->setFullStatus(text);
    result->setToolTip(text);
    return result;
}
void setElidingStatus(QLabel *label, const QString &text, const QString &compact = {},
                      const QString &essential = {}) {
    auto *local = static_cast<ElidingStatusLabel *>(label);
    local->setFullStatus(text, compact, essential);
}
void secondaryButton(QPushButton *button, const QString &iconName = {}) {
    theme::setRole(button, QStringLiteral("tool"));
    button->setFlat(true);
    if (!iconName.isEmpty()) {
        button->setProperty("rdTraceIcon", iconName);
        button->setIcon(theme::icon(iconName));
        button->setIconSize(QSize(16, 16));
    }
}
void refreshToolIcons(QWidget *panel) {
    for (auto *button : panel->findChildren<QPushButton *>()) {
        const auto name = button->property("rdTraceIcon").toString();
        if (!name.isEmpty())
            button->setIcon(theme::icon(name));
    }
}
void statusTone(QLabel *widget, bool error) {
    const QString state = error ? QStringLiteral("danger") : QString();
    if (widget->property("rdState").toString() != state)
        theme::setState(widget, state);
}
QColor softWarning() {
    return theme::tokens().warningFill;
}
QComboBox *choices(QWidget *parent, const QStringList &items) {
    auto *c = new QComboBox(parent);
    c->addItems(items);
    return c;
}
void choose(QComboBox *c, const QString &text) {
    int n = c->findText(text);
    if (n < 0) {
        c->addItem(text);
        n = c->count() - 1;
    }
    c->setCurrentIndex(n);
}

bool parseTraceNumber(const QString &token, quint32 *out) {
    const QString t = token.trimmed();
    static const QRegularExpression decimal(QStringLiteral("^[0-9]{1,10}$"));
    static const QRegularExpression hex(QStringLiteral("^0[xX][0-9A-Fa-f]{1,8}$"));
    bool ok = false;
    quint64 n = 0;
    if (decimal.match(t).hasMatch())
        n = t.toULongLong(&ok, 10);
    else if (hex.match(t).hasMatch())
        n = t.mid(2).toULongLong(&ok, 16);
    if (!ok || n > 0x1fffffffU)
        return false;
    *out = quint32(n);
    return true;
}
struct TracePredicate {
    QString channel, direction, idText, error;
    int frame = 0, format = 0, idMode = 0;
    QVector<QPair<quint32, quint32>> ids;
    QVector<int> payload; // -1 = whole-byte wildcard
    bool set(QString ch, QString dir, int f, int fmt, int mode, const QString &id, const QString &hex) {
        channel = std::move(ch);
        direction = std::move(dir);
        frame = f;
        format = fmt;
        idMode = mode;
        idText = id.trimmed();
        error.clear();
        ids.clear();
        payload.clear();
        if (f < 0 || f > 2 || fmt < 0 || fmt > 2 || mode < 0 || mode > 1) {
            error = QStringLiteral("筛选类型无效");
            return false;
        }
        if (idMode == 0 && !idText.isEmpty()) {
            auto tokens = idText.split(',');
            if (tokens.size() > 64) {
                error = QStringLiteral("ID 条目最多 64 项");
                return false;
            }
            for (const QString &token : tokens) {
                auto parts = token.split('-');
                quint32 lo = 0, hi = 0;
                if (parts.size() > 2 || !parseTraceNumber(parts[0], &lo) ||
                    (parts.size() == 2 && !parseTraceNumber(parts[1], &hi))) {
                    error = QStringLiteral("ID 格式错误：用 0x100、256 或 0x100-0x1FF，逗号分隔");
                    return false;
                }
                if (parts.size() == 1)
                    hi = lo;
                if (lo > hi) {
                    error = QStringLiteral("ID 范围起点不可大于终点");
                    return false;
                }
                ids.append(qMakePair(lo, hi));
            }
        } else if (idMode == 1 && !idText.isEmpty()) {
            static const QRegularExpression legacy(QStringLiteral("^(0[xX])?[0-9A-Fa-f]+$"));
            if (!legacy.match(idText).hasMatch()) {
                error = QStringLiteral("旧版子串模式只接受十六进制字符");
                return false;
            }
        }
        const QString h = hex.trimmed();
        if (!h.isEmpty()) {
            static const QRegularExpression token(QStringLiteral(R"(^(?:[0-9A-Fa-f]{2}|\?\?)$)"));
            static const QRegularExpression contiguous(QStringLiteral(R"(^(?:[0-9A-Fa-f]{2}|\?\?)+$)"));
            QStringList parts =
                h.split(QRegularExpression(QStringLiteral(R"([\s,:-]+)")), Qt::SkipEmptyParts);
            if (parts.size() == 1 && contiguous.match(parts[0]).hasMatch()) {
                QString v = parts[0];
                parts.clear();
                for (int i = 0; i < v.size(); i += 2)
                    parts.append(v.mid(i, 2));
            }
            if (parts.isEmpty() || parts.size() > 64) {
                error = QStringLiteral("HEX 需 1–64 个双位字节；?? 为单字节通配");
                return false;
            }
            for (const QString &p : parts) {
                if (!token.match(p).hasMatch()) {
                    error = QStringLiteral("HEX 格式错误：例 12 ?? 34（双位字节）");
                    return false;
                }
                payload.append(p == QStringLiteral("??") ? -1 : p.toInt(nullptr, 16));
            }
        }
        return true;
    }
    bool matches(const RawEvent &e) const {
        if (!error.isEmpty() || e.serial)
            return false;
        if (channel != QStringLiteral("全部") && channel != e.channel)
            return false;
        if (direction != QStringLiteral("全部") && direction != rd::direction(e))
            return false;
        if (frame && ((frame == 2) != e.can.fd))
            return false;
        if (format && ((format == 2) != e.can.extended))
            return false;
        if (idMode == 1 && !idText.isEmpty() && !formatId(e.can.id).contains(idText, Qt::CaseInsensitive))
            return false;
        if (idMode == 0 && !ids.isEmpty()) {
            bool hit = false;
            for (auto r : ids)
                if (e.can.id >= r.first && e.can.id <= r.second) {
                    hit = true;
                    break;
                }
            if (!hit)
                return false;
        }
        if (!payload.isEmpty()) {
            auto b = e.can.data;
            for (int off = 0; off + payload.size() <= b.size(); ++off) {
                bool hit = true;
                for (int j = 0; j < payload.size(); ++j)
                    if (payload[j] >= 0 && quint8(b[off + j]) != payload[j]) {
                        hit = false;
                        break;
                    }
                if (hit)
                    return true;
            }
            return false;
        }
        return true;
    }
};
QVector<int> visibleTraceColumns(const QTableView *table) {
    QVector<int> cols;
    const auto *header = table->horizontalHeader();
    for (int v = 0; v < header->count(); ++v) {
        const int c = header->logicalIndex(v);
        if (c >= 0 && !table->isColumnHidden(c)) cols.append(c);
    }
    return cols;
}
QString clipboardCell(QString s) {
    // TSV has no universal quoting convention. Keep each untrusted DBC/source
    // label within a single cell and neutralize spreadsheet formula prefixes.
    for (const QChar ch : {QChar('\r'), QChar('\n'), QChar('\t')}) s.replace(ch, QLatin1Char(' '));
    const auto t = s.trimmed();
    if (!t.isEmpty() && QStringLiteral("=+-@").contains(t.at(0))) s.prepend(QLatin1Char(0x27));
    return s;
}
QByteArray csvText(QString s) {
    const QString t = s.trimmed();
    if (!t.isEmpty() && QStringLiteral("=+-@").contains(t.at(0)))
        s.prepend(QLatin1Char(0x27));
    else if (!s.isEmpty() && (s.at(0) == '\t' || s.at(0) == '\r' || s.at(0) == '\n'))
        s.prepend(QLatin1Char(0x27));
    s.replace(QStringLiteral("\""), QStringLiteral("\"\""));
    return QByteArray("\"") + s.toUtf8() + QByteArray("\"");
}
// The six default columns preceding DATA HEX use 440 logical pixels,
// leaving a complete classic payload in a 665 px pane at the 11 pt setting.
constexpr int TraceWidths[] = {96, 62, 54,  92, 82, 48, 45, 54, 284, 61, 88,
                               140, 88, 140, 85, 100, 92, 92, 92, 118, 75, 132};
bool essentialColumn(int c) {
    return c == 0 || c == 1 || c == 10 || c == 11;
}

} // namespace

// A second header band follows logical columns, even after a user reorders
// sections. The fields are the actual filter editors, shared with compact mode.
class TraceHeader final : public QHeaderView {
  public:
    explicit TraceHeader(QTableView *table) : QHeaderView(Qt::Horizontal, table) {
        connect(this, &QHeaderView::sectionMoved, this, &TraceHeader::alignFields);
        connect(this, &QHeaderView::sectionResized, this, &TraceHeader::alignFields);
        connect(this, &QHeaderView::geometriesChanged, this, &TraceHeader::alignFields);
        connect(table->horizontalScrollBar(), &QScrollBar::valueChanged, this, &TraceHeader::alignFields);
    }
    void setBand(QWidget *band, const QMap<int, QWidget *> &fields) {
        band_ = band;
        fields_ = fields;
        band_->setParent(viewport());
    }
    void showFilters(bool enabled) {
        if (enabled) {
            for (auto *field : std::as_const(fields_)) {
                field->setParent(band_);
                field->setMinimumWidth(0);
                field->setMaximumWidth(QWIDGETSIZE_MAX);
                field->show();
            }
        }
        band_->setVisible(enabled);
        alignFields();
        emit geometriesChanged();
        updateGeometry();
        viewport()->update();
    }
    int bandHeight() const {
        return band_ && !band_->isHidden() ? fontMetrics().height() + 10 : 0;
    }
    QSize sizeHint() const override {
        return QHeaderView::sizeHint() + QSize(0, bandHeight());
    }
    void alignFields() {
        if (!band_ || band_->isHidden()) return;
        const int height = bandHeight();
        band_->setGeometry(0, viewport()->height()-height, viewport()->width(), height);
        for (auto it = fields_.cbegin(); it != fields_.cend(); ++it) {
            const int col = it.key();
            auto *field = it.value();
            const int w = sectionSize(col);
            if (w <= 2) {
                field->hide();
                continue;
            }
            // The channel picker can also be suppressed by the outer binding header.
            if (col != 1 && field->isHidden()) field->show();
            field->setGeometry(sectionViewportPosition(col)+1, 1, w-2, height-2);
        }
    }
  protected:
    void resizeEvent(QResizeEvent *event) override {
        QHeaderView::resizeEvent(event);
        alignFields();
    }
    void paintSection(QPainter *p, const QRect &rect, int column) const override {
        QHeaderView::paintSection(p, rect.adjusted(0,0,0,-bandHeight()), column);
    }
  private:
    QWidget *band_ = nullptr;
    QMap<int, QWidget *> fields_;
};

class TraceModel : public QAbstractTableModel {
  public:
    enum {
        SeqRole = Qt::UserRole + 1,
        SortRole,
        ChannelRole,
        DirectionRole,
        IdRole,
        HexRole,
        ChangedMaskRole,
        ComparedRole,
        LengthChangedRole,
        ChangeRole,
        GapRole,
        MessageNameRole
    };
    struct Row {
        RawEvent event;
        quint64 count = 1;
        qint64 period = -1;
        quint64 mask = 0;
        bool compared = false, lengthChanged = false, frameValid = false;
        quint64 segment = 0;
        QString gap;
    };
    // Keep source and channel separate, including when either contains delimiters.
    // BRS and ESI describe the latest frame and do not split an ID group.
    struct GroupKey {
        QString source, channel;
        quint32 id;
        bool extended, fd, tx;
        bool operator==(const GroupKey &other) const noexcept {
            return id == other.id && extended == other.extended && fd == other.fd && tx == other.tx &&
                   channel == other.channel && source == other.source;
        }
        friend size_t qHash(const GroupKey &k, size_t seed = 0) noexcept {
            return qHashMulti(seed, k.source, k.channel, k.id, k.extended, k.fd, k.tx);
        }
    };
    struct Group {
        Row latest;
        quint64 count = 0, intervalCount = 0;
        QMap<qint64, int> intervals;
        long double sum = 0;
    };
    struct Progress {
        quint64 epoch = 0, last = 0, segment = 0;
        qint64 time = -1;
        bool known = false;
    };
    explicit TraceModel(QObject *p, EventHub *hub) : QAbstractTableModel(p), timeHub_(hub) {}
    bool externalTime() const {
        return timeHub_ && timeHub_->replayCanMode() == "imported-asc";
    }
    QString displayTime(qint64 ns) const {
        return externalTime() ? QString::number(ns / 1000000000LL) + '.' +
            QString::number(ns % 1000000000LL).rightJustified(9, '0') : elapsed(ns);
    }
    QPointer<EventHub> timeHub_;
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : visibleRows().size();
    }
    int columnCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : 22;
    }
    QVariant headerData(int s, Qt::Orientation o, int role) const override {
        if (o != Qt::Horizontal)
            return {};
        // The wide payload section is often only partly on screen. Centering the
        // title would show real bytes under a blank heading in a narrow tile.
        if (s == 8 && role == Qt::TextAlignmentRole)
            return int(Qt::AlignLeft | Qt::AlignVCenter);
        if (role == Qt::ToolTipRole && s == 21)
            return QStringLiteral(
                "当前通道 DBC 映射的报文名称；标准/扩展 ID 独立。仅视图元数据，不改变原始帧。");
        if (role == Qt::DisplayRole && observation::historical(timeHub_)) {
            if (s == 0)
                return externalTime() ? QStringLiteral("ASC 时间(s)") : QStringLiteral("原档时间(s)");
            if (s == 15)
                return externalTime() ? QStringLiteral("ASC Δt ms") : QStringLiteral("原档 Δt ms");
        }
        if (aggregate_ && s == 3 && (role == Qt::ToolTipRole || role == Qt::AccessibleDescriptionRole))
            return QStringLiteral("固定 ID 按来源、通道、CAN ID、IDE、FD、方向独立汇总；"
                                  "同一数值不代表重复。完整来源见该行提示或来源列。");
        if (role == Qt::ToolTipRole && s == 4)
            return QStringLiteral("Classic/FD 与 STD/EXT 独立分组；固定 ID 不混合同数值的不同格式。");
        if (role == Qt::ToolTipRole && s == 5)
            return QStringLiteral("BRS 是 FD 标志；Classic 中不适用。固定 ID "
                                  "为该组最近代表帧的标志，而非整组所有帧；ESI 原始声明状态见行提示。");
        if (role == Qt::ToolTipRole && s == 6)
            return frame_evidence::dlcDescription() + QStringLiteral(" 固定 ID 为最近代表帧的代码。");
        if (role == Qt::ToolTipRole && s == 7)
            return QStringLiteral("实际保留的载荷字节数（非 DLC 代码）；固定 ID 为最近代表帧。");
        if (role == Qt::ToolTipRole && s == 2)
            return observation::directionDetail(timeHub_);
        if (role == Qt::ToolTipRole && (s == 11 || s == 12 || s == 14)) {
            const auto detail = observation::sourceDetail(timeHub_);
            if (!detail.isEmpty())
                return detail;
        }
        if (role == Qt::ToolTipRole && (s == 0 || s == 13 || s >= 15)) {
            if (s == 13)
                return QStringLiteral("原始设备时标；未提供显示 —。不代表主机时钟或同步。");
            if (s == 0)
                return observation::timeDetail(timeHub_);
            return observation::timeLabel(timeHub_) +
                   QStringLiteral("观测间隔；非设备时钟或总线负载。"
                                  "仅同源、同 epoch、源序号连续的有效帧。"
                                  "汇总统计为保留窗口内结束的有效间隔，前一帧可能刚被滚动裁剪。"
                                  "抖动 = 最大 − 最小（峰峰值），至少两个间隔。");
        }
        if (role != Qt::DisplayRole)
            return {};
        static const QStringList labels = {
            QStringLiteral("PC 时间(s)"), QStringLiteral("通道"),         QStringLiteral("方向"),
            QStringLiteral("CAN ID"),     QStringLiteral("格式"),         QStringLiteral("BRS"),
            QStringLiteral("DLC"),        QStringLiteral("长度 B"),       QStringLiteral("DATA HEX"),
            QStringLiteral("次数"),       QStringLiteral("事件序号"),     QStringLiteral("来源"),
            QStringLiteral("源序号"),     QStringLiteral("设备时间(ns)"), QStringLiteral("Epoch"),
            QStringLiteral("PC Δt ms"),   QStringLiteral("最小 ms"),      QStringLiteral("最大 ms"),
            QStringLiteral("均值 ms"),    QStringLiteral("抖动 p-p ms"),  QStringLiteral("间隔数"),
            QStringLiteral("报文 / Name")};
        return s >= 0 && s < labels.size() ? QVariant(labels[s]) : QVariant();
    }
    QVariant data(const QModelIndex &idx, int role = Qt::DisplayRole) const override {
        if (!idx.isValid() || idx.row() >= visibleRows().size())
            return {};
        const Row &r = visibleRows().at(idx.row());
        const RawEvent &e = r.event;
        const int c = idx.column();
        // A compact aggregate can put the source column outside the viewport
        // (or the operator may hide it). Keep display, sort, copy and CSV roles
        // untouched; expose the complete representative identity to assistive
        // technology only when it asks for the CAN ID cell.
        if (aggregate_ && c == 3 && (role == Qt::AccessibleTextRole || role == Qt::AccessibleDescriptionRole)) {
            const auto identity = QStringLiteral("CAN ID %1 · 来源 %2 · 通道 %3 · %4 / %5 · 方向 %6")
                .arg(frameId(e.can.id),
                     e.sourceKey.isEmpty() ? QStringLiteral("未知") : e.sourceKey,
                     e.channel.isEmpty() ? QStringLiteral("未知") : e.channel,
                     e.can.extended ? QStringLiteral("EXT") : QStringLiteral("STD"),
                     e.can.fd ? QStringLiteral("FD") : QStringLiteral("Classic CAN"),
                     direction(e));
            return role == Qt::AccessibleTextRole
                ? identity
                : identity + QStringLiteral("。固定 ID 汇总的最近代表帧；按来源独立汇总，同一数值不代表重复。");
        }
        if (role == MessageNameRole)
            return messageName(e);
        if (role == SeqRole)
            return QVariant::fromValue(e.seq);
        if (role == ChannelRole)
            return e.channel;
        if (role == DirectionRole)
            return direction(e);
        if (role == IdRole)
            return frameId(e.can.id);
        if (role == HexRole)
            return QString::fromLatin1(e.can.data.toHex().toUpper());
        if (role == ChangedMaskRole)
            return QVariant::fromValue(r.mask);
        if (role == ComparedRole)
            return r.compared;
        if (role == LengthChangedRole)
            return r.lengthChanged;
        if (role == ChangeRole)
            return r.compared && (r.mask || r.lengthChanged);
        if (role == GapRole)
            return r.gap;
        if (role == Qt::FontRole) {
            if (c == 0 || c == 3 || c == 8 || (c >= 10 && c <= 20))
                return traceFixedFont();
            return {};
        }
        if (role == Qt::ForegroundRole) {
            if (c == 3)
                return QBrush(theme::color(theme::Tone::Primary));
            if (c == 2 && e.tx)
                return QBrush(theme::color(theme::Tone::Warning));
            if (c == 15 && r.period < 0)
                return QBrush(theme::color(theme::Tone::Muted));
            if (c == 21 && !messageName(e).isEmpty())
                return QBrush(theme::tokens().teal);
            return {};
        }
        if (role == Qt::BackgroundRole && c == 7 && r.lengthChanged)
            return QBrush(softWarning());
        if (role == Qt::TextAlignmentRole &&
            (c == 2 || c == 5 || c == 6 || c == 7 || c == 9 || (c >= 15 && c <= 20)))
            return int(Qt::AlignCenter);
        if (role == Qt::ToolTipRole) {
            QString text =
                QStringLiteral("原始事件 #%1 / 来源 %2 / 源序号 %3 / epoch %4\n%5：%6 ns\n设备时间：%7\n%8")
                    // Substitute once: a valid literal source like A%1
                    // must never become a placeholder for a later field.
                    .arg(QString::number(e.seq), e.sourceKey, QString::number(e.sourceSeq),
                         QString::number(e.epoch), observation::timeLabel(timeHub_),
                         QString::number(e.monoNs),
                         e.deviceTimestampNs >= 0 ? QString::number(e.deviceTimestampNs)
                                                  : QStringLiteral("未知"),
                         hexText(e.can.data));
            if (observation::historical(timeHub_)) {
                text += QStringLiteral("\n%1 · %2\n%3")
                            .arg(observation::direction(timeHub_, e.tx),
                                 observation::directionDetail(timeHub_), observation::timeDetail(timeHub_));
                const auto detail = observation::sourceDetail(timeHub_);
                if (!detail.isEmpty())
                    text += QStringLiteral("\n") + detail;
                if (externalTime())
                    text += QStringLiteral("\n") + e.note;
            }
            if (e.can.fd)
                text += QStringLiteral("\nCAN FD: BRS=%1 / ESI=%2")
                            .arg(e.can.brs ? 1 : 0)
                            .arg(frame_evidence::esi(timeHub_, e.can, e.archivedEsiDeclared)) +
                        QStringLiteral("\n") +
                        frame_evidence::flagsDetail(timeHub_, e.can, e.archivedEsiDeclared);
            else
                text += QStringLiteral("\nClassic CAN · BRS/ESI 不适用。");
            text += QStringLiteral("\n%1 B · DLC 代码 %2（由长度换算）")
                        .arg(e.can.data.size())
                        .arg(dlcForLen(e.can.data.size()));
            if (aggregate_)
                text += QStringLiteral("\n当前为固定 ID 汇总的最近代表帧；标志不是整组全部帧的状态。");
            if (aggregate_ && c == 3)
                text += QStringLiteral("\n固定 ID 按来源、通道、CAN ID、IDE、FD、方向独立汇总；"
                                       "同一数值不代表重复。完整来源见上方及来源列。");
            if (r.compared) {
                text += QStringLiteral("\n已知前序帧的 payload 变化位置：");
                QStringList changed;
                for (int i = 0; i < 64; ++i)
                    if (r.mask & (quint64(1) << i))
                        changed << QString::number(i);
                text += changed.isEmpty() ? QStringLiteral("无") : changed.join(", ");
                if (r.lengthChanged)
                    text += QStringLiteral("（长度变化；移除字节不再绘制）");
            } else
                text += QStringLiteral("\n不比较：%1")
                            .arg(r.gap.isEmpty() ? QStringLiteral("无已知连续前序帧") : r.gap);
            if (r.period >= 0)
                text += (QStringLiteral("\n%1 间隔 %2 ms").arg(observation::timeLabel(timeHub_)))
                            .arg(QString::number(double(r.period) / 1e6, 'f', 3));
            if (c >= 15 && c <= 20)
                text += QStringLiteral("\n事件时标间隔并非设备定时或总线负载；汇总抖动为峰峰值。");
            if (!messageName(e).isEmpty())
                text += QStringLiteral("\n当前 DBC 名称：%1").arg(messageName(e));
            return text;
        }
        auto numericPeriod = [&]() -> QVariant {
            if (c == 15)
                return r.period >= 0 ? QVariant(double(r.period) / 1e6) : QVariant();
            if (!aggregate_)
                return {};
            auto it = stats_.constFind(key(e));
            if (it == stats_.cend() || !it->intervalCount || it->intervals.isEmpty())
                return c == 20 ? QVariant::fromValue(quint64(0)) : QVariant();
            const auto &g = it.value();
            switch (c) {
            case 16:
                return double(g.intervals.firstKey()) / 1e6;
            case 17:
                return double(g.intervals.lastKey()) / 1e6;
            case 18:
                return double(g.sum / g.intervalCount / 1e6L);
            case 19:
                return g.intervalCount >= 2
                           ? QVariant(double(g.intervals.lastKey() - g.intervals.firstKey()) / 1e6)
                           : QVariant();
            case 20:
                return QVariant::fromValue(g.intervalCount);
            default:
                return {};
            }
        };
        if (role == SortRole) {
            switch (c) {
            case 0:
                return e.monoNs;
            case 3:
                return e.can.id;
            case 6:
                return dlcForLen(e.can.data.size());
            case 7:
                return e.can.data.size();
            case 9:
                return QVariant::fromValue(r.count);
            case 10:
                return QVariant::fromValue(e.seq);
            case 12:
                return QVariant::fromValue(e.sourceSeq);
            case 13:
                return e.deviceTimestampNs;
            case 14:
                return QVariant::fromValue(e.epoch);
            default:
                if (c >= 15 && c <= 20)
                    return numericPeriod();
                return data(idx, Qt::DisplayRole);
            }
        }
        if (role != Qt::DisplayRole)
            return {};
        if (c >= 15 && c <= 20) {
            const QVariant v = numericPeriod();
            if (!v.isValid())
                return QStringLiteral("—");
            return c == 20 ? QVariant(v.toULongLong()) : QVariant(QString::number(v.toDouble(), 'f', 3));
        }
        switch (c) {
        case 0:
            return displayTime(e.monoNs);
        case 1:
            return channelOf(e);
        case 2:
            return direction(e);
        case 3:
            return frameId(e.can.id);
        case 4:
            return QStringLiteral("%1 / %2").arg(e.can.fd ? "FD" : "CAN", e.can.extended ? "EXT" : "STD");
        case 5:
            return e.can.fd ? (e.can.brs ? QStringLiteral("ON") : QStringLiteral("OFF"))
                            : QStringLiteral("—");
        case 6: {
            int d = dlcForLen(e.can.data.size());
            return d < 0 ? QVariant(QStringLiteral("—")) : QVariant(d);
        }
        case 7:
            return e.can.data.size();
        case 8:
            return hexText(e.can.data);
        case 9:
            return QVariant::fromValue(r.count);
        case 10:
            return QVariant::fromValue(e.seq);
        case 11:
            return e.sourceKey.isEmpty() ? QStringLiteral("—") : e.sourceKey;
        case 12:
            return e.sourceSeq ? QVariant::fromValue(e.sourceSeq) : QVariant(QStringLiteral("—"));
        case 13:
            return e.deviceTimestampNs >= 0 ? QVariant(e.deviceTimestampNs) : QVariant(QStringLiteral("—"));
        case 14:
            return QVariant::fromValue(e.epoch);
        case 21: {
            const auto n = messageName(e);
            return n.isEmpty() ? QStringLiteral("—") : n;
        }
        default:
            return {};
        }
    }
    void clear() {
        beginResetModel();
        resetStorage();
        endResetModel();
    }
    void replace(const QVector<RawEvent> &source) {
        beginResetModel();
        resetStorage();
        for (const auto &e : source) {
            Row row;
            if (!analyze(e, &row))
                continue;
            raw_.append(std::move(row));
        }
        trimReset();
        rebuildGroups();
        endResetModel();
    }
    void aggregate(bool on) {
        if (on == aggregate_)
            return;
        beginResetModel();
        aggregate_ = on;
        rebuildGroups();
        endResetModel();
    }
    bool append(const QVector<RawEvent> &batch) {
        QVector<Row> added;
        QSet<GroupKey> touched; // Only the fixed-ID view emits group-row notifications.
        for (const auto &e : batch) {
            Row row;
            if (!analyze(e, &row))
                continue;
            added.append(std::move(row));
            if (aggregate_)
                touched.insert(key(e));
        }
        if (added.isEmpty())
            return false;
        int excess = std::max(0, int(raw_.size() + added.size()) - TraceLimit);
        int dropOld = std::min(excess, int(raw_.size()));
        int dropNew = excess - dropOld;
        rolled_ += quint64(excess);
        for (int i = 0; i < dropOld; ++i) {
            if (aggregate_)
                touched.insert(key(raw_[i].event));
            removeStat(raw_[i]);
        }
        for (int i = 0; i < dropNew; ++i) {
            if (aggregate_)
                touched.insert(key(added[i].event));
            removeStat(added[i]);
        }
        if (aggregate_) {
            // Groups normally update in place; large replacement batches reset
            // model once rather than triggering thousands of proxy updates.
            if (dropOld)
                raw_.erase(raw_.begin(), raw_.begin() + dropOld);
            if (dropNew)
                added.erase(added.begin(), added.begin() + dropNew);
            raw_.append(std::move(added));
            if (touched.size() > 512) {
                beginResetModel();
                rebuildGroups();
                endResetModel();
                return true;
            }
            QVector<int> gone, changed;
            for (const auto &k : touched) {
                const int r = groupIndex_.value(k, -1);
                if (r >= 0 && !stats_.contains(k))
                    gone.append(r);
            }
            if (gone.size() > 48) {
                beginResetModel();
                rebuildGroups();
                endResetModel();
                return true;
            }
            std::sort(gone.begin(), gone.end(), std::greater<int>());
            for (int r : gone) {
                beginRemoveRows({}, r, r);
                groups_.removeAt(r);
                endRemoveRows();
            }
            if (!gone.isEmpty())
                reindexGroups();
            QVector<Row> fresh;
            for (const auto &k : touched) {
                auto it = stats_.constFind(k);
                if (it == stats_.cend())
                    continue;
                Row row = it->latest;
                row.count = it->count;
                const int r = groupIndex_.value(k, -1);
                if (r >= 0) {
                    groups_[r] = std::move(row);
                    changed.append(r);
                } else
                    fresh.append(std::move(row));
            }
            if (!fresh.isEmpty()) {
                const int first = groups_.size();
                beginInsertRows({}, first, first + fresh.size() - 1);
                for (const auto &r : fresh) {
                    groupIndex_.insert(key(r.event), groups_.size());
                    groups_.append(r);
                }
                endInsertRows();
            }
            std::sort(changed.begin(), changed.end());
            for (int i = 0; i < changed.size();) {
                int a = changed[i], b = a;
                ++i;
                while (i < changed.size() && changed[i] == b + 1)
                    b = changed[i++];
                emit dataChanged(index(a, 0), index(b, columnCount() - 1));
            }
            return true;
        }
        if (dropOld) {
            beginRemoveRows({}, 0, dropOld - 1);
            raw_.erase(raw_.begin(), raw_.begin() + dropOld);
            endRemoveRows();
        }
        if (dropNew)
            added.erase(added.begin(), added.begin() + dropNew);
        if (!added.isEmpty()) {
            const int first = raw_.size();
            beginInsertRows({}, first, first + added.size() - 1);
            raw_.append(std::move(added));
            endInsertRows();
        }
        return true;
    }
    QString messageName(const RawEvent &e) const {
        auto it = dbcNames_.constFind(e.channel);
        if (it == dbcNames_.cend())
            return {};
        const quint64 k = quint64(e.can.id) | (e.can.extended ? 0x80000000ULL : 0ULL);
        return it.value().value(k);
    }
    bool hasNames() const {
        return !dbcNames_.isEmpty();
    }
    void setDbcNames(const QString &channel, const QHash<quint64, QString> &names) {
        if (channel.isEmpty() || channel.size() > 128)
            return;
        QHash<quint64, QString> safe;
        if (names.size() <= 8192) {
            for (auto it = names.cbegin(); it != names.cend(); ++it) {
                const quint64 k = it.key();
                const bool ext = (k & 0x80000000ULL) != 0;
                const quint64 id = k & 0x1fffffffULL;
                if (k != (id | (ext ? 0x80000000ULL : 0ULL)) || (!ext && id > 0x7ff) ||
                    it.value().trimmed().isEmpty())
                    continue;
                safe.insert(k, it.value().left(256));
            }
        }
        if (dbcNames_.value(channel) == safe)
            return;
        if (safe.isEmpty())
            dbcNames_.remove(channel);
        else {
            if (!dbcNames_.contains(channel) && dbcNames_.size() >= 128)
                return;
            dbcNames_.insert(channel, std::move(safe));
        }
        // Remapping is rare; one broad column notification avoids thousands
        // of proxy updates when multiple channel rows alternate.
        const auto &rows = visibleRows();
        int first = -1, last = -1;
        for (int i = 0; i < rows.size(); ++i)
            if (rows[i].event.channel == channel) {
                if (first < 0)
                    first = i;
                last = i;
            }
        if (first >= 0)
            emit dataChanged(index(first, 21), index(last, 21));
    }
    // append/analyze accepts only strictly increasing raw sequences.
    // The shared cursor can be revalidated on every batch without scanning
    // all retained events (or treating a newer aggregate representative as
    // the original event).
    int rawIndexFor(quint64 seq) const {
        auto it = std::lower_bound(raw_.cbegin(), raw_.cend(), seq,
                                   [](const Row &r, quint64 n) { return r.event.seq < n; });
        return it != raw_.cend() && it->event.seq == seq ? int(it - raw_.cbegin()) : -1;
    }
    bool rawEvent(quint64 seq, RawEvent *out, bool *changed = nullptr) const {
        const int row = rawIndexFor(seq);
        if (row < 0)
            return false;
        const auto &r = raw_.at(row);
        if (out)
            *out = r.event;
        if (changed)
            *changed = r.compared && (r.mask || r.lengthChanged);
        return true;
    }
    bool containsRaw(quint64 seq) const {
        return rawIndexFor(seq) >= 0;
    }
    int indexFor(quint64 seq) const {
        const int raw = rawIndexFor(seq);
        if (raw < 0 || !aggregate_)
            return raw;
        const int group = groupIndex_.value(key(raw_.at(raw).event), -1);
        return group >= 0 && groups_.at(group).event.seq == seq ? group : -1;
    }
    const RawEvent &eventAt(int row) const {
        return visibleRows().at(row).event;
    }
    bool changedAt(int row) const {
        const auto &r = visibleRows().at(row);
        return r.compared && (r.mask || r.lengthChanged);
    }
    int txCount() const { return txCount_; }
    int rawCount() const {
        return raw_.size();
    }
    quint64 rolled() const {
        return rolled_;
    }

  private:
    QVector<Row> raw_, groups_;
    QHash<GroupKey, int> groupIndex_;
    QHash<GroupKey, Group> stats_;
    QHash<QString, Progress> progress_;
    QHash<QString, QHash<quint64, QString>> dbcNames_;
    bool aggregate_ = false;
    quint64 rolled_ = 0, highestSeq_ = 0, nextSegment_ = 0;
    int txCount_ = 0;
    const QVector<Row> &visibleRows() const {
        return aggregate_ ? groups_ : raw_;
    }
    static GroupKey key(const RawEvent &e) {
        return {e.sourceKey, e.channel, e.can.id, e.can.extended, e.can.fd, e.tx};
    }
    void resetStorage() {
        raw_.clear();
        groups_.clear();
        groupIndex_.clear();
        stats_.clear();
        progress_.clear();
        rolled_ = highestSeq_ = nextSegment_ = 0;
        txCount_ = 0;
    }
    quint64 observe(const RawEvent &e, QString &gap) {
        if (e.sourceKey.isEmpty()) {
            gap = QStringLiteral("来源未知");
            return 0;
        }
        if (progress_.size() >= 256 && !progress_.contains(e.sourceKey))
            progress_.erase(progress_.begin());
        auto &p = progress_[e.sourceKey];
        if (!e.sourceSeq || e.monoNs < 0) {
            p.known = false;
            gap = QStringLiteral("源序号/事件时标未知");
            return 0;
        }
        if (!p.known) {
            gap = QStringLiteral("新来源或旧来源进度未知");
            p.segment = ++nextSegment_;
        } else if (p.epoch != e.epoch) {
            gap = QStringLiteral("epoch 变更");
            p.segment = ++nextSegment_;
        } else if (e.sourceSeq != p.last + 1 || p.last == std::numeric_limits<quint64>::max()) {
            gap = QStringLiteral("来源事件序号断点（不等于该 ID 丢帧）");
            p.segment = ++nextSegment_;
        } else if (e.monoNs < p.time) {
            gap = QStringLiteral("事件时标回退");
            p.segment = ++nextSegment_;
        }
        p.known = true;
        p.epoch = e.epoch;
        p.last = e.sourceSeq;
        p.time = e.monoNs;
        return p.segment;
    }
    bool analyze(const RawEvent &e, Row *out) {
        if (!e.seq || e.seq <= highestSeq_)
            return false;
        highestSeq_ = e.seq;
        QString gap;
        const quint64 segment = observe(e, gap); // Observe every source event regardless of CAN ID.
        if (e.serial)
            return false;
        Row r;
        r.event = e;
        r.segment = segment;
        r.frameValid = validateCan(e.can);
        auto &group = stats_[key(e)];
        if (!r.frameValid)
            r.gap = QStringLiteral("无效 CAN 帧");
        else if (!segment)
            r.gap = gap;
        else if (!group.count)
            r.gap = QStringLiteral("首个保留同类帧");
        else {
            const Row &previous = group.latest;
            if (previous.segment != segment)
                r.gap = gap.isEmpty() ? QStringLiteral("来源连续性已断开（其他 ID 亦可见断点）") : gap;
            else if (!previous.frameValid || e.monoNs < previous.event.monoNs)
                r.gap = QStringLiteral("前序帧无效或事件时标回退");
            else {
                r.compared = true;
                r.period = e.monoNs - previous.event.monoNs;
                const auto &a = previous.event.can.data;
                const auto &b = e.can.data;
                r.lengthChanged = a.size() != b.size();
                for (int i = 0; i < std::min(64, int(std::max(a.size(), b.size()))); ++i)
                    if (i >= a.size() || i >= b.size() || a[i] != b[i])
                        r.mask |= quint64(1) << i;
            }
        }
        addStat(group, r);
        *out = std::move(r);
        return true;
    }
    void addStat(Group &g, const Row &r) {
        txCount_ += int(r.event.tx);
        ++g.count;
        g.latest = r;
        if (r.period >= 0) {
            ++g.intervalCount;
            ++g.intervals[r.period];
            g.sum += r.period;
        }
    }
    void removeStat(const Row &r) {
        txCount_ -= int(r.event.tx);
        auto it = stats_.find(key(r.event));
        if (it == stats_.end())
            return;
        auto &g = it.value();
        if (r.period >= 0) {
            auto p = g.intervals.find(r.period);
            if (p != g.intervals.end()) {
                if (--p.value() == 0)
                    g.intervals.erase(p);
                --g.intervalCount;
                g.sum -= r.period;
            }
        }
        if (--g.count == 0)
            stats_.erase(it);
    }
    void trimReset() {
        if (raw_.size() <= TraceLimit)
            return;
        const int excess = raw_.size() - TraceLimit;
        rolled_ += excess;
        for (int i = 0; i < excess; ++i)
            removeStat(raw_[i]);
        raw_.erase(raw_.begin(), raw_.begin() + excess);
        // A replay snapshot can exceed the display limit. Release its unused
        // prefix capacity once on reset, never on the steady-state append path.
        raw_.squeeze();
    }
    void reindexGroups() {
        groupIndex_.clear();
        for (int i = 0; i < groups_.size(); ++i)
            groupIndex_.insert(key(groups_[i].event), i);
    }
    void rebuildGroups() {
        groups_.clear();
        groupIndex_.clear();
        if (!aggregate_)
            return;
        for (const auto &r : raw_) {
            auto k = key(r.event);
            if (groupIndex_.contains(k))
                continue;
            auto it = stats_.constFind(k);
            if (it == stats_.cend())
                continue;
            auto latest = it->latest;
            latest.count = it->count;
            groupIndex_[k] = groups_.size();
            groups_.append(latest);
        }
    }
};
class TraceProxy : public QSortFilterProxyModel {
  public:
    explicit TraceProxy(QObject *p) : QSortFilterProxyModel(p) {
        setSortRole(TraceModel::SortRole);
        setDynamicSortFilter(true);
    }
    void filters(QString ch, QString dir, int frame, int format, int mode, const QString &id,
                 const QString &hex, bool changedOnly, const QString &name, const QString &length,
                 const QString &time) {
        timePrefix_ = time.trimmed();
        changedOnly_ = changedOnly;
        name_ = name.trimmed();
        bool ok = false;
        bytes_ = length.isEmpty() ? -1 : length.toInt(&ok);
        invalidLength_ = !length.isEmpty() && (!ok || bytes_ < 0 || bytes_ > 64);
        predicate_.set(std::move(ch), std::move(dir), frame, format, mode, id, hex);
        invalidateFilter();
    }
    void setWorkspaceGuard(std::function<bool(const RawEvent &)> guard) {
        workspaceGuard_ = std::move(guard);
        invalidateFilter();
    }
    bool acceptsEvent(const RawEvent &e, bool changed) const {
        if (invalidLength_ || (bytes_ >= 0 && e.can.data.size() != bytes_)) return false;
        if ((workspaceGuard_ && !workspaceGuard_(e)) || (changedOnly_ && !changed) || !predicate_.matches(e))
            return false;
        const auto *model = static_cast<const TraceModel *>(sourceModel());
        return (timePrefix_.isEmpty() || model->displayTime(e.monoNs).startsWith(timePrefix_)) &&
               (name_.isEmpty() || model->messageName(e).contains(name_, Qt::CaseInsensitive));
    }
    QString error() const {
        return invalidLength_ ? QStringLiteral("长度必须为 0–64 字节") : predicate_.error;
    }

  protected:
    // Do not use the changing timestamp as a tiebreaker for equal numeric IDs.
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override {
        if (a.column() != 3 || b.column() != 3) return QSortFilterProxyModel::lessThan(a, b);
        const auto *m = static_cast<const TraceModel *>(sourceModel());
        const auto &x = m->eventAt(a.row()), &y = m->eventAt(b.row());
        if (x.can.id != y.can.id) return x.can.id < y.can.id;
        if (x.channel != y.channel) return x.channel < y.channel;
        if (x.can.extended != y.can.extended) return x.can.extended < y.can.extended;
        if (x.can.fd != y.can.fd) return x.can.fd < y.can.fd;
        if (x.tx != y.tx) return x.tx < y.tx;
        return x.sourceKey < y.sourceKey;
    }
    bool filterAcceptsRow(int row, const QModelIndex &) const override {
        const auto *model = static_cast<const TraceModel *>(sourceModel());
        return acceptsEvent(model->eventAt(row), model->changedAt(row));
    }

  private:
    TracePredicate predicate_;
    QString name_, timePrefix_;
    int bytes_ = -1;
    bool invalidLength_ = false;
    std::function<bool(const RawEvent &)> workspaceGuard_;
    bool changedOnly_ = false;
};

namespace {
// This is a detail view, never a synthetic row in the capture model. Sorting,
// filtering, cache eviction and a new aggregate representative invalidate it.
class TraceView final : public QTableView {
  public:
    explicit TraceView(QWidget *parent) : QTableView(parent) {}
    TracePanel::DecodeSignals decode;
    void watchRows() {
        auto *source = model();
        connect(source, &QAbstractItemModel::modelAboutToBeReset, this, &TraceView::collapse);
        connect(source, &QAbstractItemModel::layoutAboutToBeChanged, this, &TraceView::collapse);
        const auto changing = [this](const QModelIndex &, int first, int) {
            if (expanded_.isValid() && first <= expanded_.row()) collapse();
        };
        connect(source, &QAbstractItemModel::rowsAboutToBeRemoved, this, changing);
        connect(source, &QAbstractItemModel::rowsAboutToBeInserted, this, changing);
        connect(source, &QAbstractItemModel::dataChanged, this, [this] {
            if (expanded_.isValid() && expanded_.data(TraceModel::SeqRole).toULongLong() != seq_) collapse();
        });
    }
    bool expanded(const QModelIndex &index) const {
        return expanded_.isValid() && expanded_.row() == index.row();
    }
    void collapse() {
        if (!details_ || details_->isHidden()) return;
        details_->hide();
        if (expanded_.isValid()) setRowHeight(expanded_.row(), verticalHeader()->defaultSectionSize());
        expanded_ = QModelIndex();
        seq_ = 0;
        viewport()->update();
    }
    void toggle(const QModelIndex &index, const RawEvent &event) {
        const bool close = expanded(index);
        collapse();
        if (close || !decode) return;
        const auto rows = decode(event);
        if (!details_) {
            details_ = new QTableWidget(0,5,viewport());
            details_->setObjectName("traceInlineSignals");
            details_->setHorizontalHeaderLabels({QStringLiteral("信号（当前 DBC）"),QStringLiteral("物理值"),
                QStringLiteral("单位"),QStringLiteral("原始值"),QStringLiteral("枚举")});
            // A long enum makes its section much wider than the viewport.
            // Keep these two captions readable at the visible leading edge;
            // do not resize/hide data or alter the rest of the workbench.
            for (const int col : {0, 4}) {
                auto *heading = details_->horizontalHeaderItem(col);
                heading->setData(Qt::TextAlignmentRole, int(Qt::AlignLeft | Qt::AlignVCenter));
                heading->setToolTip(heading->text());
            }
            details_->horizontalHeader()->setTextElideMode(Qt::ElideRight);
            details_->verticalHeader()->hide();
            details_->verticalHeader()->setDefaultSectionSize(verticalHeader()->defaultSectionSize());
            details_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
            details_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
            details_->horizontalHeader()->setMinimumSectionSize(64);
            details_->setSelectionBehavior(QAbstractItemView::SelectRows);
            details_->setEditTriggers(QAbstractItemView::NoEditTriggers);
            details_->setShowGrid(false);
            details_->setAlternatingRowColors(true);
            details_->viewport()->installEventFilter(this);
            details_->horizontalHeader()->installEventFilter(this);
        }
        details_->clearSpans();
        details_->setRowCount(0);
        if (rows.isEmpty()) {
            details_->insertRow(0);
            details_->setItem(0,0,new QTableWidgetItem(QStringLiteral("当前 DBC 无法解析此帧")));
            details_->setSpan(0,0,1,5);
        }
        for (const auto &cells : rows) {
            int row = details_->rowCount();
            details_->insertRow(row);
            for (int col=0; col<cells.size(); ++col) {
                auto *item = new QTableWidgetItem(cells[col]);
                item->setToolTip(cells[col]);
                details_->setItem(row,col,item);
            }
        }
        // For a short list the whole point of inline expansion is that all
        // rows fit. Never let a transient vertical bar steal horizontal
        // space and in turn cause an unnecessary horizontal bar.
        details_->setVerticalScrollBarPolicy(details_->rowCount() <= 6
                                                ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
        expanded_ = index;
        seq_ = event.seq;
        const int line = verticalHeader()->defaultSectionSize();
        const int body = details_->horizontalHeader()->sizeHint().height() + 4 +
                         qMin(6,details_->rowCount())*details_->verticalHeader()->defaultSectionSize();
        const int left = horizontalScrollBar()->value();
        setRowHeight(index.row(),line+body);
        if (isVisible()) {
            scrollTo(index, QAbstractItemView::EnsureVisible);
            horizontalScrollBar()->setValue(left);
        }
        positionDetails();
        details_->show();
        details_->raise();
        scheduleDetailFit();
        viewport()->update();
    }
  protected:
    bool event(QEvent *event) override {
        return keyboardContext(event) || QTableView::event(event);
    }
    bool viewportEvent(QEvent *event) override {
        return keyboardContext(event) || QTableView::viewportEvent(event);
    }
    bool eventFilter(QObject *watched, QEvent *event) override {
        // Only measured after Qt finishes laying out the child header,
        // scroll bars and style frame. Resizes and live font/theme changes
        // can alter any one of them without re-expanding the frame.
        if (details_ && (watched == details_->viewport() || watched == details_->horizontalHeader()) &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Show ||
             event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange))
            scheduleDetailFit();
        return QTableView::eventFilter(watched, event);
    }
    void resizeEvent(QResizeEvent *e) override {
        QTableView::resizeEvent(e);
        positionDetails();
    }
    void scrollContentsBy(int dx, int dy) override {
        QTableView::scrollContentsBy(dx,dy);
        positionDetails();
    }
  private:
    bool keyboardContext(QEvent *event) {
        if (event->type() != QEvent::ContextMenu ||
            static_cast<QContextMenuEvent *>(event)->reason() != QContextMenuEvent::Keyboard)
            return false;
        // Qt can deliver keyboard context with the pointer on another row
        // or without any row coordinate. Operate on the current row only.
        event->accept();
        auto anchor = currentIndex();
        if (!anchor.isValid()) return true;
        if (isColumnHidden(anchor.column())) {
            const auto columns = visibleTraceColumns(this);
            if (columns.isEmpty()) return true;
            anchor = model()->index(anchor.row(), columns.first());
        }
        scrollTo(anchor, QAbstractItemView::EnsureVisible);
        const auto cell = visualRect(anchor).intersected(viewport()->rect());
        // Reuse the existing row menu, with the exact selected row and the
        // same strict source/generation checks. Mouse behavior is unchanged.
        if (cell.isValid() && indexAt(cell.center()).row() == anchor.row())
            emit customContextMenuRequested(cell.center());
        return true;
    }
    void scheduleDetailFit() {
        if (detailFitPending_ || !expanded_.isValid() || !details_ || details_->isHidden()) return;
        detailFitPending_ = true;
        QTimer::singleShot(0, this, [this] {
            detailFitPending_ = false;
            if (!expanded_.isValid() || !details_ || !details_->isVisible()) return;
            // The actual nested viewport excludes headers, frame and any
            // horizontal scroll bar. Reserve at most six complete data rows.
            int body = details_->height() - details_->viewport()->height();
            for (int i = 0; i < qMin(6, details_->rowCount()); ++i)
                body += details_->rowHeight(i);
            const int row = expanded_.row();
            const int height = verticalHeader()->defaultSectionSize() + body;
            if (rowHeight(row) != height) setRowHeight(row, height);
            positionDetails();
        });
    }
    void positionDetails() {
        if (!expanded_.isValid() || !details_) return;
        const int row = expanded_.row(), line = verticalHeader()->defaultSectionSize();
        details_->setGeometry(12,rowViewportPosition(row)+line,qMax(0,viewport()->width()-12),rowHeight(row)-line);
    }
    QPersistentModelIndex expanded_;
    quint64 seq_ = 0;
    QTableWidget *details_ = nullptr;
    bool detailFitPending_ = false;
};

class TraceCellDelegate final : public QStyledItemDelegate {
  public:
    explicit TraceCellDelegate(TraceView *table) : QStyledItemDelegate(table), table_(table) {}
    void paint(QPainter *p, const QStyleOptionViewItem &source, const QModelIndex &index) const override {
        auto option = source;
        const bool expanded = table_->expanded(index);
        if (expanded) option.rect.setHeight(table_->verticalHeader()->defaultSectionSize());
        if (index.column()!=21 || !table_->decode || index.data(TraceModel::MessageNameRole).toString().isEmpty()) {
            QStyledItemDelegate::paint(p,option,index);
            return;
        }
        initStyleOption(&option,index);
        option.text.prepend(expanded ? QStringLiteral("▾  ") : QStringLiteral("▸  "));
        const auto *style = option.widget ? option.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem,&option,p,option.widget);
    }
  private:
    TraceView *table_;
};
// Keep Qt's own local selection and payload-difference colors distinct.
// A shared event is marked only in the always-present PC time column and
// only while that row still represents precisely the selected sequence.
class SharedCursorDelegate final : public QStyledItemDelegate {
  public:
    SharedCursorDelegate(const quint64 &seq, QObject *parent) : QStyledItemDelegate(parent), seq_(seq) {}
    void paint(QPainter *p, const QStyleOptionViewItem &source, const QModelIndex &index) const override {
        auto option = source;
        const auto *table = static_cast<const TraceView *>(parent());
        if (table->expanded(index)) option.rect.setHeight(table->verticalHeader()->defaultSectionSize());
        QStyledItemDelegate::paint(p, option, index);
        if (seq_ && index.data(TraceModel::SeqRole).toULongLong() == seq_) {
            p->save();
            p->fillRect(QRect(option.rect.x(), option.rect.y(), 3, option.rect.height()), theme::tokens().teal);
            p->restore();
        }
    }
  private:
    const quint64 &seq_;
};
class PayloadChangeDelegate final : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &source, const QModelIndex &idx) const override {
        auto option = source;
        const auto *table = static_cast<const TraceView *>(parent());
        if (table->expanded(idx)) option.rect.setHeight(table->verticalHeader()->defaultSectionSize());
        const quint64 mask = idx.data(TraceModel::ChangedMaskRole).toULongLong();
        if (!mask || !idx.data(TraceModel::ComparedRole).toBool()) {
            QStyledItemDelegate::paint(painter, option, idx);
            return;
        }
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, idx);
        const QString text = opt.text;
        opt.text.clear();
        const auto *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
        const QRect content =
            style->subElementRect(QStyle::SE_ItemViewItemText, &option, opt.widget).adjusted(3, 0, -3, 0);
        painter->save();
        painter->setClipRect(content);
        painter->setFont(opt.font);
        const QFontMetricsF fm(opt.font);
        const bool selected = bool(opt.state & QStyle::State_Selected);
        const QColor normal = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        const QStringList bytes = text.split(' ', Qt::SkipEmptyParts);
        qreal x = content.left(), y = content.center().y() + (fm.ascent() - fm.descent()) / 2;
        for (int i = 0; i < bytes.size() && i < 64 && x < content.right(); ++i) {
            const qreal w = fm.horizontalAdvance(bytes[i]), gap = fm.horizontalAdvance(' ');
            if (mask & (quint64(1) << i)) {
                painter->fillRect(QRectF(x - 1, y - fm.ascent(), w + 2, fm.height()), softWarning());
                painter->setPen(theme::tokens().warningText);
            } else
                painter->setPen(normal);
            painter->drawText(QPointF(x, y), bytes[i]);
            x += w + gap;
        }
        painter->restore();
    }
};
} // namespace
TracePanel::TracePanel(EventHub *hub, QWidget *parent) : QWidget(parent), hub_(hub) {
    setObjectName(QStringLiteral("tracePanel"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(5, 5, 5, 5);
    layout->setSpacing(4);
    wideFilterHost_ = new QWidget(this);
    wideFilterHost_->setObjectName(QStringLiteral("traceWideFilterRow"));
    timeFilter_ = new QLineEdit(this);
    timeFilter_->setObjectName("traceTimeFilter");
    timeFilter_->setPlaceholderText(QStringLiteral("时间 (s)"));
    timeFilter_->setToolTip(QStringLiteral("按时间列显示值的开头筛选，如 12.03"));
    timeFilter_->setAccessibleName(timeFilter_->toolTip());
    timeFilter_->setMaxLength(24);
    nameFilter_ = new QLineEdit(this);
    nameFilter_->setObjectName("traceNameFilter");
    nameFilter_->setPlaceholderText(QStringLiteral("名称"));
    nameFilter_->setAccessibleName(QStringLiteral("筛选 DBC 报文名称"));
    nameFilter_->setMaxLength(128);
    lengthFilter_ = new QLineEdit(this);
    lengthFilter_->setObjectName("traceLengthFilter");
    lengthFilter_->setPlaceholderText(QStringLiteral("长度"));
    lengthFilter_->setAccessibleName(QStringLiteral("按实际字节数筛选"));
    lengthFilter_->setToolTip(QStringLiteral("实际字节数，0–64"));
    lengthFilter_->setMaxLength(2);
    lengthFilter_->setValidator(new QIntValidator(0,64,lengthFilter_));
    channel_ = choices(this, {QStringLiteral("全部"), QStringLiteral("CAN0"), QStringLiteral("CAN1")});
    channel_->setObjectName("traceChannel");
    channel_->setAccessibleName(QStringLiteral("CAN 通道筛选"));
    channel_->setToolTip(QStringLiteral("按物理/模拟 CAN 通道筛选"));
    direction_ = choices(this, {QStringLiteral("全部"), QStringLiteral("RX"), QStringLiteral("TX")});
    direction_->setObjectName("traceDirection");
    direction_->setAccessibleName(QStringLiteral("接收/发送方向筛选"));
    direction_->setToolTip(QStringLiteral("全部 / RX / TX"));
    id_ = new QLineEdit(this);
    id_->setPlaceholderText(QStringLiteral("CAN ID / 范围"));
    id_->setToolTip(QStringLiteral(
        "数值精确匹配：0x 前缀为十六进制，无前缀十进制；逗号分隔，可写范围。旧配置子串模式可单独选择。"));
    id_->setObjectName("traceIdFilter");
    id_->setMaximumWidth(225);
    id_->setMinimumWidth(90);
    id_->setMaxLength(512);
    hex_ = new QLineEdit(this);
    hex_->setPlaceholderText(QStringLiteral("载荷 HEX / ??"));
    hex_->setToolTip(QStringLiteral("任意位置连续字节匹配；?? 匹配一个字节；不做半字节匹配。"));
    hex_->setObjectName("traceHexFilter");
    hex_->setMaximumWidth(170);
    hex_->setMinimumWidth(80);
    hex_->setMaxLength(512);
    view_ = choices(this, {QStringLiteral("时间顺序"), QStringLiteral("固定 ID 汇总")});
    view_->setObjectName("traceView");
    view_->setToolTip(QStringLiteral("汇总按来源、通道、ID、帧格式、方向分组；次数为原始滚动缓存内的组计数，"
                                     "筛选基于该组最新帧。原始帧追溯和 CSV 请切换时间顺序。"));
    frozenCheck_ = new QCheckBox(QStringLiteral("冻结显示"), this);
    frozenCheck_->setObjectName("traceFreeze");
    frozenCheck_->setToolTip(QStringLiteral("暂停本窗口显示，后台接收和记录继续；解除冻结后显示当前缓存。"));
    changedOnly_ = new QCheckBox(QStringLiteral("仅变化"), this);
    changedOnly_->setObjectName("traceChangedOnly");
    changedOnly_->setToolTip(
        QStringLiteral("只显示已知连续前序帧的 payload "
                       "字节或长度发生变化的事件；未知来源/断点不冒充变化。汇总按最新帧。仅影响显示。"));
    auto *clear = clearButton_ = new QPushButton(QStringLiteral("重置"), this);
    clear->setToolTip(QStringLiteral("清除所有显示筛选"));
    secondaryButton(clear, QStringLiteral("reset"));
    clear->setObjectName("traceClearFilters");
    channelCaption_ = label(QStringLiteral("通道"), this);
    directionCaption_ = label(QStringLiteral("方向"), this);
    auto *advancedButton = advancedButton_ = new QPushButton(QStringLiteral("高级筛选"), this);
    secondaryButton(advancedButton, QStringLiteral("filter"));
    advancedButton->setObjectName("traceAdvancedFilters");
    auto *advancedMenu = new QMenu(advancedButton);
    advancedButton->setMenu(advancedMenu);
    auto *advancedWidget = new QWidget(advancedMenu);
    auto *formatBar = new QVBoxLayout(advancedWidget);
    formatBar->setContentsMargins(9, 8, 9, 8);
    frameType_ = choices(
        this, {QStringLiteral("全部"), QStringLiteral("Classic CAN"), QStringLiteral("CAN FD")});
    frameType_->setObjectName("traceFrameType");
    idFormat_ =
        choices(this, {QStringLiteral("ID 格式不限"), QStringLiteral("标准帧"), QStringLiteral("扩展帧")});
    idFormat_->setObjectName("traceIdFormat");
    idMode_ = choices(this, {QStringLiteral("精确数值 ID"), QStringLiteral("旧版 ID 子串")});
    idMode_->setObjectName("traceIdMode");
    presets_ = choices(this, {QStringLiteral("筛选预设")});
    presets_->setObjectName("tracePresets");
    presets_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    presets_->setMinimumContentsLength(8);
    auto *savePreset = new QPushButton(QStringLiteral("保存预设"), this);
    savePreset->setObjectName("traceSavePreset");
    auto *removePreset = new QPushButton(QStringLiteral("删除"), this);
    removePreset->setObjectName("traceRemovePreset");
    frameType_->setAccessibleName(QStringLiteral("帧类型筛选"));
    formatBar->addWidget(idFormat_);
    formatBar->addWidget(idMode_);
    formatBar->addWidget(presets_);
    auto *presetActions = new QHBoxLayout;
    presetActions->addWidget(savePreset);
    presetActions->addWidget(removePreset);
    formatBar->addLayout(presetActions);
    auto *advancedAction = new QWidgetAction(advancedMenu);
    advancedAction->setDefaultWidget(advancedWidget);
    advancedMenu->addAction(advancedAction);
    filterStatus_ = elidingStatusLabel({}, this);
    filterStatus_->setObjectName("traceFilterStatus");
    filterStatus_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    wideActionHost_ = new QWidget(this);
    wideActionHost_->setObjectName(QStringLiteral("traceWideActionRow"));
    auto *actions = wideActionRow_ = new QHBoxLayout(wideActionHost_);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(5);
    follow_ = new QCheckBox(QStringLiteral("跟随最新"), this);
    follow_->setObjectName("traceFollow");
    follow_->setChecked(true);
    search_ = new QLineEdit(this);
    search_->setObjectName("traceSearch");
    search_->setPlaceholderText(QStringLiteral("查找当前视图"));
    search_->setToolTip(QStringLiteral("按可见列和显示顺序查找；不会搜索隐藏列或修改记录。"));
    search_->setMinimumWidth(90);
    search_->setMaximumWidth(220);
    search_->setClearButtonEnabled(true);
    auto *next = nextButton_ = new QPushButton(QStringLiteral("下一项"), this);
    next->setObjectName("traceNext");
    secondaryButton(next, QStringLiteral("next"));
    auto *copy = new QPushButton(QStringLiteral("复制选中行"), this);
    copy->setObjectName("traceCopy");
    copy->setToolTip(QStringLiteral("按当前屏幕列顺序复制选中的行；不包含隐藏列。"));
    secondaryButton(copy, QStringLiteral("copy"));
    actions->addWidget(view_);
    actions->addWidget(changedOnly_);
    actions->addWidget(follow_);
    actions->addWidget(frozenCheck_);
    actions->addStretch(1);
    actions->addWidget(search_);
    actions->addWidget(next);
    auto *exportCsv = new QPushButton(QStringLiteral("导出 CSV"), this);
    exportCsv->setObjectName("traceExportCsv");
    secondaryButton(exportCsv, QStringLiteral("export"));

    auto *columnButton = columnButton_ = new QPushButton(QStringLiteral("列设置"), this);
    columnButton->setObjectName("traceColumns");
    secondaryButton(columnButton, QStringLiteral("layout"));
    columns_ = new QMenu(columnButton);
    columnButton->setMenu(columns_);
    actions->addWidget(columnButton);
    auto *more = moreButton_ = new QPushButton(QStringLiteral("更多"), this);
    more->setObjectName("traceMoreActions");
    secondaryButton(more);
    more->setToolTip(QStringLiteral("复制选中行和导出当前原始帧 CSV"));
    auto *moreMenu = new QMenu(more);
    more->setMenu(moreMenu);
    auto *morePanel = new QWidget(moreMenu);
    auto *moreLayout = new QVBoxLayout(morePanel);
    moreLayout->setContentsMargins(5, 5, 5, 5);
    auto *clearDisplay = new QPushButton(QStringLiteral("清空本窗显示"), morePanel);
    clearDisplay->setObjectName(QStringLiteral("traceClearDisplay"));
    clearDisplay->setToolTip(QStringLiteral("仅从此刻重新观察；不删除原始记录，不影响其他窗口。"));
    restoreDisplay_ = new QPushButton(QStringLiteral("恢复保留帧"), morePanel);
    restoreDisplay_->setObjectName(QStringLiteral("traceRestoreDisplay"));
    restoreDisplay_->setToolTip(QStringLiteral("重新显示当前来源仍在缓存内的帧；不会打开、回退或改写记录。"));
    restoreDisplay_->setEnabled(false);
    moreLayout->addWidget(clearDisplay);
    moreLayout->addWidget(restoreDisplay_);
    connect(clearDisplay, &QPushButton::clicked, this, [this, moreMenu] { moreMenu->hide(); clearDisplayedFrames(); });
    connect(restoreDisplay_, &QPushButton::clicked, this, [this, moreMenu] { moreMenu->hide(); restoreDisplayedFrames(); });
    moreLayout->addWidget(copy);
    moreLayout->addWidget(exportCsv);
    auto *moreAction = new QWidgetAction(moreMenu);
    moreAction->setDefaultWidget(morePanel);
    moreMenu->addAction(moreAction);
    actions->addWidget(more);
    for (auto *command : {clear,advancedButton,next,columnButton}) {
        command->setAccessibleName(command->text());
        if (command->toolTip().isEmpty()) command->setToolTip(command->text());
        command->setText({});
        command->setFixedWidth(command->menu() ? 40 : 30);
    }
    layout->addWidget(wideActionHost_);
    compactHost_ = new QWidget(this);
    compactHost_->setObjectName(QStringLiteral("traceCompactRow"));
    compactRow_ = new QHBoxLayout(compactHost_);
    compactRow_->setContentsMargins(0, 0, 0, 0);
    compactRow_->setSpacing(4);
    toolsButton_ = new QPushButton(QStringLiteral("筛选/显示…"), compactHost_);
    toolsButton_->setObjectName(QStringLiteral("traceCompactTools"));
    toolsButton_->setAccessibleName(QStringLiteral("Trace 筛选与显示工具"));
    secondaryButton(toolsButton_);
    compactSummary_ = elidingStatusLabel(QString(), compactHost_);
    compactSummary_->setObjectName(QStringLiteral("traceCompactStatus"));
    compactRow_->addWidget(toolsButton_);
    compactRow_->addWidget(compactSummary_, 1);
    compactHost_->hide();
    layout->addWidget(compactHost_);

    // A native modal dialog hosts the real, existing widgets only when the
    // workspace is too short or narrow for both full rows. No second filters.
    compactTools_ = new QDialog(this);
    compactTools_->setObjectName(QStringLiteral("traceCompactToolsDialog"));
    compactTools_->setWindowTitle(QStringLiteral("Trace · 筛选与显示"));
    compactTools_->setWindowModality(Qt::WindowModal);
    auto *toolsLayout = new QVBoxLayout(compactTools_);
    toolsLayout->setContentsMargins(12, 12, 12, 12);
    toolsLayout->setSpacing(8);
    toolsGrid_ = new QGridLayout;
    toolsGrid_->setHorizontalSpacing(8);
    toolsGrid_->setVerticalSpacing(7);
    toolsGrid_->setColumnStretch(1, 1);
    toolsLayout->addLayout(toolsGrid_);
    toolsStatus_ = new QLabel(compactTools_);
    toolsStatus_->setObjectName(QStringLiteral("traceCompactFullStatus"));
    toolsStatus_->setTextFormat(Qt::PlainText);
    toolsStatus_->setWordWrap(true);
    toolsStatus_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    theme::setRole(toolsStatus_, "muted");
    toolsLayout->addWidget(toolsStatus_);
    auto *closeTools = new QDialogButtonBox(QDialogButtonBox::Close, compactTools_);
    toolsLayout->addWidget(closeTools);
    connect(closeTools, &QDialogButtonBox::rejected, compactTools_, &QDialog::reject);
    connect(toolsButton_, &QPushButton::clicked, this, [this] {
        if (!compactLayout_) return;
        toolsStatus_->setText(status_->text());
        compactTools_->adjustSize();
        compactTools_->open();
    });
    connect(compactTools_, &QDialog::finished, this, [this] {
        if (toolsButton_->isVisible()) toolsButton_->setFocus(Qt::OtherFocusReason);
        scheduleAdaptiveLayout();
        // QDialog finishes before some native platforms restore the parent's
        // focus. Resolve the visible target once the deferred reflow settles;
        // never take focus from a different visible control or window.
        QTimer::singleShot(0, this, [this] {
            if (!isVisible() || compactTools_->isVisible()) return;
            auto *focus = QApplication::focusWidget();
            if (focus && focus->isVisible() && focus != toolsButton_ && focus != compactTools_ &&
                !compactTools_->isAncestorOf(focus)) return;
            QWidget *target = compactLayout_ ? static_cast<QWidget *>(toolsButton_) : static_cast<QWidget *>(id_);
            if (target->isVisible() && target->isEnabled()) target->setFocus(Qt::OtherFocusReason);
        });
    });
    for (auto *menu : {advancedMenu, moreMenu, columns_})
        connect(menu, &QMenu::aboutToHide, this, &TracePanel::scheduleAdaptiveLayout);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *old, QWidget *) {
        if (old == id_ || old == hex_ || old == search_) scheduleAdaptiveLayout();
    });
    connect(copy, &QPushButton::clicked, this, &TracePanel::copySelection);
    connect(exportCsv, &QPushButton::clicked, this, [this] {
        if (view_->currentIndex() == 1) {
            QMessageBox::information(this, QStringLiteral("原始 CSV"),
                                     QStringLiteral("请先切换到时间顺序视图，避免汇总行冒充原始帧。"));
            return;
        }
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出筛选后原始帧（不覆盖）"), QStringLiteral("trace_view.csv"),
            QStringLiteral("CSV (*.csv)"), nullptr, QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty())
            return;
        QString err;
        if (!exportVisibleCsv(path, &err))
            QMessageBox::warning(this, QStringLiteral("导出失败"), err);
        else {
            setElidingStatus(status_, QStringLiteral("已导出当前可见原始帧 CSV"));
            status_->setToolTip(status_->text());
            refreshCompactSummary();
        }
    });
    connect(savePreset, &QPushButton::clicked, this, [this] {
        if (!proxy_->error().isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("无效筛选"), proxy_->error());
            return;
        }
        bool ok = false;
        QString name =
            QInputDialog::getText(this, QStringLiteral("保存筛选预设"),
                                  QStringLiteral("名称（最多 32 字符）"), QLineEdit::Normal, QString(), &ok)
                .trimmed();
        if (!ok || name.isEmpty())
            return;
        bool overwrite = savedPresets_.contains(name) &&
                         QMessageBox::question(this, QStringLiteral("覆盖预设"),
                                               QStringLiteral("替换同名预设？")) == QMessageBox::Yes;
        if (!saveFilterPreset(name, overwrite) && (!savedPresets_.contains(name) || overwrite))
            QMessageBox::warning(this, QStringLiteral("无法保存"),
                                 QStringLiteral("最多 20 个预设，名称最多 32 字符，筛选须有效。"));
    });
    connect(removePreset, &QPushButton::clicked, this, [this] {
        QString n = presets_->currentData().toString();
        if (n.isEmpty())
            return;
        if (QMessageBox::question(this, QStringLiteral("删除预设"), n) == QMessageBox::Yes) {
            savedPresets_.remove(n);
            refreshPresetList();
            emit configChanged();
        }
    });
    connect(presets_, qOverload<int>(&QComboBox::activated), this,
            [this](int) { applyFilterPreset(presets_->currentData().toString()); });
    connect(columns_, &QMenu::aboutToShow, this, &TracePanel::refreshColumnMenu);
    connect(next, &QPushButton::clicked, this, &TracePanel::nextMatch);
    connect(search_, &QLineEdit::returnPressed, this, &TracePanel::nextMatch);
    filterTimer_ = new QTimer(this);
    filterTimer_->setSingleShot(true);
    filterTimer_->setInterval(100);
    connect(filterTimer_, &QTimer::timeout, this, &TracePanel::filtersChanged);
    model_ = new TraceModel(this, hub_);
    proxy_ = new TraceProxy(this);
    proxy_->setSourceModel(model_);
    auto *traceView = new TraceView(this);
    table_ = traceView;
    // Engineering identifiers, lengths and counters use ASCII decimal digits.
    // A local OS native-digit preference must not obscure protocol fields.
    auto wireLocale = QLocale::c();
    wireLocale.setNumberOptions(wireLocale.numberOptions() | QLocale::OmitGroupSeparator);
    table_->setLocale(wireLocale);
    table_->setObjectName("traceTable");
    auto *traceHeader = new TraceHeader(table_);
    table_->setHorizontalHeader(traceHeader);
    syncTraceTableTextSize(table_);
    table_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    table_->setShowGrid(false);
    table_->setModel(proxy_);
    traceView->watchRows();
    table_->setItemDelegate(new TraceCellDelegate(traceView));
    table_->setItemDelegateForColumn(0, new SharedCursorDelegate(sharedCursorSeq_, table_));
    table_->setItemDelegateForColumn(8, new PayloadChangeDelegate(table_));
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    table_->setToolTip(QStringLiteral("点击报文名展开信号，双击或按 Enter 查看详情。"));
    const auto inspect = [this](const QModelIndex &i) {
        const auto seq = i.isValid() ? i.data(TraceModel::SeqRole).toULongLong() : quint64(0);
        if (seq) emit signalFrameRequested(seq, sceneGeneration_);
    };
    connect(table_, &QTableView::doubleClicked, this, inspect);
    table_->installEventFilter(this);
    connect(table_, &QWidget::customContextMenuRequested, this, &TracePanel::contextMenu);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setAlternatingRowColors(true);
    table_->setSortingEnabled(true);
    table_->sortByColumn(0, Qt::AscendingOrder);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(23);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionsMovable(true);
    table_->horizontalHeader()->setStretchLastSection(false);
    resetColumns();
    traceHeader->setBand(wideFilterHost_, {{0,timeFilter_}, {1,channel_}, {3,id_}, {21,nameFilter_},
                                            {4,frameType_}, {2,direction_}, {7,lengthFilter_}, {8,hex_}});
    auto *header = table_->horizontalHeader();
    connect(header, &QHeaderView::geometriesChanged, this, &TracePanel::scheduleAdaptiveLayout);
    connect(header, &QHeaderView::sectionMoved, this, [this] { emit configChanged(); });
    connect(header, &QHeaderView::sectionResized, this, [this](int logical, int, int size) {
        if (size > 0)
            columnWidths_[logical] = size;
        emit configChanged();
    });
    // Inside the native viewport: no rows displaced and no fabricated data.
    emptyHint_ = new QLabel(table_->viewport());
    emptyHint_->setObjectName(QStringLiteral("traceEmptyHint"));
    theme::setRole(emptyHint_, QStringLiteral("muted"));
    emptyHint_->setWordWrap(true);
    emptyHint_->setAlignment(Qt::AlignCenter);
    emptyHint_->setAttribute(Qt::WA_TransparentForMouseEvents);
    emptyHint_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    auto *emptyLayout = new QVBoxLayout(table_->viewport());
    emptyLayout->setContentsMargins(4, 0, 4, 0);
    emptyLayout->addWidget(emptyHint_);
    layout->addWidget(table_, 1);
    status_ = elidingStatusLabel(QStringLiteral("单接收源 / 只过滤显示"), this);
    status_->setObjectName("traceStatus");
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout->addWidget(status_);
    auto notifySelection = [this](const QModelIndex &i) {
        if (!i.isValid())
            return;
        const auto seq = i.data(TraceModel::SeqRole).toULongLong();
        if (seq && seq != lastNotifiedSeq_) {
            linkMessage_.clear();
            lastNotifiedSeq_ = seq;
            refreshStatus();
            emit eventSelected(seq);
        }
    };
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [notifySelection](const QModelIndex &i, const QModelIndex &) { notifySelection(i); });
    // Clicking the already-selected aggregate group may now represent a new
    // latest RawEvent; explicitly resolve the real current sequence on click.
    connect(table_, &QTableView::clicked, this, [this,traceView](const QModelIndex &index) {
        if (index.column()!=21 || index.data(TraceModel::MessageNameRole).toString().isEmpty()) return;
        RawEvent event;
        if (signalFrame(index.data(TraceModel::SeqRole).toULongLong(),sceneGeneration_,&event))
            traceView->toggle(index,event);
    });
    connect(table_, &QTableView::clicked, this, notifySelection);
    auto filters = [this] { filtersChanged(); };
    auto delayed = [this] { filterTimer_->start(); };
    connect(channel_, &QComboBox::currentTextChanged, this, filters);
    connect(direction_, &QComboBox::currentTextChanged, this, filters);
    connect(changedOnly_, &QCheckBox::toggled, this, filters);
    connect(frameType_, qOverload<int>(&QComboBox::currentIndexChanged), this, filters);
    connect(idFormat_, qOverload<int>(&QComboBox::currentIndexChanged), this, filters);
    connect(idMode_, qOverload<int>(&QComboBox::currentIndexChanged), this, filters);
    connect(id_, &QLineEdit::textChanged, this, delayed);
    connect(hex_, &QLineEdit::textChanged, this, delayed);
    connect(timeFilter_, &QLineEdit::textChanged, this, delayed);
    connect(nameFilter_, &QLineEdit::textChanged, this, delayed);
    connect(lengthFilter_, &QLineEdit::textChanged, this, delayed);
    connect(follow_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && view_->currentIndex() == 0) {
            if (table_->horizontalHeader()->sortIndicatorSection() != 0)
                table_->sortByColumn(0, Qt::AscendingOrder);
            followLatest();
        }
        refreshCompactSummary();
        emit configChanged();
    });
    connect(table_->verticalScrollBar(), &QScrollBar::sliderPressed, this,
            [this] { follow_->setChecked(false); });
    connect(table_->verticalScrollBar(), &QScrollBar::actionTriggered, this, [this](int) {
        if (!autoScrolling_)
            follow_->setChecked(false);
    });
    connect(table_->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this,
            [this](int col, Qt::SortOrder) {
                if (switchingSort_ || view_->currentIndex() == 1) return;
                if (col != 0)
                    follow_->setChecked(false);
                else
                    followLatest();
            });
    auto *copyAction = new QAction(this);
    copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setShortcutContext(Qt::WidgetShortcut);
    table_->addAction(copyAction);
    connect(copyAction, &QAction::triggered, this, &TracePanel::copySelection);
    connect(view_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        QSignalBlocker selection(table_->selectionModel());
        changeViewSort(i == 1);
        model_->aggregate(i == 1);
        updatePeriodColumns(i == 1);
        refreshStatus();
        emit configChanged();
    });
    connect(frozenCheck_, &QCheckBox::toggled, this, &TracePanel::setFrozen);
    connect(clear, &QPushButton::clicked, this, [this] {
        channel_->setCurrentIndex(0);
        direction_->setCurrentIndex(0);
        frameType_->setCurrentIndex(0);
        idFormat_->setCurrentIndex(0);
        idMode_->setCurrentIndex(0);
        id_->clear();
        hex_->clear();
        timeFilter_->clear();
        lengthFilter_->clear();
        nameFilter_->clear();
        changedOnly_->setChecked(false);
        filterTimer_->stop();
        filtersChanged();
    });
    connect(hub_, &EventHub::eventBatch, this, [this](const QVector<RawEvent> &b) {
        if (!b.isEmpty()) lastObserved_ = std::max(lastObserved_, b.constLast().seq);
        if (!workspaceManaged_) {
            QSet<QString> seen;
            for (const auto &e : b) {
                if (e.serial || seen.contains(e.channel))
                    continue;
                seen.insert(e.channel);
                if (channel_->findText(e.channel) < 0)
                    channel_->addItem(e.channel);
            }
        }
        if (!frozen_) {
            QSignalBlocker selection(table_->selectionModel());
            bool appended = false;
            if (!workspaceManaged_ && !displayCutoff_)
                appended = model_->append(b);
            else if (!workspaceManaged_ || (workspaceReplay_ && hub_->replayMode()) ||
                     (workspaceOnline_ && !workspaceReplay_ && !hub_->replayMode() &&
                      hub_->externalCanGeneration() == workspaceGeneration_ &&
                      hub_->externalCanChannels().contains(workspaceChannel_))) {
                QVector<RawEvent> accepted;
                for (const auto &e : b)
                    if (acceptsWorkspaceEvent(e))
                        accepted.append(e);
                appended = model_->append(accepted);
            }
            if (appended)
                followLatest();
        }
        refreshStatus();
    });
    connect(hub_, &EventHub::reset, this, [this] {
        displayCutoff_ = lastObserved_ = 0; // sequence numbers can repeat after a seek or a new scene
        lastNotifiedSeq_ = sharedCursorSeq_ = 0;
        ++sceneGeneration_;
        linkMessage_.clear();
        QSignalBlocker selection(table_->selectionModel());
        model_->replace(workspaceSnapshot());
        followLatest();
        refreshStatus();
    });
    connect(hub_, &EventHub::stateChanged, this, &TracePanel::refreshStatus);
    model_->replace(workspaceSnapshot());
    filtersChanged();
    placeAdaptiveControls(false, false);
    adaptiveReady_ = true;
    scheduleAdaptiveLayout();
}
TracePanel::~TracePanel() {
    adaptiveReady_ = false;
    for (const auto &p : adaptiveAncestors_) if (p) p->removeEventFilter(this);
    // QWidget's base destructor hides visible descendants. A table header
    // emits geometriesChanged during that hide, after TracePanel's members
    // and dynamic type are gone. Disconnect only incoming child callbacks;
    // the controls/model keep their own internal shutdown connections.
    for (auto *child : findChildren<QObject *>())
        disconnect(child, nullptr, this, nullptr);
    // The shared EventHub can be an older sibling and already gone during
    // parent teardown. Qt removes its connections when the sender dies.
    if (qApp) disconnect(qApp, nullptr, this, nullptr);
}
void TracePanel::filtersChanged() {
    enforceWorkspaceChannel();
    linkMessage_.clear();
    proxy_->filters(workspaceManaged_ ? workspaceChannel_ : channel_->currentText(), direction_->currentText(), frameType_->currentIndex(),
                    idFormat_->currentIndex(), idMode_->currentIndex(), id_->text(), hex_->text(),
                    changedOnly_->isChecked(), nameFilter_->text(), lengthFilter_->text(), timeFilter_->text());
    const QString error = proxy_->error();
    QString notice;
    if (!error.isEmpty())
        notice = error + QStringLiteral(" · 暂停匹配");
    else if (idMode_->currentIndex() != 0)
        notice = QStringLiteral("旧版 ID 子串匹配");
    else if (frameType_->currentIndex() || idFormat_->currentIndex())
        notice = QStringLiteral("高级筛选已启用");
    setElidingStatus(filterStatus_, notice);
    scheduleAdaptiveLayout();
    statusTone(filterStatus_, !error.isEmpty());
    filterStatus_->setToolTip(notice);
    followLatest();
    refreshStatus();
    emit configChanged();
}
void TracePanel::refreshStatus() {
    const QString err = proxy_->error();
    statusTone(status_, !err.isEmpty());
    QString cursor;
    if (sharedCursorSeq_) {
        const int row = model_->indexFor(sharedCursorSeq_);
        const auto idx = row < 0 ? QModelIndex() : proxy_->mapFromSource(model_->index(row, 0));
        // A local selection is not evidence of a match. In aggregate mode a
        // later event can replace the marked representative even as the row
        // stays selected. Always re-check the sequence.
        const bool exact = idx.isValid() && idx.data(TraceModel::SeqRole).toULongLong() == sharedCursorSeq_;
        cursor = (exact ? QStringLiteral("联动 #%1 · 准确同帧（时间列青线）")
                        : QStringLiteral("联动 #%1 · 当前视图无准确同帧")).arg(sharedCursorSeq_);
    }
    const QString summary =
        (err.isEmpty() ? QString() : err + QStringLiteral(" · ")) +
        (cursor.isEmpty() ? QString() : cursor + QStringLiteral(" | ")) +
        (linkMessage_.isEmpty() ? QString() : linkMessage_ + QStringLiteral(" | ")) +
        QStringLiteral("%1 | %2 行 · CAN 缓存 %3 / 10000%4%5")
            .arg(workspaceManaged_ ? (workspaceChannel_.isEmpty() ? QStringLiteral("未绑定 · 不接收")
                                      : workspaceReplay_ ? QStringLiteral("历史绑定 · 禁止发送")
                                      : workspaceOnline_ && hub_->externalCanGeneration() == workspaceGeneration_
                                          ? QStringLiteral("绑定 %1 · 真实事件").arg(workspaceChannel_)
                                          : QStringLiteral("绑定 %1 · 离线只读").arg(workspaceChannel_))
                 : hub_->replayMode() ? QStringLiteral("离线回放 · 禁止发送")
                 : hub_->externalCanActive()
                     ? (hub_->externalCanTxMode()
                            ? (hub_->recording() ? QStringLiteral("ZLG 真实台架 · 录制中")
                                                 : QStringLiteral("ZLG 真实台架 · SDK 接受不等于 ACK"))
                            : (hub_->recording() ? QStringLiteral("ZLG RX-only · 录制中")
                                                 : QStringLiteral("ZLG RX-only · 主机观测")))
                 : hub_->recording()     ? (hub_->isMockRunning() ? QStringLiteral("模拟事件流 · 录制中")
                                                                  : QStringLiteral("原始录制 · CAN离线"))
                 : hub_->isMockRunning() ? QStringLiteral("模拟事件流")
                                         : QStringLiteral("当前保留事件"))
            .arg(proxy_->rowCount())
            .arg(model_->rawCount())
            .arg(model_->rolled() ? QStringLiteral(" · 视图裁剪 %1 帧（非采集丢包）").arg(model_->rolled())
                                  : QString())
            .arg((frozen_ ? QStringLiteral(" · 显示已冻结") : QString()) +
                 (changedOnly_->isChecked() ? QStringLiteral(" · 仅已知变化") : QString()));
    const auto tally =
        (hub_->replayMode() ? QStringLiteral(" · 历史 RX %1 / TX %2") : QStringLiteral(" · RX %1 / TX %2"))
            .arg(model_->rawCount() - model_->txCount())
            .arg(model_->txCount());
    const auto local = displayCutoff_ ? QStringLiteral(" · 已清屏") : QString();
    setElidingStatus(status_, summary + tally + local);
    restoreDisplay_->setEnabled(displayCutoff_ != 0);
    if (proxy_->rowCount()) {
        emptyHint_->hide();
    } else {
        const QString hint = !err.isEmpty() ? QStringLiteral("筛选格式有误，请检查 ID 或 HEX")
            : workspaceManaged_ && workspaceChannel_.isEmpty() ? QStringLiteral("未绑定来源 · 请在窗口上方选择 CAN 通道")
            : model_->rawCount() ? QStringLiteral("没有符合筛选的报文 · 可点“重置”清除筛选")
            : displayCutoff_ ? QStringLiteral("本窗已清屏 · 更多 → 恢复保留帧")
            : frozen_ ? QStringLiteral("显示已冻结 · 取消冻结以查看当前缓存")
            : workspaceReplay_ || hub_->replayMode() ? QStringLiteral("此回放位置暂无 CAN 报文")
            : workspaceManaged_ && !workspaceOnline_ ? QStringLiteral("通道离线 · 可配置只听采集或打开回放")
            : QStringLiteral("等待 CAN 报文");
        if (emptyHint_->text() != hint) emptyHint_->setText(hint);
        emptyHint_->show();
    }
    status_->setToolTip(
        status_->text() +
        QStringLiteral("\n橙底为已知字节变化；周期按%1计算，不是设备时钟或总线负载。\n%2")
            .arg(observation::timeLabel(hub_), observation::timeDetail(hub_)) +
        (hub_->replayMode() ? QStringLiteral("\n") + observation::directionDetail(hub_) : QString{}));
    refreshCompactSummary(cursor);
}
void TracePanel::refreshTheme() {
    syncTraceTableTextSize(table_);
    refreshToolIcons(this);
    statusTone(filterStatus_, !proxy_->error().isEmpty());
    statusTone(status_, !proxy_->error().isEmpty());
    table_->viewport()->update();
    table_->horizontalHeader()->viewport()->update();
    scheduleAdaptiveLayout();
}
bool TracePanel::acceptsWorkspaceEvent(const RawEvent &e) const {
    if (displayCutoff_ && e.seq <= displayCutoff_) return false;
    if (!workspaceManaged_)
        return true;
    if (workspaceChannel_.isEmpty() || e.serial || e.channel != workspaceChannel_)
        return false;
    if (workspaceReplay_)
        return hub_->replayMode();
    if (hub_->replayMode() || !workspaceHadSession_ || !workspaceEpoch_ || e.epoch != workspaceEpoch_)
        return false;
    return e.sourceKey == QStringLiteral("physical/") + workspaceChannel_ +
                              (e.tx ? QStringLiteral("/tx") : QStringLiteral("/rx"));
}
QVector<RawEvent> TracePanel::workspaceSnapshot() const {
    auto events = hub_->snapshot();
    if (workspaceManaged_ || displayCutoff_)
        events.erase(std::remove_if(events.begin(), events.end(),
                                    [this](const RawEvent &e) { return !acceptsWorkspaceEvent(e); }), events.end());
    return events;
}
void TracePanel::enforceWorkspaceChannel() {
    if (!workspaceManaged_)
        return;
    const auto text = workspaceChannel_.isEmpty() ? QStringLiteral("未绑定") : workspaceChannel_;
    if (channel_->count() != 1 || channel_->currentText() != text) {
        QSignalBlocker b(channel_);
        channel_->clear();
        channel_->addItem(text);
        channel_->setCurrentIndex(0);
    }
    channel_->setEnabled(false);
}
void TracePanel::setWorkspaceBinding(const QString &channel, bool online, quint64 generation, bool replaySource) {
    const QString target = channel == "CAN0" || channel == "CAN1" ? channel : QString();
    const bool newIdentity = !workspaceManaged_ || target != workspaceChannel_ || workspaceReplay_ != replaySource;
    const bool active = !target.isEmpty() && !replaySource && online && generation &&
                        !hub_->replayMode() && hub_->externalCanGeneration() == generation &&
                        hub_->externalCanChannels().contains(target);
    const bool newSession = active && (!workspaceHadSession_ || workspaceGeneration_ != generation);
    if (!newIdentity && !newSession && workspaceOnline_ == active)
        return;
    workspaceManaged_ = true;
    workspaceChannel_ = target;
    workspaceReplay_ = replaySource;
    workspaceOnline_ = active;
    if (newIdentity || newSession) {
        displayCutoff_ = lastObserved_ = 0;
        workspaceHadSession_ = false;
        workspaceEpoch_ = workspaceGeneration_ = 0;
    }
    if (active) {
        workspaceHadSession_ = true;
        workspaceEpoch_ = workspaceGeneration_ = generation;
    }
    ++workspaceBindingRevision_;
    ++sceneGeneration_;
    lastNotifiedSeq_ = sharedCursorSeq_ = 0;
    enforceWorkspaceChannel();
    {
        QSignalBlocker b(table_->selectionModel());
        table_->selectionModel()->clear();
        proxy_->setWorkspaceGuard([this](const RawEvent &e) { return acceptsWorkspaceEvent(e); });
        // Rebinding always resets the scoped history, even if the alias repeats.
        // Disconnect retains only the previous exact session's read-only events.
        if (newIdentity || newSession)
            model_->replace(workspaceSnapshot());
    }
    filtersChanged();
    scheduleAdaptiveLayout();
}
void TracePanel::setOuterBindingHeader(bool provided) {
    if (outerBindingHeader_ == provided) return;
    outerBindingHeader_ = provided;
    scheduleAdaptiveLayout();
}
void TracePanel::resetWorkspaceConfiguration() {
    {
        QSignalBlocker panel(this);
        QSignalBlocker selection(table_->selectionModel());
        setWorkspaceBinding({}, false);
        search_->clear();
        filterTimer_->stop();
        applyConfig(QJsonObject());
        table_->sortByColumn(0, Qt::AscendingOrder);
        table_->clearSelection();
        table_->setCurrentIndex({});
        model_->replace({});
        lastNotifiedSeq_ = sharedCursorSeq_ = 0;
        ++sceneGeneration_;
        linkMessage_.clear();
        refreshStatus();
    }
    emit configChanged();
}
void TracePanel::setChannelFilter(const QString &ch) {
    if (workspaceManaged_) {
        enforceWorkspaceChannel();
        return;
    }
    choose(channel_, ch.isEmpty() ? QStringLiteral("全部") : ch);
}
void TracePanel::changeViewSort(bool aggregate) {
    QScopedValueRollback<bool> guard(switchingSort_, true);
    auto *header = table_->horizontalHeader();
    if (aggregate) {
        chronologicalSort_ = header->sortIndicatorSection();
        chronologicalOrder_ = header->sortIndicatorOrder();
        table_->sortByColumn(3, Qt::AscendingOrder);
    } else {
        table_->sortByColumn(chronologicalSort_, chronologicalOrder_);
    }
    follow_->setEnabled(!aggregate);
    follow_->setToolTip(aggregate ? QStringLiteral("固定 ID 不随到达时间滚动；可点击表头更改排序。")
                                  : QStringLiteral("自动滚动到最新时间；手动滚动暂停跟随。"));
}
void TracePanel::clearDisplayedFrames() {
    // Frozen/filtered views might be older than the hub. Capture both already
    // observed and retained frames; neither can reappear on unfreeze.
    const auto retained = hub_->snapshot();
    const auto cutoff = std::max(lastObserved_, retained.isEmpty() ? quint64(0) : retained.constLast().seq);
    if (!cutoff) return;
    displayCutoff_ = cutoff;
    ++sceneGeneration_;
    sharedCursorSeq_ = lastNotifiedSeq_ = 0;
    linkMessage_.clear();
    QSignalBlocker selection(table_->selectionModel());
    model_->clear();
    refreshStatus();
}
void TracePanel::restoreDisplayedFrames() {
    if (!displayCutoff_) return;
    displayCutoff_ = 0;
    ++sceneGeneration_;
    linkMessage_.clear();
    QSignalBlocker selection(table_->selectionModel());
    model_->replace(workspaceSnapshot());
    followLatest();
    refreshStatus();
}
void TracePanel::showAggregate(bool on) {
    view_->setCurrentIndex(on ? 1 : 0);
}
void TracePanel::setFrozen(bool on) {
    if (frozen_ == on)
        return;
    frozen_ = on;
    {
        QSignalBlocker b(frozenCheck_);
        frozenCheck_->setChecked(on);
    }
    if (!on) {
        model_->replace(workspaceSnapshot());
        followLatest();
    }
    table_->viewport()->update();
    refreshStatus();
}
void TracePanel::setChangedOnly(bool on) {
    changedOnly_->setChecked(on);
}
void TracePanel::setSignalDecoder(DecodeSignals decoder) {
    auto *table = static_cast<TraceView *>(table_);
    table->collapse();
    table->decode = std::move(decoder);
}
void TracePanel::setDbcNames(const QString &channel, const QHash<quint64, QString> &names) {
    static_cast<TraceView *>(table_)->collapse();
    model_->setDbcNames(channel, names);
    if (!nameFilter_->text().isEmpty()) proxy_->invalidate();
    scheduleAdaptiveLayout();
    if (!nameColumnTouched_) {
        auto *h = table_->horizontalHeader();
        QSignalBlocker b(h);
        const bool wasHidden = table_->isColumnHidden(21);
        table_->setColumnHidden(21, !model_->hasNames());
        if (model_->hasNames() && wasHidden)
            h->moveSection(h->visualIndex(21), std::min(h->count() - 1, h->visualIndex(3) + 1));
    }
}

void TracePanel::focusFilter(const QString &ch, quint32 frameId, bool extended, bool fd, bool tx) {
    if (frameId > (extended ? 0x1fffffffU : 0x7ffU) ||
        (workspaceManaged_ && (workspaceChannel_.isEmpty() || ch != workspaceChannel_)))
        return;
    QJsonObject f{{"channel", ch},
                  {"direction", tx ? "TX" : "RX"},
                  {"id", formatId(frameId)},
                  {"hex", ""},
                  {"idMode", 0},
                  {"frameType", fd ? 2 : 1},
                  {"idFormat", extended ? 2 : 1},
                  {"changedOnly", false}};
    if (channel_->findText(ch) < 0)
        channel_->addItem(ch);
    applyFilterConfig(f);
}
void TracePanel::selectSeq(quint64 seq) {
    revealEvent(seq, false);
}
void TracePanel::syncSharedCursor(quint64 seq) {
    // A click on the same locally selected row must be able to bring the
    // shared cursor back after another panel moved it.
    if (lastNotifiedSeq_ != seq)
        lastNotifiedSeq_ = 0;
    sharedCursorSeq_ = seq;
    linkMessage_.clear();
    // Repaint just the current viewport. Never touch setCurrentIndex,
    // scrollTo, filters, follow, source binding or the recording.
    table_->viewport()->update();
    refreshStatus();
}
bool TracePanel::matchesWorkspaceChannel(const QString &channel) const {
    return workspaceManaged_ && !channel.isEmpty() && workspaceChannel_ == channel &&
           workspaceReplay_ == hub_->replayMode();
}
bool TracePanel::focusIdFilter(const QString &channel, quint32 id, bool extended) {
    if (id > (extended ? 0x1fffffffU : 0x7ffU) ||
        (workspaceManaged_ && !matchesWorkspaceChannel(channel)))
        return false;
    if (channel_->findText(channel) < 0)
        channel_->addItem(channel);
    applyFilterConfig(QJsonObject{{"channel", channel}, {"direction", QStringLiteral("全部")},
                                  {"id", formatId(id)}, {"hex", ""}, {"idMode", 0}, {"frameType", 0},
                                  {"idFormat", extended ? 2 : 1}, {"changedOnly", false}});
    return channel_->currentText() == channel && proxy_->error().isEmpty();
}
bool TracePanel::canRevealEvent(quint64 seq, bool adjustDisplayOnly) {
    RawEvent event;
    bool changed = false;
    if (!seq || !model_->rawEvent(seq, &event, &changed) || event.serial || !acceptsWorkspaceEvent(event))
        return false;
    // Finish an already-requested delayed filter edit before checking
    // eligibility. Never replace that filter as part of the preflight.
    if (filterTimer_->isActive()) {
        filterTimer_->stop();
        filtersChanged();
    }
    return adjustDisplayOnly || proxy_->acceptsEvent(event, changed);
}
bool TracePanel::revealEvent(quint64 seq, bool adjustDisplayOnly) {
    // Raw lookup is independent of the latest aggregate row. Never substitute
    // nearby events or another channel/format with the same CAN ID.
    auto fail = [this](const QString &message) {
        QSignalBlocker b(table_->selectionModel());
        table_->selectionModel()->clear();
        lastNotifiedSeq_ = 0;
        linkMessage_ = message;
        refreshStatus();
        status_->setToolTip(status_->text());
        return false;
    };
    RawEvent event;
    bool changed = false;
    if (!seq || !model_->rawEvent(seq, &event, &changed) || event.serial || !acceptsWorkspaceEvent(event)) {
        return fail(
            QStringLiteral("事件 #%1 不在当前 CAN Trace 缓存（可能为串口/冻结/滚动裁剪）；未跳转邻近事件")
                .arg(seq));
    }
    if (filterTimer_->isActive()) {
        filterTimer_->stop();
        filtersChanged();
    }
    if (!proxy_->acceptsEvent(event, changed)) {
        if (!adjustDisplayOnly) {
            return fail(
                QStringLiteral("事件 #%1 被当前显示筛选隐藏；可明确选择仅调整显示筛选后定位").arg(seq));
        }
        focusFilter(event.channel, event.can.id, event.can.extended, event.can.fd, event.tx);
    }
    // Always reveal the exact chronological row, even when it is also the
    // current aggregate representative. This avoids an ambiguous view identity.
    if (view_->currentIndex() == 1)
        showAggregate(false);
    const int row = model_->indexFor(seq);
    if (row < 0)
        return fail(QStringLiteral("精确事件 #%1 已离开当前视图").arg(seq));
    const auto idx = proxy_->mapFromSource(model_->index(row, 0));
    if (!idx.isValid() || idx.data(TraceModel::SeqRole).toULongLong() != seq)
        return fail(QStringLiteral("精确事件 #%1 无法显示；未选择替代帧").arg(seq));
    follow_->setChecked(false);
    QSignalBlocker block(table_->selectionModel());
    lastNotifiedSeq_ = 0;
    table_->setCurrentIndex(idx);
    table_->selectionModel()->select(idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    table_->scrollTo(idx, QAbstractItemView::PositionAtCenter);
    linkMessage_ = QStringLiteral("精确原始事件 #%1 · %2 / %3 / %4 · 当前显示筛选%5；不改变录制")
                       .arg(seq)
                       .arg(event.channel, formatId(event.can.id), direction(event),
                            adjustDisplayOnly ? QStringLiteral("可能已调整") : QStringLiteral("保留"));
    refreshStatus();
    status_->setToolTip(status_->text());
    return true;
}

bool TracePanel::signalFrame(quint64 seq, quint64 scene, RawEvent *out) const {
    RawEvent e;
    if (!seq || scene != sceneGeneration_ || !model_->rawEvent(seq, &e) || e.serial || !acceptsWorkspaceEvent(e))
        return false;
    if (out) *out = std::move(e);
    return true;
}
void TracePanel::contextMenu(const QPoint &point) {
    auto idx = table_->indexAt(point);
    if (!idx.isValid())
        return;
    const auto src = proxy_->mapToSource(idx);
    if (!src.isValid())
        return;
    const RawEvent e = model_->eventAt(src.row());
    const quint64 generation = sceneGeneration_;
    QMenu menu(this);
    auto *signalsAction = menu.addAction(QStringLiteral("查看本帧 DBC 信号 / 曲线…"));
    signalsAction->setObjectName(QStringLiteral("traceInspectSignals"));
    menu.addSeparator();
    auto *idAction = menu.addAction(QStringLiteral("复制 CAN ID"));
    auto *hexAction = menu.addAction(QStringLiteral("复制完整 HEX"));
    menu.addSeparator();
    auto *locate = menu.addAction(QStringLiteral("定位原始事件 #%1").arg(e.seq));
    auto *mark = menu.addAction(QStringLiteral("标记事件 #%1").arg(e.seq));
    auto *filter = menu.addAction(QStringLiteral("筛选同一报文（通道/格式/方向）"));
    const auto *chosen = menu.exec(table_->viewport()->mapToGlobal(point));
    if (chosen == idAction)
        QApplication::clipboard()->setText(formatId(e.can.id));
    else if (chosen == hexAction)
        QApplication::clipboard()->setText(hexText(e.can.data));
    else if (chosen && generation != sceneGeneration_) {
        linkMessage_ = QStringLiteral("场景已切换，旧事件操作取消");
        refreshStatus();
    } else if (chosen == signalsAction) {
        emit signalFrameRequested(e.seq, generation);
    } else if (chosen == locate) {
        if (revealEvent(e.seq, false))
            emit eventSelected(e.seq);
    } else if (chosen == mark)
        emit eventMarked(e.seq);
    else if (chosen == filter)
        focusFilter(e.channel, e.can.id, e.can.extended, e.can.fd, e.tx);
}

bool TracePanel::hideDuplicateChannel() const {
    return outerBindingHeader_ && workspaceManaged_ && !workspaceChannel_.isEmpty();
}
QSize TracePanel::availableViewport() const {
    // FreeWorkspaceCanvas and SourcePane can enlarge their child to its
    // previous minimum hint. The actual enclosing scroll viewport, not the
    // inflated child's width, determines whether the data row fits.
    QSize room = size();
    for (auto *p = parentWidget(); p; p = p->parentWidget())
        if (auto *scroll = qobject_cast<QAbstractScrollArea *>(p))
            if (scroll->viewport() && scroll->viewport()->isAncestorOf(this))
                room = room.boundedTo(scroll->viewport()->size());
    return room;
}
void TracePanel::watchAdaptiveAncestors() {
    QList<QPointer<QWidget>> now;
    for (auto *p = parentWidget(); p; p = p->parentWidget()) now.append(p);
    if (now == adaptiveAncestors_) return;
    for (const auto &p : adaptiveAncestors_) if (p) p->removeEventFilter(this);
    adaptiveAncestors_ = now;
    for (const auto &p : adaptiveAncestors_) if (p) p->installEventFilter(this);
}
bool TracePanel::event(QEvent *event) {
    const auto type = event->type();
    const bool handled = QWidget::event(event);
    if (type == QEvent::Resize || type == QEvent::ParentChange || type == QEvent::FontChange ||
        type == QEvent::StyleChange || type == QEvent::ShowToParent)
        scheduleAdaptiveLayout();
    return handled;
}
bool TracePanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched == table_ && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            const auto seq = table_->currentIndex().data(TraceModel::SeqRole).toULongLong();
            if (seq) {
                key->accept();
                if (event->type() == QEvent::KeyPress && !key->isAutoRepeat())
                    emit signalFrameRequested(seq, sceneGeneration_);
                return true;
            }
        }
    }
    if (event->type() == QEvent::Resize || event->type() == QEvent::ParentChange ||
        event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest)
        scheduleAdaptiveLayout();
    return QWidget::eventFilter(watched, event);
}
void TracePanel::scheduleAdaptiveLayout() {
    if (!adaptiveReady_ || adaptivePending_) return;
    adaptivePending_ = true;
    QTimer::singleShot(0, this, [this] {
        adaptivePending_ = false;
        watchAdaptiveAncestors();
        applyAdaptiveLayout();
    });
}
int TracePanel::minimumDataTableHeight() const {
    const auto *header = table_->horizontalHeader();
    const auto *scrollbar = table_->horizontalScrollBar();
    return header->QHeaderView::sizeHint().height() +
        qMax(table_->verticalHeader()->defaultSectionSize(), fontMetrics().height()) +
        qMax(scrollbar->sizeHint().height(), scrollbar->isVisible() ? scrollbar->height() : 0) +
        table_->frameWidth() * 2 + 2; // native frame/grid border rounding
}
QSize TracePanel::minimumSizeHint() const {
    if (!adaptiveReady_) return QWidget::minimumSizeHint();
    // Report the genuine compact lower bound regardless of the row layout
    // currently installed. If a wide Trace reports its wide native minima,
    // a QMainWindow restoring a narrow dock split cannot shrink the Trace
    // enough for the responsive compact mode to ever be reached.
    const int idWidth = qMax(id_->minimumWidth(), id_->minimumSizeHint().width());
    const int toolsWidth = qMax(toolsButton_->minimumWidth(), toolsButton_->minimumSizeHint().width());
    const int controlsHeight = qMax(qMax(id_->minimumHeight(), id_->sizeHint().height()),
                                   qMax(toolsButton_->minimumHeight(), toolsButton_->sizeHint().height()));
    return QSize(qMax(table_->minimumSizeHint().width(), idWidth + toolsWidth + 8) + 6,
                 minimumDataTableHeight() + controlsHeight + 6);
}
void TracePanel::applyAdaptiveLayout() {
    if (!adaptiveReady_ || !isVisible()) return;
    // Never pull an active drop-down or input field out from under a user.
    if (compactTools_->isVisible()) return;
    for (auto *p = QApplication::activePopupWidget(); p; p = p->parentWidget())
        if (p == this) return;
    const auto room = availableViewport();
    if (room.isEmpty()) return;
    const bool hideChannel = hideDuplicateChannel();
    auto widthOf = [](QWidget *w) { return qMax(w->minimumWidth(), w->minimumSizeHint().width()); };
    auto heightOf = [](QWidget *w) { return qMax(w->minimumHeight(), w->sizeHint().height()); };
    auto widthRow = [&](const QList<QWidget *> &widgets, int spacing) {
        int width = qMax(0, int(widgets.size()) - 1) * spacing;
        for (auto *w : widgets) width += widthOf(w);
        return width;
    };
    auto heightRow = [&](const QList<QWidget *> &widgets) {
        int height = 0;
        for (auto *w : widgets) height = qMax(height, heightOf(w));
        return height;
    };
    // Wide retains the original chrome spacing. Compact reclaims only
    // margins/row gaps (not the user's font or minimum native data-row size).
    const QMargins wideMargins(5, 5, 5, 5), compactMargins(3, 2, 3, 2);
    const int wideSpacing = 4, compactSpacing = 2;
    const QList<QWidget *> actions{view_, changedOnly_, follow_, frozenCheck_, clearButton_, advancedButton_,
                                   search_, nextButton_, columnButton_, moreButton_};
    const int wideWidth = wideMargins.left() + wideMargins.right() +
        widthRow(actions, wideActionRow_->spacing()) + 44;
    const int fullTableRow = minimumDataTableHeight();
    const int wideHeight = wideMargins.top() + wideMargins.bottom() + fullTableRow +
        fontMetrics().height()+10 + heightRow(actions) + heightOf(status_) + 2*wideSpacing;
    // Custom column visibility must never make an active filter inaccessible.
    const bool hiddenField = table_->isColumnHidden(3) || table_->isColumnHidden(8) ||
        table_->isColumnHidden(2) || table_->isColumnHidden(4) || table_->isColumnHidden(7) ||
        (table_->isColumnHidden(21) && !nameFilter_->text().isEmpty());
    // Hysteresis covers scrollbars appearing/disappearing as old wide minima
    // shrink. The transition is a layout choice, not a smaller typeface.
    const bool compact = hiddenField || room.width() < wideWidth + (compactLayout_ ? 20 : 0) ||
                         room.height() < wideHeight + (compactLayout_ ? 16 : 0);
    const int directWidth = compactMargins.left() + compactMargins.right() +
        widthRow({id_, toolsButton_, follow_, frozenCheck_}, compactRow_->spacing()) +
        qMax(44, fontMetrics().averageCharWidth()*9) + compactRow_->spacing();
    const bool direct = compact && room.width() >= directWidth + (compactDirect_ ? 0 : 12);
    const auto *focus = QApplication::focusWidget();
    if (compact != compactLayout_ && compact &&
        (focus == hex_ || focus == search_ || focus == nameFilter_ || focus == timeFilter_ ||
         focus == lengthFilter_)) return;
    const bool changedLayout = compact != compactLayout_ || direct != compactDirect_;
    if (!compact) static_cast<TraceHeader *>(table_->horizontalHeader())->alignFields();
    if (changedLayout) placeAdaptiveControls(compact, direct);
    channelCaption_->setVisible(compact && !hideChannel);
    channel_->setVisible(!hideChannel);
    const int controlsHeight = heightRow(direct ? QList<QWidget *>{id_, toolsButton_, follow_, frozenCheck_}
                                                : QList<QWidget *>{id_, toolsButton_});
    const int regularCompactHeight = compactMargins.top() + compactMargins.bottom() + fullTableRow + controlsHeight + compactSpacing;
    // At the native minimum, keep the row itself ahead of decorative outer
    // padding. QTableView's generic minimumSizeHint may reserve LESS than its
    // actual header + font-sized first data row + horizontal scrollbar at
    // fractional DPI. Reserve that measured real table geometry, letting the
    // enclosing SourcePane scroll if needed instead of cutting the first row.
    const bool tight = compact && room.height() < regularCompactHeight + (compactTight_ ? 8 : 0);
    const bool changedChrome = compactTight_ != tight;
    compactTight_ = tight;
    const QMargins chosenMargins = !compact ? wideMargins : tight ? QMargins(3, 0, 3, 0) : compactMargins;
    const int chosenSpacing = !compact ? wideSpacing : tight ? 0 : compactSpacing;
    if (layout()->contentsMargins() != chosenMargins) layout()->setContentsMargins(chosenMargins);
    if (layout()->spacing() != chosenSpacing) layout()->setSpacing(chosenSpacing);
    const int tableMinimum = compact ? fullTableRow : 0;
    const bool changedTableMinimum = table_->minimumHeight() != tableMinimum;
    if (changedTableMinimum) table_->setMinimumHeight(tableMinimum);
    const int compactHeight = chosenMargins.top() + chosenMargins.bottom() + fullTableRow + controlsHeight + chosenSpacing;
    const int footerHeight = compactHeight + heightOf(status_) + chosenSpacing;
    const bool showFooter = !compact || room.height() >= footerHeight + (status_->isHidden() ? 12 : 0);
    const bool changedFooter = showFooter == status_->isHidden();
    status_->setVisible(showFooter);
    refreshCompactSummary();
    // Reflowing a followed view should retain the latest visible edge, even
    // while a paused replay produces no subsequent eventBatch. Do not touch
    // manual scrolling/freeze or any selection; followLatest rechecks them.
    if (changedLayout || changedFooter || changedChrome || changedTableMinimum)
        QTimer::singleShot(0, this, [this] { followLatest(); });
}
void TracePanel::placeAdaptiveControls(bool compact, bool direct) {
    QPointer<QWidget> focus = QApplication::focusWidget();
    if (focus && !isAncestorOf(focus)) focus.clear();
    QPointer<QLineEdit> edit = focus ? qobject_cast<QLineEdit *>(focus.data()) : nullptr;
    const int cursor = edit ? edit->cursorPosition() : 0;
    const int start = edit ? edit->selectionStart() : -1;
    const int length = edit ? edit->selectedText().size() : 0;
    for (auto *row : {static_cast<QLayout *>(wideActionRow_),
                      static_cast<QLayout *>(compactRow_), static_cast<QLayout *>(toolsGrid_)})
        while (auto *item = row->takeAt(0)) delete item;
    const auto add = [](QHBoxLayout *row, QWidget *widget, int stretch = 0) {
        row->addWidget(widget, stretch); widget->show();
    };
    const auto grid = [this](QWidget *widget, int r, int c, int span = 1) {
        toolsGrid_->addWidget(widget, r, c, 1, span); widget->show();
    };
    compactLayout_ = compact;
    compactDirect_ = direct;
    static_cast<TraceHeader *>(table_->horizontalHeader())->showFilters(!compact);
    if (compact) {
        id_->setMinimumWidth(90);
        id_->setMaximumWidth(225);
        add(compactRow_, id_, 1);
        add(compactRow_, toolsButton_);
        if (direct) { add(compactRow_, follow_); add(compactRow_, frozenCheck_); }
        add(compactRow_, compactSummary_, 1);
        grid(channelCaption_, 0, 0); grid(channel_, 0, 1, 2);
        grid(directionCaption_, 1, 0); grid(direction_, 1, 1, 2);
        grid(hex_, 2, 0, 2); grid(clearButton_, 2, 2);
        grid(advancedButton_, 3, 0); grid(filterStatus_, 3, 1, 2);
        grid(view_, 4, 0, 2); grid(changedOnly_, 4, 2);
        if (!direct) { grid(follow_, 5, 0, 2); grid(frozenCheck_, 5, 2); }
        grid(search_, 6, 0, 2); grid(nextButton_, 6, 2);
        grid(columnButton_, 7, 0, 2); grid(moreButton_, 7, 2);
        grid(frameType_, 8, 0); grid(nameFilter_, 8, 1); grid(lengthFilter_, 8, 2);
        grid(timeFilter_, 9, 0, 3);
    } else {
        directionCaption_->hide();
        channelCaption_->hide();
        add(wideActionRow_, view_); add(wideActionRow_, changedOnly_); add(wideActionRow_, follow_);
        add(wideActionRow_, frozenCheck_); add(wideActionRow_, clearButton_); add(wideActionRow_, advancedButton_);
        add(wideActionRow_, filterStatus_, 1);
        add(wideActionRow_, search_); add(wideActionRow_, nextButton_);
        add(wideActionRow_, columnButton_); add(wideActionRow_, moreButton_);
    }
    wideActionHost_->setVisible(!compact);
    compactHost_->setVisible(compact);
    channelCaption_->setVisible(compact && !hideDuplicateChannel());
    channel_->setVisible(!hideDuplicateChannel());
    // Avoid losing keyboard focus/selection when the persistent ID editor
    // changes layout parent. The original model/selection are untouched.
    if (focus == toolsButton_ && !compact) focus = id_;
    if (focus && focus->isVisible() && focus->isEnabled()) {
        focus->setFocus(Qt::OtherFocusReason);
        if (edit) {
            if (start >= 0 && length > 0) {
                if (cursor == start) edit->setSelection(start + length, -length);
                else edit->setSelection(start, length);
            } else edit->setCursorPosition(cursor);
        }
    }
    updateGeometry();
}
void TracePanel::refreshCompactSummary(const QString &cursor) {
    if (!compactLayout_ || !compactSummary_ || !status_ || !proxy_) return;
    const bool filtered = !timeFilter_->text().isEmpty() || !nameFilter_->text().isEmpty() || !lengthFilter_->text().isEmpty() || !id_->text().trimmed().isEmpty() || !hex_->text().trimmed().isEmpty() ||
        direction_->currentText() != QStringLiteral("全部") || (!workspaceManaged_ && channel_->currentText() != QStringLiteral("全部")) ||
        frameType_->currentIndex() || idFormat_->currentIndex() || changedOnly_->isChecked();
    const auto followText = view_->currentIndex() == 1 ? QStringLiteral("固定 ID") : (follow_->isChecked() ? QStringLiteral("跟随") : QStringLiteral("暂停跟随"));
    const auto freezeText = frozen_ ? QStringLiteral("冻结") : QStringLiteral("更新");
    QString summary = proxy_->error().isEmpty() ? (filtered ? QStringLiteral("筛选") : QStringLiteral("全量"))
                                               : QStringLiteral("筛选错误");
    summary += QStringLiteral(" · ") + followText + QStringLiteral(" · ") + freezeText;
    // Keep exact same-frame status discoverable even when the footer is too
    // short. Only semantic changes update accessible names, not every count.
    QString link = cursor;
    if (sharedCursorSeq_ && link.isEmpty()) {
        const int row = model_->indexFor(sharedCursorSeq_);
        const auto idx = row < 0 ? QModelIndex() : proxy_->mapFromSource(model_->index(row, 0));
        const bool exact = idx.isValid() && idx.data(TraceModel::SeqRole).toULongLong() == sharedCursorSeq_;
        link = (exact ? QStringLiteral("联动 #%1 · 准确同帧（时间列青线）")
                      : QStringLiteral("联动 #%1 · 当前视图无准确同帧")).arg(sharedCursorSeq_);
    }
    const auto detail = summary + (link.isEmpty() ? QString() : QStringLiteral(" | ") + link) +
        (linkMessage_.isEmpty() ? QString() : QStringLiteral(" | ") + linkMessage_) +
        (proxy_->error().isEmpty() ? QString() : QStringLiteral(" | ") + proxy_->error());
    if (compactSummary_->text() != detail) setElidingStatus(compactSummary_, detail, summary);
    if (compactSummary_->toolTip() != detail) compactSummary_->setToolTip(detail);
    const auto toolTip = QStringLiteral("显示完整筛选、跟随/冻结、汇总、查找、列、复制与导出；仅改变显示。\n") + detail;
    if (toolsButton_->toolTip() != toolTip) toolsButton_->setToolTip(toolTip);
    if (compactTools_->isVisible() && toolsStatus_->text() != status_->text()) toolsStatus_->setText(status_->text());
}
void TracePanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    followLatest();
    scheduleAdaptiveLayout();
}
void TracePanel::followLatest() {
    if (!isVisible() || view_->currentIndex() == 1 || !follow_->isChecked() || frozen_ ||
        table_->horizontalHeader()->sortIndicatorSection() != 0)
        return;
    // Do not block valueChanged: the view itself relies on scrollbar signals.
    QScopedValueRollback<bool> scrolling(autoScrolling_, true);
    if (table_->horizontalHeader()->sortIndicatorOrder() == Qt::DescendingOrder)
        table_->scrollToTop();
    else
        table_->scrollToBottom();
}
void TracePanel::copySelection() {
    auto selected = table_->selectionModel()->selectedRows();
    if (selected.isEmpty() && table_->currentIndex().isValid())
        selected.append(proxy_->index(table_->currentIndex().row(), 0));
    if (selected.isEmpty())
        return;
    std::sort(selected.begin(), selected.end(),
              [](const QModelIndex &a, const QModelIndex &b) { return a.row() < b.row(); });
    const auto cols = visibleTraceColumns(table_);
    QStringList header;
    for (const int c : cols)
        header.append(proxy_->headerData(c, Qt::Horizontal).toString());
    QStringList out{header.join('\t')};
    for (const auto &r : selected) {
        QStringList values;
        for (const int c : cols)
            values.append(clipboardCell(proxy_->index(r.row(), c).data().toString()));
        out.append(values.join('\t'));
    }
    QApplication::clipboard()->setText(out.join('\n'));
}
void TracePanel::nextMatch() {
    const auto needle = search_->text();
    int n = proxy_->rowCount();
    if (n <= 0 || needle.isEmpty())
        return;
    const int start = table_->currentIndex().isValid() ? table_->currentIndex().row() + 1 : 0;
    const auto cols = visibleTraceColumns(table_);
    for (int offset = 0; offset < n; ++offset) {
        int r = (start + offset) % n;
        for (const int c : cols)
            if (proxy_->index(r, c).data().toString().contains(needle, Qt::CaseInsensitive)) {
                follow_->setChecked(false);
                const auto hit = proxy_->index(r, c);
                table_->setCurrentIndex(hit);
                table_->scrollTo(hit, QAbstractItemView::PositionAtCenter);
                return;
            }
    }
    linkMessage_ = QStringLiteral("当前可见列中无匹配项");
    refreshStatus();
}

QJsonObject TracePanel::filterConfig() const {
    return {{"channel", workspaceManaged_ ? workspaceChannel_ : channel_->currentText()},
            {"direction", direction_->currentText()},
            {"id", id_->text()},
            {"hex", hex_->text()}, {"timePrefix", timeFilter_->text()}, {"messageName", nameFilter_->text()}, {"length", lengthFilter_->text()},
            {"idMode", idMode_->currentIndex()},
            {"frameType", frameType_->currentIndex()},
            {"idFormat", idFormat_->currentIndex()},
            {"changedOnly", changedOnly_->isChecked()}};
}
void TracePanel::applyFilterConfig(const QJsonObject &o) {
    auto text = [&o](const char *key, int cap) { return o.value(QLatin1String(key)).toString().left(cap); };
    auto ix = [&o](const char *key, QComboBox *c, int fallback) {
        int v = o.value(QLatin1String(key)).toInt(fallback);
        return v >= 0 && v < c->count() ? v : fallback;
    };
    {
        QSignalBlocker a(channel_), b(direction_), c(id_), d(hex_), e(idMode_), f(frameType_), g(idFormat_),
            h(changedOnly_), timeBlock(timeFilter_), nameBlock(nameFilter_), lengthBlock(lengthFilter_);
        int ch = channel_->findText(text("channel", 128)), dir = direction_->findText(text("direction", 16));
        if (!workspaceManaged_)
            channel_->setCurrentIndex(ch < 0 ? 0 : ch);
        direction_->setCurrentIndex(dir < 0 ? 0 : dir);
        id_->setText(text("id", 512));
        hex_->setText(text("hex", 512));
        timeFilter_->setText(text("timePrefix", 24));
        nameFilter_->setText(text("messageName", 128));
        lengthFilter_->setText(text("length", 2));
        idMode_->setCurrentIndex(
            ix("idMode", idMode_, !o.contains("idMode") && !id_->text().isEmpty() ? 1 : 0));
        frameType_->setCurrentIndex(ix("frameType", frameType_, 0));
        idFormat_->setCurrentIndex(ix("idFormat", idFormat_, 0));
        changedOnly_->setChecked(o.value("changedOnly").toBool(false));
    }
    filterTimer_->stop();
    filtersChanged();
}
bool TracePanel::saveFilterPreset(const QString &name, bool replace) {
    const QString n = name.trimmed();
    filtersChanged();
    if (n.isEmpty() || n.size() > 32 || n.contains(QRegularExpression(QStringLiteral("[\r\n\t]"))) ||
        !proxy_->error().isEmpty() || (!savedPresets_.contains(n) && savedPresets_.size() >= 20) ||
        (!replace && savedPresets_.contains(n)))
        return false;
    savedPresets_.insert(n, filterConfig());
    refreshPresetList();
    presets_->setCurrentIndex(presets_->findData(n));
    emit configChanged();
    return true;
}
bool TracePanel::applyFilterPreset(const QString &name) {
    if (!savedPresets_.value(name).isObject())
        return false;
    applyFilterConfig(savedPresets_.value(name).toObject());
    presets_->setCurrentIndex(presets_->findData(name));
    return proxy_->error().isEmpty();
}
void TracePanel::refreshPresetList() {
    QSignalBlocker block(presets_);
    QString old = presets_->currentData().toString();
    presets_->clear();
    presets_->addItem(QStringLiteral("筛选预设"), QString());
    for (auto name : savedPresets_.keys())
        presets_->addItem(name, name);
    int i = presets_->findData(old);
    presets_->setCurrentIndex(i < 0 ? 0 : i);
}
void TracePanel::resetColumns() {
    auto *header = table_->horizontalHeader();
    QSignalBlocker b(header);
    nameColumnTouched_ = false;
    for (int i = 0; i < model_->columnCount(); ++i) {
        header->moveSection(header->visualIndex(i), i);
        table_->setColumnHidden(i, i == 12 || i == 13 || i == 14 ||
                                       (i >= 16 && i <= 20 && view_->currentIndex() == 0) ||
                                       (i == 21 && !model_->hasNames()));
        table_->setColumnWidth(i, TraceWidths[i]);
        columnWidths_[i] = TraceWidths[i];
    }
    // Keep model roles stable for linked views, CSV and saved layouts.
    const int order[] = {0,1,3,21,4,2,7,8,5,6};
    for (int pos=0;pos<10;++pos) header->moveSection(header->visualIndex(order[pos]),pos);
    updatePeriodColumns(view_->currentIndex() == 1);
    scheduleAdaptiveLayout();
    if (!restoringConfig_)
        emit configChanged();
}
void TracePanel::updatePeriodColumns(bool aggregate) {
    auto *h = table_->horizontalHeader();
    QSignalBlocker blocker(h);
    for (int c = 16; c <= 20; ++c)
        table_->setColumnHidden(c, !aggregate);
    table_->setColumnHidden(9, !aggregate);
    table_->setColumnHidden(15, false);
    if (aggregate) {
        const auto after = [h](int column, int anchor) {
            const int from = h->visualIndex(column), base = h->visualIndex(anchor);
            h->moveSection(from, base + (from > base ? 1 : 0));
        };
        after(9, 8);
        after(15, 9);
        int prior = 15;
        for (int c = 16; c <= 20; ++c) {
            after(c, prior);
            prior = c;
            table_->setColumnHidden(c, false);
        }
    } else {
        for (int c = 15; c <= 20; ++c)
            h->moveSection(h->visualIndex(c), h->count() - 1);
        h->moveSection(h->visualIndex(9), std::min(h->count() - 1, h->visualIndex(8) + 1));
        h->moveSection(h->visualIndex(15), std::min(h->count() - 1, h->visualIndex(8) + 1));
    }
    static_cast<TraceHeader *>(h)->alignFields();
}
void TracePanel::refreshColumnMenu() {
    columns_->clear();
    for (int c = 0; c < model_->columnCount(); ++c) {
        auto *a = columns_->addAction(model_->headerData(c, Qt::Horizontal, Qt::DisplayRole).toString());
        a->setCheckable(true);
        a->setChecked(!table_->isColumnHidden(c));
        a->setEnabled(!essentialColumn(c));
        connect(a, &QAction::toggled, this, [this, c](bool visible) {
            if (!essentialColumn(c)) {
                if (c == 21)
                    nameColumnTouched_ = true;
                table_->setColumnHidden(c, !visible);
                emit configChanged();
            }
        });
    }
    columns_->addSeparator();
    connect(columns_->addAction(QStringLiteral("恢复默认列布局")), &QAction::triggered, this,
            &TracePanel::resetColumns);
}
QJsonObject TracePanel::config() const {
    auto o = filterConfig();
    o["aggregate"] = view_->currentIndex() == 1;
    o["follow"] = follow_->isChecked();
    o["presets"] = savedPresets_;
    QJsonArray cols;
    auto *header = table_->horizontalHeader();
    for (int i = 0; i < model_->columnCount(); ++i) {
        int c = header->logicalIndex(i);
        cols.append(QJsonObject{{"index", c},
                                {"width", columnWidths_.value(c, TraceWidths[c])},
                                {"hidden", table_->isColumnHidden(c)}});
    }
    o["columns"] = cols;
    o["autoDbcNameColumn"] = !nameColumnTouched_;
    return o;
}
void TracePanel::applyConfig(const QJsonObject &o) {
    QScopedValueRollback<bool> restore(restoringConfig_, true);
    {
        QSignalBlocker a(view_), b(follow_);
        bool aggregate = o.value("aggregate").toBool(false);
        if ((view_->currentIndex() == 1) != aggregate) changeViewSort(aggregate);
        view_->setCurrentIndex(aggregate ? 1 : 0);
        model_->aggregate(aggregate);
        follow_->setChecked(o.value("follow").toBool(true));
    }
    savedPresets_ = QJsonObject();
    const auto incoming = o.value("presets").toObject();
    for (auto it = incoming.constBegin(); it != incoming.constEnd() && savedPresets_.size() < 20; ++it) {
        if (it.key().isEmpty() || it.key().size() > 32 ||
            it.key().contains(QRegularExpression(QStringLiteral("[\r\n\t]"))) || !it.value().isObject())
            continue;
        auto f = it.value().toObject();
        QJsonObject safe;
        for (const char *key : {"channel", "direction", "id", "hex", "timePrefix", "messageName", "length"})
            safe[key] = f.value(key).toString().left(512);
        for (const char *key : {"idMode", "frameType", "idFormat"})
            safe[key] = f.value(key).toInt(0);
        safe["changedOnly"] = f.value("changedOnly").toBool(false);
        TracePredicate test;
        if (test.set(safe["channel"].toString(), safe["direction"].toString(), safe["frameType"].toInt(),
                     safe["idFormat"].toInt(), safe["idMode"].toInt(), safe["id"].toString(),
                     safe["hex"].toString()))
            savedPresets_.insert(it.key(), safe);
    }
    refreshPresetList();
    auto *header = table_->horizontalHeader();
    {
        QSignalBlocker blocker(header);
        resetColumns();
        const auto cols = o.value("columns").toArray();
        QSet<int> seen;
        int pos = 0;
        for (const auto &v : cols) {
            auto c = v.toObject();
            const int id = c.value("index").toInt(-1);
            if (id < 0 || id >= model_->columnCount() || seen.contains(id))
                continue;
            seen.insert(id);
            if (id == 21)
                nameColumnTouched_ = !o.value("autoDbcNameColumn").toBool(false); // legacy keeps exact saved choice
            header->moveSection(header->visualIndex(id), pos++);
            columnWidths_[id] = qBound(32, c.value("width").toInt(TraceWidths[id]), 1200);
            table_->setColumnWidth(id, columnWidths_[id]);
            table_->setColumnHidden(id, id == 21 && !nameColumnTouched_ ? !model_->hasNames()
                                    : !essentialColumn(id) && c.value("hidden").toBool(false));
        }
    }
    scheduleAdaptiveLayout();
    setFrozen(false);
    if (view_->currentIndex() == 0 && follow_->isChecked() && header->sortIndicatorSection() != 0)
        table_->sortByColumn(0, Qt::AscendingOrder);
    applyFilterConfig(o);
}
bool TracePanel::exportVisibleCsv(const QString &path, QString *error) const {
    auto fail = [error](const QString &s) {
        if (error)
            *error = s;
        return false;
    };
    if (view_->currentIndex() == 1)
        return fail(QStringLiteral("汇总不是原始帧；请切换时间顺序。"));
    if (filterTimer_->isActive())
        return fail(QStringLiteral("筛选正在更新，请稍后重试。"));
    if (!proxy_->error().isEmpty())
        return fail(proxy_->error());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(QStringLiteral("文件已存在或无法创建：") + file.errorString());
    const auto timeCol = model_->externalTime() ? QByteArray("asc_time_ns") : QByteArray("pc_mono_ns");
    const QByteArray head = QByteArray("seq,") + timeCol +
                            ",capture_mono_ns,device_ns,source,source_seq,epoch,channel,"
                            "direction,id,fd,extended,brs,dlc,len,hex,note,dbc_name,esi\r\n";
    bool ok = file.write(head) == head.size();
    for (int r = 0; r < proxy_->rowCount() && ok; ++r) {
        const auto &e = model_->eventAt(proxy_->mapToSource(proxy_->index(r, 0)).row());
        QByteArrayList fields{QByteArray::number(e.seq),
                              QByteArray::number(e.monoNs),
                              QByteArray::number(e.captureMonoNs),
                              QByteArray::number(e.deviceTimestampNs),
                              csvText(e.sourceKey),
                              QByteArray::number(e.sourceSeq),
                              QByteArray::number(e.epoch),
                              csvText(e.channel),
                              csvText(direction(e)),
                              csvText(formatId(e.can.id)),
                              QByteArray::number(e.can.fd),
                              QByteArray::number(e.can.extended),
                              QByteArray::number(e.can.brs),
                              QByteArray::number(dlcForLen(e.can.data.size())),
                              QByteArray::number(e.can.data.size()),
                              csvText(hexText(e.can.data)),
                              csvText(e.note),
                              csvText(model_->messageName(e)),
                              QByteArray::number(e.can.esi)};
        QByteArray line = fields.join(',') + "\r\n";
        ok = file.write(line) == line.size();
    }
    const bool flushed = file.flush();
    if (!ok || !flushed) {
        QString reason = file.errorString();
        file.close();
        file.remove();
        return fail(reason);
    }
    file.close();
    return true;
}

TerminalPanel::TerminalPanel(EventHub *hub, Kind kind, QWidget *parent)
    : QWidget(parent), hub_(hub), kind_(kind) {
    setObjectName(kind == Kind::Console ? "consolePanel" : kind == Kind::Log ? "logPanel" : "uartPanel");
    auto *l = bodyLayout_ = new QVBoxLayout(this);
    l->setContentsMargins(5, 5, 5, 5);
    l->setSpacing(4);
    bindingBar_ = new QWidget(this);
    bindingBar_->setObjectName("terminalBindingBar");
    auto *bar = new QHBoxLayout(bindingBar_);
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(3);
    channel_ =
        choices(this, kind == Kind::Uart ? QStringList{QStringLiteral("COM7")}
                                         : QStringList{QStringLiteral("CAN0"), QStringLiteral("CAN1")});
    channel_->setEditable(true);
    channel_->setMinimumWidth(72);
    channel_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    channel_->setMinimumContentsLength(5);
    channel_->setFixedWidth(kind == Kind::Uart ? 136 : 72);
    channel_->setObjectName("terminalChannel");
    channel_->setAccessibleName(QStringLiteral("终端数据源"));
    bar->addWidget(channel_);
    if (kind != Kind::Uart) {
        rx_ = new QLineEdit(kind == Kind::Log ? "0x100" : "0x580", this);
        rx_->setObjectName("terminalRxId");
        rx_->setMinimumWidth(60);
        rx_->setMaximumWidth(108);
        rx_->setAccessibleName(QStringLiteral("接收 CAN ID"));
        rx_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        bar->addWidget(label(QStringLiteral("RX"), this));
        bar->addWidget(rx_, 1);
        if (kind == Kind::Console) {
            tx_ = new QLineEdit("0x581", this);
            tx_->setObjectName("consoleTxId");
            tx_->setMinimumWidth(60);
            tx_->setMaximumWidth(108);
            tx_->setAccessibleName(QStringLiteral("发送 CAN ID"));
            tx_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            bar->addWidget(label(QStringLiteral("TX"), this));
            bar->addWidget(tx_, 1);
        }
    }
    codec_ = choices(this, {QStringLiteral("UTF-8"), QStringLiteral("Latin-1")});
    codec_->setObjectName("terminalCodec");
    framing_ = choices(this, {QStringLiteral("CRLF"), QStringLiteral("LF"), QStringLiteral("按片")});
    framing_->setObjectName("terminalFraming");
    framing_->setCurrentIndex(kind == Kind::Uart ? 1 : 0);
    bar->addStretch();
    l->addWidget(bindingBar_);
    codec_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    codec_->setMinimumContentsLength(5);
    framing_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    framing_->setMinimumContentsLength(4);
    hex_ = new QCheckBox(QStringLiteral("HEX"), this);
    hex_->setObjectName("terminalHex");
    auto *settings = settingsButton_ = new QPushButton(QStringLiteral("视图"), this);
    settings->setObjectName("terminalViewSettings");
    secondaryButton(settings, QStringLiteral("settings"));
    settings->setText({});
    settings->setAccessibleName(QStringLiteral("终端视图设置"));
    settings->setFixedWidth(38);
    settings->setToolTip(QStringLiteral("视图设置：解码、分帧、超时、RX 格式、复制和保存视图"));
    auto *menu = settingsMenu_ = new QMenu(settings);
    settings->setMenu(menu);
    // Secondary controls stay accessible via a compact settings popup, avoiding a
    // wide multi-button row and preserving data height on 1366×768 screens.
    auto *settingsWidget = settingsBody_ = new QWidget(menu);
    settingsWidget->setObjectName("terminalSettingsBody");
    auto *settingsLayout = settingsLayout_ = new QVBoxLayout(settingsWidget);
    settingsLayout->setContentsMargins(6, 6, 6, 6);
    auto *decodeRow = new QHBoxLayout;
    decodeRow->addWidget(label(QStringLiteral("解码 / 分帧"), settingsWidget));
    decodeRow->addWidget(codec_);
    decodeRow->addWidget(framing_);
    settingsLayout->addLayout(decodeRow);
    auto *clear = new QPushButton(QStringLiteral("清显示"), settingsWidget);
    clear->setObjectName("terminalClear");
    auto *tools = new QHBoxLayout;
    follow_ = new QCheckBox(QStringLiteral("跟随"), this);
    follow_->setObjectName("terminalFollow");
    follow_->setChecked(true);
    timeout_ = new QSpinBox(this);
    timeout_->setObjectName("terminalTimeout");
    timeout_->setRange(0, 60000);
    timeout_->setSingleStep(250);
    timeout_->setValue(1500);
    timeout_->setSuffix(QStringLiteral(" ms"));
    timeout_->setSpecialValueText(QStringLiteral("不限时"));
    timeout_->setToolTip(QStringLiteral("未收到后续分片时，标记并显示未完结数据；回放禁用超时"));
    auto *copy = new QPushButton(QStringLiteral("复制"), this);
    copy->setObjectName("terminalCopy");
    auto *save = new QPushButton(QStringLiteral("保存视图"), this);
    save->setObjectName("terminalSaveView");
    follow_->setToolTip(QStringLiteral("跟随最新数据；手动滚动暂停跟随"));
    tools->addWidget(label(QStringLiteral("行超时"), settingsWidget));
    tools->addWidget(timeout_);
    settingsLayout->addLayout(tools);
    if (kind != Kind::Uart) {
        auto *receiveFormat = new QHBoxLayout;
        rxIdFormat_ = choices(settingsWidget, {QStringLiteral("任意 ID 格式"), QStringLiteral("标准帧"),
                                               QStringLiteral("扩展帧")});
        rxIdFormat_->setObjectName("terminalRxIdFormat");
        rxFrameFormat_ = choices(settingsWidget, {QStringLiteral("任意帧类型"), QStringLiteral("Classic CAN"),
                                                  QStringLiteral("CAN FD")});
        rxFrameFormat_->setObjectName("terminalRxFrameFormat");
        receiveFormat->addWidget(label(QStringLiteral("RX"), settingsWidget));
        receiveFormat->addWidget(rxIdFormat_);
        receiveFormat->addWidget(rxFrameFormat_);
        settingsLayout->addLayout(receiveFormat);
    }
    auto *commands = new QHBoxLayout;
    commands->addWidget(copy);
    commands->addWidget(save);
    commands->addWidget(clear);
    settingsLayout->addLayout(commands);
    auto *settingsAction = new QWidgetAction(menu);
    settingsAction->setDefaultWidget(settingsWidget);
    menu->addAction(settingsAction);
    menu->addSeparator();
    auto *highlightMenuAction = menu->addAction(QStringLiteral("关键词高亮规则…"), this,
                                                 &TerminalPanel::showHighlightRules);
    highlightMenuAction->setObjectName("terminalHighlightMenuAction");
    connect(copy, &QPushButton::clicked, this, &TerminalPanel::copySelection);
    connect(save, &QPushButton::clicked, this, &TerminalPanel::saveView);
    filter_ = new QLineEdit(this);
    filter_->setObjectName("terminalFilter");
    filter_->setPlaceholderText(QStringLiteral("筛选 / 查找"));
    filter_->setClearButtonEnabled(true);
    filterRow_ = new QWidget(this);
    filterRow_->setObjectName("terminalFilterRow");
    filterRowLayout_ = new QHBoxLayout(filterRow_);
    filterRowLayout_->setContentsMargins(0,0,0,0);
    filterRowLayout_->setSpacing(3);
    filterBar_ = new QWidget(filterRow_);
    filterBar_->setObjectName("terminalFilterControls");
    auto *filterBar = new QHBoxLayout(filterBar_);
    filterBar->setContentsMargins(0, 0, 0, 0);
    filterBar->setSpacing(3);
    filter_->setMinimumWidth(60);
    filter_->setAccessibleName(QStringLiteral("筛选 / 查找终端内容"));
    filterBar->addWidget(filter_, 1);
    auto *next = new QPushButton(QStringLiteral("下一项"), this);
    next->setObjectName("terminalNext");
    secondaryButton(next, QStringLiteral("next"));
    next->setText(QString());
    next->setAccessibleName(QStringLiteral("下一项"));
    next->setToolTip(QStringLiteral("查找下一项（回车）"));
    next->setFixedWidth(30);
    filterBar->addWidget(hex_);
    filterBar->addWidget(follow_);
    filterBar->addWidget(next);
    highlightButton_ = new QPushButton(QStringLiteral("Aa"), this);
    highlightButton_->setObjectName("terminalHighlightRules");
    theme::setRole(highlightButton_, "tool");
    highlightButton_->setFixedWidth(30);
    highlightButton_->setAccessibleName(QStringLiteral("关键词高亮规则"));
    filterBar->addWidget(highlightButton_);
    connect(highlightButton_, &QPushButton::clicked, this, [this] {
        if(settingsMenu_->isVisible())settingsMenu_->close();
        showHighlightRules();
    });
    filterRowLayout_->addWidget(filterBar_,1);
    filterRowLayout_->addWidget(settings);
    l->addWidget(filterRow_);
    connect(settingsMenu_, &QMenu::aboutToHide, this, &TerminalPanel::queueCompactPresentation);
    connect(next, &QPushButton::clicked, this, &TerminalPanel::nextMatch);
    connect(filter_, &QLineEdit::returnPressed, this, &TerminalPanel::nextMatch);
    filterTimer_ = new QTimer(this);
    filterTimer_->setSingleShot(true);
    filterTimer_->setInterval(120);
    connect(filter_, &QLineEdit::textChanged, this, [this]{ updateCompactIndicator(); });
    connect(filterTimer_, &QTimer::timeout, this, [this] {
        applyViewFilter();
        emit configChanged();
    });
    lines_ = new QListWidget(this);
    lines_->setObjectName("terminalLines");
    lines_->setUniformItemSizes(false);
    // Only selected rows and explicit highlight rules should have a fill.
    lines_->setAlternatingRowColors(false);
    highlightDelegate_ = new TerminalHighlightDelegate(lines_);
    lines_->setItemDelegate(highlightDelegate_);
    highlightDelegate_->setRules(TerminalHighlightEngine::defaults());
    updateHighlightPresentation();
    lines_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    lines_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    lines_->setWordWrap(true);
    lines_->setResizeMode(QListView::Adjust);
    lines_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lines_->setTextElideMode(Qt::ElideRight);
    lines_->setToolTip(
        kind == Kind::Uart
            ? QStringLiteral("点击保留精确 UART 源事件，回车明确查询附近 CAN；附近时间不等于同一帧或因果。")
            : QStringLiteral("点击选择末原始分片；回车精确定位 CAN，右键选择首片/其他分片或复制原始 HEX。"));
    lines_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(lines_, &QWidget::customContextMenuRequested, this, &TerminalPanel::terminalContextMenu);
    lines_->setMinimumHeight(38);
    lines_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    dataHost_ = new QWidget(this);
    dataHost_->setObjectName("terminalDataHost");
    dataLayout_ = new QHBoxLayout(dataHost_);
    dataLayout_->setContentsMargins(0,0,0,0);
    dataLayout_->setSpacing(3);
    dataLayout_->addWidget(lines_,1);
    l->addWidget(dataHost_, 1);
    pending_ = elidingStatusLabel(QStringLiteral("等待数据"), this);
    pending_->setObjectName("terminalPending");
    pending_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    l->addWidget(pending_);
    if (kind == Kind::Console) {
        auto *flags = new QHBoxLayout;
        fd_ = new QCheckBox("FD", this);
        fd_->setObjectName("consoleFd");
        fd_->setChecked(true);
        extended_ = new QCheckBox("EXT", this);
        extended_->setObjectName("consoleExtended");
        brs_ = new QCheckBox("BRS", this);
        brs_->setObjectName("consoleBrs");
        flags->addWidget(fd_);
        flags->addWidget(extended_);
        flags->addWidget(brs_);
        flags->addWidget(label(QStringLiteral("每帧 ≤8B / CRLF"), settingsWidget));
        flags->addStretch();
        settingsLayout->addLayout(flags);
        commandRow_ = new QWidget(this);
        commandRow_->setObjectName("terminalCommandRow");
        auto *cmd = new QHBoxLayout(commandRow_);
        cmd->setContentsMargins(0,0,0,0);
        cmd->setSpacing(3);
        input_ = new QLineEdit(this);
        input_->setObjectName("consoleCommand");
        input_->setPlaceholderText(QStringLiteral("输入命令，回车发送（CRLF）"));
        input_->setMinimumWidth(65);
        send_ = new QPushButton(QStringLiteral("仿真发送"), this);
        send_->setObjectName("consoleSend");
        cmd->addWidget(input_, 1);
        cmd->addWidget(send_);
        l->addWidget(commandRow_);
        connect(send_, &QPushButton::clicked, this, &TerminalPanel::sendCommand);
        connect(input_, &QLineEdit::returnPressed, this, &TerminalPanel::sendCommand);
        connect(fd_, &QCheckBox::toggled, this, [this](bool on) {
            brs_->setEnabled(on);
            if (!on) {
                QSignalBlocker b(brs_);
                brs_->setChecked(false);
            }
            emit configChanged();
        });
        connect(brs_, &QCheckBox::toggled, this, [this] { emit configChanged(); });
        connect(extended_, &QCheckBox::toggled, this, [this] { emit configChanged(); });
    }
    state_ = kind == Kind::Console ? elidingStatusLabel(QString(), this) : label(QString(), this);
    state_->setObjectName("terminalState");
    if (kind == Kind::Console) {
        state_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        l->addWidget(state_);
    } else {
        theme::setRole(state_, QStringLiteral("pill"));
        state_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
        bar->addWidget(state_);
    }
    connect(lines_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *i, QListWidgetItem *) {
        if (!i) {
            focusedFragmentSeq_ = 0;
            lastNotifiedItem_ = nullptr;
            refreshPending();
            return;
        }
        notifyLineSelection(i);
    });
    connect(lines_, &QListWidget::itemClicked, this, [this](QListWidgetItem *i) {
        // Explicit clicking after programmatic fragment focus resets to the
        // actual last fragment of the displayed line.
        if (i != lastNotifiedItem_ ||
            focusedFragmentSeq_ != i->data(Qt::UserRole + 3).value<TerminalLine>().lastSeq)
            notifyLineSelection(i);
    });
    auto cfg = [this] {
        rebuild();
        emit configChanged();
    };
    connect(channel_, &QComboBox::currentTextChanged, this, cfg);
    if (rxIdFormat_)
        connect(rxIdFormat_, &QComboBox::currentTextChanged, this, cfg);
    if (rxFrameFormat_)
        connect(rxFrameFormat_, &QComboBox::currentTextChanged, this, cfg);
    connect(codec_, &QComboBox::currentTextChanged, this, cfg);
    connect(framing_, &QComboBox::currentTextChanged, this, cfg);
    connect(hex_, &QCheckBox::toggled, this, cfg);
    connect(filter_, &QLineEdit::textChanged, this, [this] { filterTimer_->start(); });
    // A native popup can retain focus until its editors are reparented on
    // resize. Commit an ID edit when closing it, then ignore delayed focus
    // notifications so they cannot rebuild the list and clear a later pick.
    const auto applyEditedIds = [this, cfg] {
        if ((rx_ && rx_->isModified()) || (tx_ && tx_->isModified()))
            cfg();
    };
    for (auto *editor : {rx_, tx_})
        if (editor) connect(editor, &QLineEdit::editingFinished, this, applyEditedIds);
    connect(settingsMenu_, &QMenu::aboutToHide, this, applyEditedIds);
    connect(clear, &QPushButton::clicked, this, [this] {
        QSignalBlocker blocked(lines_);
        focusedFragmentSeq_ = 0;
        lastNotifiedItem_ = nullptr;
        ++lineGeneration_;
        linkFeedback_.clear();
        lines_->clear();
        streams_.clear();
        viewBytes_ = 0;
        rolledLines_ = 0;
        partialCount_ = 0;
        sourceGapCount_ = 0;
        sourceProgress_.clear();
        setElidingStatus(pending_, QStringLiteral("显示已清；原始记录保留"));
        pending_->setToolTip(pending_->text());
    });
    connect(hub_, &EventHub::eventBatch, this, &TerminalPanel::ingest);
    connect(hub_, &EventHub::reset, this, &TerminalPanel::rebuild);
    connect(hub_, &EventHub::stateChanged, this, &TerminalPanel::updateState);
    arrivalClock_.start();
    timeoutTimer_ = new QTimer(this);
    timeoutTimer_->setInterval(250);
    connect(timeoutTimer_, &QTimer::timeout, this, &TerminalPanel::flushTimeouts);
    timeoutTimer_->start();
    connect(follow_, &QCheckBox::toggled, this, [this](bool on) {
        updateCompactIndicator();
        if (on)
            followLatest();
        emit configChanged();
    });
    connect(lines_->verticalScrollBar(), &QScrollBar::sliderPressed, this,
            [this] { follow_->setChecked(false); });
    connect(lines_->verticalScrollBar(), &QScrollBar::actionTriggered, this, [this](int) {
        if (!autoScrolling_)
            follow_->setChecked(false);
    });
    connect(timeout_, qOverload<int>(&QSpinBox::valueChanged), this, [this] { emit configChanged(); });
    auto *copyAction = new QAction(this);
    copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setShortcutContext(Qt::WidgetShortcut);
    lines_->addAction(copyAction);
    connect(copyAction, &QAction::triggered, this, &TerminalPanel::copySelection);
    auto *revealAction = new QAction(
        kind == Kind::Uart ? QStringLiteral("查看附近 CAN") : QStringLiteral("定位末原始分片"), this);
    revealAction->setObjectName("terminalRevealAction");
    revealAction->setShortcut(QKeySequence(Qt::Key_Return));
    revealAction->setShortcutContext(Qt::WidgetShortcut);
    lines_->addAction(revealAction);
    connect(revealAction, &QAction::triggered, this, [this] {
        if (kind_ == Kind::Uart)
            requestNearbyCurrent();
        else
            requestRevealCurrent();
    });
    auto *enterAction = new QAction(this);
    enterAction->setShortcut(QKeySequence(Qt::Key_Enter));
    enterAction->setShortcutContext(Qt::WidgetShortcut);
    lines_->addAction(enterAction);
    connect(enterAction, &QAction::triggered, revealAction, &QAction::trigger);
    for(auto *field:{rx_,tx_,filter_})if(field)field->installEventFilter(this);
    rebuild();
    updateState();
}
TerminalPanel::~TerminalPanel() {
    // Closing a popup during QWidget's base destructor must not run a
    // derived callback that accesses already-destroyed adaptive state.
    if(settingsMenu_)disconnect(settingsMenu_,nullptr,this,nullptr);
    if(observedSourcePane_)observedSourcePane_->removeEventFilter(this);
    if(observedViewport_)observedViewport_->removeEventFilter(this);
    if(uartCommandButton_)uartCommandButton_->removeEventFilter(this);
    for(auto *field:{rx_,tx_,filter_})if(field)field->removeEventFilter(this);
}
bool TerminalPanel::acceptsWorkspaceEvent(const RawEvent &e) const {
    if (!workspaceManaged_)
        return true;
    if (workspaceChannel_.isEmpty() || e.channel != workspaceChannel_ || e.serial != (kind_ == Kind::Uart))
        return false;
    if (workspaceReplay_)
        return hub_->replayMode();
    if (hub_->replayMode() || !workspaceHadSession_ || !workspaceEpoch_ || e.epoch != workspaceEpoch_)
        return false;
    if (kind_ == Kind::Uart)
        return e.serial && !e.tx && e.sourceKey == QStringLiteral("serial/") + workspaceChannel_;
    return !e.serial && e.sourceKey == QStringLiteral("physical/") + workspaceChannel_ +
                                          (e.tx ? QStringLiteral("/tx") : QStringLiteral("/rx"));
}
bool TerminalPanel::managedCanSend() const {
    return !workspaceManaged_ ||
        (kind_ == Kind::Console && !workspaceChannel_.isEmpty() && workspaceOnline_ && !workspaceReplay_ &&
         workspaceGeneration_ && !hub_->isMockRunning() && !hub_->replayMode() && hub_->externalCanTxMode() &&
         hub_->txArmed() && hub_->externalCanGeneration() == workspaceGeneration_ &&
         hub_->externalCanChannels().contains(workspaceChannel_));
}
void TerminalPanel::setOuterBindingHeader(bool provided) {
    if (outerBindingHeader_ == provided)
        return;
    outerBindingHeader_ = provided;
    updateBindingPresentation();
}
void TerminalPanel::updateBindingPresentation() {
    const bool outerOwnsSource = workspaceManaged_ && outerBindingHeader_;
    const auto show = [](QWidget *widget, bool visible) {
        if (widget->isHidden() == visible)
            widget->setVisible(visible);
    };
    show(channel_, !outerOwnsSource);
    show(state_, !outerOwnsSource);
    show(bindingBar_, !outerOwnsSource || kind_ != Kind::Uart);
    queueCompactPresentation();
}
void TerminalPanel::setWorkspaceUartCommandRow(QWidget *row,QPushButton *send) {
    if(kind_!=Kind::Uart)return;
    if(uartCommandButton_)uartCommandButton_->removeEventFilter(this);
    uartCommandRow_=row;uartCommandButton_=send;
    if(send)send->installEventFilter(this);
    queueCompactPresentation();
}
void TerminalPanel::queueCompactPresentation() {
    if(compactUpdateQueued_)return;
    compactUpdateQueued_=true;
    QTimer::singleShot(0,this,[this]{
        compactUpdateQueued_=false;
        updateCompactPresentation();
    });
}
bool TerminalPanel::eventFilter(QObject *watched,QEvent *event) {
    if(watched==observedSourcePane_.data()||watched==observedViewport_.data()||watched==uartCommandButton_.data())
        if(event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest||
           event->type()==QEvent::Show||event->type()==QEvent::EnabledChange)
            queueCompactPresentation();
    if((watched==rx_||watched==tx_||watched==filter_)&&event->type()==QEvent::FocusOut)queueCompactPresentation();
    return QWidget::eventFilter(watched,event);
}
void TerminalPanel::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    queueCompactPresentation();
}
void TerminalPanel::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    const auto type = event->type();
    if (highlightDelegate_ && (type == QEvent::FontChange || type == QEvent::ApplicationFontChange ||
        type == QEvent::StyleChange || type == QEvent::ParentChange || type == QEvent::PaletteChange ||
        type == QEvent::ScreenChangeInternal || type == QEvent::LayoutDirectionChange))
        highlightDelegate_->clearWrapCache();
    if (type == QEvent::FontChange || type == QEvent::StyleChange || type == QEvent::ParentChange)
        queueCompactPresentation();
}
void TerminalPanel::updateCompactCommandPresentation() {
    // The outer SourcePane still shows the real safety state. Never cache a
    // draft or alter a send button's enabled state. Once authorized the real
    // original editor is always shown, even at the smallest viewport.
    const auto apply=[this](QWidget *row,QPushButton *button,bool authorized){
        if(!row||!button)return;
        const bool visible=!compactData_||authorized||button->isEnabled();
        if(row->isHidden()==visible){
            if(!visible&&row->isAncestorOf(QApplication::focusWidget()))settingsButton_->setFocus(Qt::OtherFocusReason);
            row->setVisible(visible);
        }
    };
    apply(commandRow_,send_,managedCanSend());
    apply(uartCommandRow_,uartCommandButton_,false);
}
void TerminalPanel::updateCompactIndicator() {
    if(!settingsButton_)return;
    const bool active=filter_&&!filter_->text().isEmpty();
    const QString iconName=compactData_&&active?QStringLiteral("filter"):QStringLiteral("settings");
    if(settingsButton_->property("rdTraceIcon").toString()!=iconName){
        settingsButton_->setProperty("rdTraceIcon",iconName);
        settingsButton_->setIcon(theme::icon(iconName));
    }
    QString detail=QStringLiteral("终端视图设置：RX/TX ID、筛选、HEX、跟随、查找下一项、关键词高亮、解码和状态计数");
    if(active)detail+=QStringLiteral("\n筛选已启用：%1").arg(filter_->text().left(120));
    if(follow_&&!follow_->isChecked())detail+=QStringLiteral("\n跟随已暂停");
    if(compactData_)detail+=QStringLiteral("\n紧凑显示：完整设置在此；发送权限未改变");
    settingsButton_->setToolTip(QStringLiteral("<qt>%1</qt>").arg(detail.toHtmlEscaped().replace(QLatin1Char('\n'),QStringLiteral("<br>"))));
    settingsButton_->setAccessibleName(active?QStringLiteral("终端视图设置（筛选已启用）"):QStringLiteral("终端视图设置"));
    settingsButton_->setAccessibleDescription(detail);
}
void TerminalPanel::updateCompactPresentation() {
    if(!bodyLayout_||!settingsMenu_||!filterBar_||!pending_)return;
    // Free-canvas body widgets can be larger than their scroll viewport. Use
    // the actual pinned SourcePane/viewport allocation, rather than content's minimum size.
    QWidget *pane=nullptr,*viewport=nullptr;
    for(auto *p=parentWidget();p;p=p->parentWidget()){
        if(auto *scroll=qobject_cast<QScrollArea*>(p);scroll&&scroll->objectName()=="sourceBodyScroll")
            viewport=scroll->viewport();
        if(qobject_cast<SourcePane*>(p)){pane=p;break;}
    }
    auto observe=[&](QPointer<QWidget> &old,QWidget *current){
        if(old==current)return;
        if(old)old->removeEventFilter(this);
        old=current;if(old)old->installEventFilter(this);
    };
    observe(observedSourcePane_,pane);observe(observedViewport_,viewport);
    QSize available=size();
    if(pane&&viewport)available=viewport->size();
    else if(pane){
        const auto *header=pane->findChild<QWidget*>("sourcePaneHeader",Qt::FindDirectChildrenOnly);
        const int headerHeight=header&&!header->isHidden()?header->height():0;
        available=QSize(pane->width()-6,pane->height()-headerHeight-8);
    }
    // Size against actual ordinary rows, leaving room for two short data rows.
    const auto hint=[](QWidget *widget){
        if(!widget)return QSize(0,0);
        const auto minimum=widget->minimumSizeHint();
        return QSize(qMax(0,minimum.width()),qMax(minimum.height(),widget->sizeHint().height()));
    };
    int chrome=10,normalRows=1,normalWidth=0;
    auto add=[&](const QSize &row){chrome+=qMax(0,row.height());normalWidth=qMax(normalWidth,row.width());++normalRows;};
    if(kind_!=Kind::Uart)add(hint(bindingBar_));
    const auto filterHint=hint(filterBar_),settingsHint=hint(settingsButton_);
    add(QSize(filterHint.width()+settingsHint.width()+3,qMax(filterHint.height(),settingsHint.height())));
    add(QSize(0,hint(pending_).height())); // this label deliberately elides at ordinary widths
    if(commandRow_)add(hint(commandRow_));
    if(uartCommandRow_)add(hint(uartCommandRow_));
    chrome+=4*(normalRows-1);
    const int h=qMax(175,chrome+qMax(40,lines_->fontMetrics().height()*2+6));
    const int w=qMax(330,normalWidth+10);
    if(!compactData_){ordinaryHeight_=h;ordinaryWidth_=w;}
    const int enterHeight=compactData_?qMax(h,ordinaryHeight_)+12:h;
    const int enterWidth=compactData_?qMax(w,ordinaryWidth_)+12:w;
    const bool desired=workspaceManaged_&&outerBindingHeader_&&pane&&
        (available.height()<enterHeight||available.width()<enterWidth);
    // Never reparent controls out from under an open popup/editor.
    auto *editing=QApplication::focusWidget();
    const bool activeEditor=desired&&!compactData_&&(editing==rx_||editing==tx_||editing==filter_)&&editing;
    if(desired==compactData_||settingsMenu_->isVisible()||activeEditor){
        updateCompactCommandPresentation();return;
    }
    QPointer<QWidget> focused=QApplication::focusWidget();
    const QPersistentModelIndex anchor(lines_->indexAt(QPoint(2,2)));
    const int offset=anchor.isValid()?lines_->visualRect(anchor).top():0;
    const int scroll=lines_->verticalScrollBar()->value();
    const auto scene=lineGeneration_;
    compactData_=desired;
    setProperty("terminalDataCompact",compactData_);
    if(auto *duplicate=settingsMenu_->findChild<QAction*>("terminalHighlightMenuAction"))
        duplicate->setVisible(!compactData_);
    if(compactData_){
        if(kind_!=Kind::Uart){bodyLayout_->removeWidget(bindingBar_);settingsLayout_->insertWidget(0,bindingBar_);bindingBar_->show();}
        filterRowLayout_->removeWidget(filterBar_);settingsLayout_->insertWidget(kind_==Kind::Uart?0:1,filterBar_);filterBar_->show();
        bodyLayout_->removeWidget(pending_);settingsLayout_->insertWidget(kind_==Kind::Uart?1:2,pending_);pending_->show();
        filterRowLayout_->removeWidget(settingsButton_);dataLayout_->addWidget(settingsButton_,0,Qt::AlignTop);settingsButton_->show();
        filterRow_->hide();
        bodyLayout_->setContentsMargins(3,2,3,2);bodyLayout_->setSpacing(2);
    }else{
        if(kind_!=Kind::Uart){settingsLayout_->removeWidget(bindingBar_);bodyLayout_->insertWidget(0,bindingBar_);bindingBar_->show();}
        settingsLayout_->removeWidget(filterBar_);filterRowLayout_->insertWidget(0,filterBar_,1);filterBar_->show();
        settingsLayout_->removeWidget(pending_);bodyLayout_->insertWidget(bodyLayout_->indexOf(dataHost_)+1,pending_);pending_->show();
        dataLayout_->removeWidget(settingsButton_);filterRowLayout_->addWidget(settingsButton_);settingsButton_->show();filterRow_->show();
        bodyLayout_->setContentsMargins(5,5,5,5);bodyLayout_->setSpacing(4);
    }
    // No model rebuild, new subscription, or configChanged emission on resize.
    updateBindingPresentation();
    updateCompactCommandPresentation();
    updateCompactIndicator();
    // QWidgetAction/QMenu cache popup geometry. Moving rows while closed
    // must invalidate that cache before the first next open.
    settingsLayout_->invalidate();
    settingsBody_->adjustSize();
    if(auto *action=settingsMenu_->findChild<QWidgetAction*>();action&&action->isVisible()){
        action->setVisible(false);action->setVisible(true);
    }
    settingsMenu_->updateGeometry();
    settingsBody_->updateGeometry();bodyLayout_->invalidate();updateGeometry();
    if(focused&&isAncestorOf(focused)){
        if(focused->isVisible()&&focused->isEnabled())focused->setFocus(Qt::OtherFocusReason);
        else settingsButton_->setFocus(Qt::OtherFocusReason);
    }
    QTimer::singleShot(0,this,[this,anchor,offset,scroll,scene]{
        if(scene!=lineGeneration_)return;
        if(follow_->isChecked()){followLatest();return;}
        QScopedValueRollback<bool> guard(autoScrolling_,true);
        if(anchor.isValid()){
            lines_->scrollToItem(lines_->item(anchor.row()),QAbstractItemView::PositionAtTop);
            if(lines_->verticalScrollMode()==QAbstractItemView::ScrollPerPixel)
                lines_->verticalScrollBar()->setValue(lines_->verticalScrollBar()->value()-offset);
        }else lines_->verticalScrollBar()->setValue(scroll);
    });
}
void TerminalPanel::enforceWorkspaceChannel() {
    if (!workspaceManaged_)
        return;
    const auto text = workspaceChannel_.isEmpty() ? QStringLiteral("未绑定") : workspaceChannel_;
    if (channel_->isEditable() || channel_->count() != 1 || channel_->currentText() != text) {
        QSignalBlocker b(channel_);
        channel_->setEditable(false);
        channel_->clear();
        channel_->addItem(text);
        channel_->setCurrentIndex(0);
    }
    channel_->setEnabled(false);
}
// Stage only the suffix that can survive both display limits. Parsing and
// live trigger delivery still see every event, even on very large snapshots.
struct TerminalPanel::LineBatch {
    struct Row {
        TerminalLine line;
        QString full;
        QByteArray preview;
        bool truncated;
        int payloadStart, payloadVisible;
        qint64 cost;
    };
    QList<Row> rows;
    qint64 bytes = 0;
    quint64 dropped = 0;
};

void TerminalPanel::setWorkspaceBinding(const QString &channel, bool online, quint64 generation, bool replaySource) {
    const bool validCan = channel == "CAN0" || channel == "CAN1";
    const bool validUart = !channel.isEmpty() && channel.size() <= 128 && channel.trimmed() == channel &&
                          std::none_of(channel.cbegin(), channel.cend(), [](QChar c) {
                              return c.category() == QChar::Other_Control;
                          }) &&
                          (replaySource || (channel.startsWith(QStringLiteral("SERIAL:")) && channel.size() > 7));
    const QString target = (kind_ == Kind::Uart ? validUart : validCan) ? channel : QString();
    const bool newIdentity = !workspaceManaged_ || target != workspaceChannel_ || workspaceReplay_ != replaySource;
    const quint64 epoch = kind_ == Kind::Uart ? hub_->externalSerialEpoch(target) : hub_->externalCanGeneration();
    const bool active = !target.isEmpty() && !replaySource && online && generation && epoch &&
                        !hub_->replayMode() &&
                        (kind_ == Kind::Uart || (generation == epoch && hub_->externalCanChannels().contains(target)));
    const bool newSession = active && (!workspaceHadSession_ || workspaceGeneration_ != generation || workspaceEpoch_ != epoch);
    if (!newIdentity && !newSession && workspaceOnline_ == active)
        return;
    workspaceManaged_ = true;
    workspaceChannel_ = target;
    workspaceReplay_ = replaySource;
    workspaceOnline_ = active;
    if (newIdentity || newSession) {
        workspaceHadSession_ = false;
        workspaceGeneration_ = workspaceEpoch_ = 0;
    }
    if (active) {
        workspaceHadSession_ = true;
        workspaceGeneration_ = generation;
        workspaceEpoch_ = epoch;
    }
    ++workspaceBindingRevision_;
    ++lineGeneration_;
    if (input_)
        input_->clear();
    enforceWorkspaceChannel();
    updateBindingPresentation();
    if (newIdentity || newSession)
        rebuild();
    else {
        // Finish retained partial text visibly, never as new live trigger input.
        if (!active && workspaceHadSession_ && !workspaceReplay_) {
            QScopedValueRollback<bool> rebuilding(rebuilding_, true);
            LineBatch output;
            for (auto it = streams_.begin(); it != streams_.end(); ++it) {
                const auto &st = it.value();
                if (!st.pending.isEmpty())
                    appendLine(output, st.lastEvent, direction(st.lastEvent), st.pending, st.lastSeq, true,
                               st.fragments, QStringLiteral("数据源已断开"), st.firstNs);
            }
            streams_.clear();
            publishLines(output);
            refreshPending();
        }
        updateState();
    }
    emit configChanged();
}
void TerminalPanel::resetWorkspaceConfiguration() {
    {
        QSignalBlocker panel(this);
        setWorkspaceBinding({}, false);
        filterTimer_->stop();
        if (input_)
            input_->clear();
        QJsonObject defaults{{"framing", kind_ == Kind::Uart ? 1 : 0},
                             {"codec", 0}, {"hex", false}, {"filter", ""},
                             {"follow", true}, {"timeoutMs", 1500},
                             {"rxIdFormat", 0}, {"rxFrameFormat", 0}};
        if (kind_ != Kind::Uart)
            defaults["rx"] = kind_ == Kind::Log ? QStringLiteral("0x100") : QStringLiteral("0x580");
        if (kind_ == Kind::Console) {
            defaults["tx"] = QStringLiteral("0x581");
            defaults["fd"] = true;
            defaults["extended"] = false;
            defaults["brs"] = false;
        }
        applyConfig(defaults);
        filterTimer_->stop();
    }
    emit configChanged();
}
void TerminalPanel::setChannel(const QString &ch) {
    if (workspaceManaged_) {
        enforceWorkspaceChannel();
        return;
    }
    choose(channel_, ch);
}
CanRxFilter TerminalPanel::currentRxFilter() const {
    CanRxFilter f;
    if (!rx_)
        return f;
    f.channel = workspaceManaged_ ? workspaceChannel_ : channel_->currentText();
    f.idFormat = rxIdFormat_ ? rxIdFormat_->currentIndex() : 0;
    f.frameFormat = rxFrameFormat_ ? rxFrameFormat_->currentIndex() : 0;
    f.valid = (f.channel == "CAN0" || f.channel == "CAN1") && parseId(rx_->text(), &f.id) &&
              (f.idFormat != 1 || f.id <= 0x7ff);
    return f;
}
bool TerminalPanel::passiveLogSubscription(CanRxFilter *out) const {
    if (kind_ != Kind::Log || !appliedRx_.valid || !out ||
        (workspaceManaged_ && (workspaceChannel_.isEmpty() ||
         (!workspaceHadSession_ && !workspaceReplay_) || (hub_->replayMode() != workspaceReplay_))))
        return false;
    *out = appliedRx_;
    return true;
}
bool TerminalPanel::refreshConfig() {
    quint32 id = 0;
    bool ok = !rx_ || currentRxFilter().valid;
    const QString rxStyle =
        ok || (workspaceManaged_ && workspaceChannel_.isEmpty())
            ? QString() : QStringLiteral("border:1px solid %1;").arg(theme::color(theme::Tone::Danger).name());
    if (rx_ && rx_->styleSheet() != rxStyle)
        rx_->setStyleSheet(rxStyle);
    bool txok = !tx_ || parseId(tx_->text(), &id);
    const QString txStyle =
        txok ? QString()
             : QStringLiteral("border:1px solid %1;").arg(theme::color(theme::Tone::Danger).name());
    if (tx_ && tx_->styleSheet() != txStyle)
        tx_->setStyleSheet(txStyle);
    return ok && txok;
}
void TerminalPanel::rebuild() {
    enforceWorkspaceChannel();
    QSignalBlocker b(lines_);
    rebuilding_ = true;
    focusedFragmentSeq_ = 0;
    lastNotifiedItem_ = nullptr;
    ++lineGeneration_;
    linkFeedback_.clear();
    streams_.clear();
    lines_->clear();
    viewBytes_ = 0;
    rolledLines_ = 0;
    partialCount_ = 0;
    sourceGapCount_ = 0;
    sourceProgress_.clear();
    highestSeenSeq_ = 0;
    appliedRx_ = currentRxFilter();
    if (rx_) rx_->setModified(false);
    if (tx_) tx_->setModified(false);
    ingest(hub_->snapshot());
    rebuilding_ = false;
    updateState();
}
void TerminalPanel::ingest(const QVector<RawEvent> &batch) {
    if (kind_ == Kind::Uart && !workspaceManaged_) {
        QSignalBlocker b(channel_);
        for (const auto &e : batch)
            if (e.serial && !e.channel.isEmpty() && e.channel.size() <= 128 &&
                channel_->findText(e.channel) < 0)
                channel_->addItem(e.channel);
    }
    refreshConfig();
    const bool workspaceLive = workspaceOnline_ && !workspaceReplay_ && !hub_->replayMode() &&
        (kind_ == Kind::Uart
             ? hub_->externalSerialEpoch(workspaceChannel_) == workspaceEpoch_ && workspaceEpoch_ != 0
             : hub_->externalCanGeneration() == workspaceGeneration_ && workspaceGeneration_ != 0 &&
                   hub_->externalCanChannels().contains(workspaceChannel_));
    LineBatch output;
    for (const auto &e : batch)
        if (e.seq > highestSeenSeq_) {
            highestSeenSeq_ = e.seq;
            if (!workspaceManaged_ || workspaceLive || (workspaceReplay_ && hub_->replayMode()) || rebuilding_)
                consume(output, e);
        }
    publishLines(output);
    refreshPending();
    if (!output.rows.isEmpty() || rebuilding_)
        followLatest();
}
void TerminalPanel::consume(LineBatch &output, const RawEvent &e) {
    if (e.channel != (workspaceManaged_ ? workspaceChannel_ : channel_->currentText()) ||
        !acceptsWorkspaceEvent(e))
        return;
    if (kind_ == Kind::Uart) {
        if (!e.serial || e.tx)
            return;
    } else if (e.serial || (kind_ == Kind::Log && e.tx))
        return;
    // Observe sequence progress BEFORE ID/format filtering. Unrelated frames on
    // the same source can legitimately lie between two terminal fragments.
    // Legacy schema1 uses global seq as synthetic sourceSeq and has no true
    // per-source continuity information, so do not infer gaps from it.
    SourceProgress *progress = nullptr;
    bool gap = false;
    if (!e.sourceKey.isEmpty() && e.sourceKey != e.channel && e.sourceSeq > 0) {
        auto it = sourceProgress_.find(e.sourceKey);
        if (it == sourceProgress_.end()) {
            if (sourceProgress_.size() >= 128) {
                const QString evicted = sourceProgress_.begin().key();
                sourceProgress_.remove(evicted);
                for (auto stream = streams_.begin(); stream != streams_.end();) {
                    const auto &st = stream.value();
                    if (st.lastEvent.sourceKey == evicted) {
                        if (!st.pending.isEmpty())
                            appendLine(output, st.lastEvent, direction(st.lastEvent), st.pending, st.lastSeq, true,
                                       st.fragments, QStringLiteral("源跟踪缓存已满"), st.firstNs);
                        stream = streams_.erase(stream);
                    } else
                        ++stream;
                }
                ++sourceGapCount_;
            }
            it = sourceProgress_.insert(e.sourceKey, SourceProgress{e.epoch, 0, false});
        }
        progress = &it.value();
        if (progress->epoch != e.epoch) {
            progress->epoch = e.epoch;
            progress->last = 0;
            progress->uncertain = false;
        }
        // A retained/replayed window may start in the middle of a source. An
        // uncertain start is not attributed to a particular lost CAN ID.
        gap = progress->last == 0 ? e.sourceSeq != 1
                                  : (e.sourceSeq <= progress->last || e.sourceSeq - progress->last != 1);
        progress->last = e.sourceSeq;
        if (gap) {
            ++sourceGapCount_;
            progress->uncertain = true;
        }
    }
    // Reconnect/source epoch changes must terminate incomplete byte lines visibly.
    // This also runs in replay, based entirely on recorded event epochs (not wall time).
    for (auto it = streams_.begin(); it != streams_.end();) {
        auto &st = it.value();
        const auto &old = st.lastEvent;
        if (old.sourceKey == e.sourceKey && old.channel == e.channel && old.serial == e.serial &&
            (old.epoch != e.epoch || gap)) {
            if (!st.pending.isEmpty())
                appendLine(output, old, direction(old), st.pending, st.lastSeq, true, st.fragments,
                           old.epoch != e.epoch ? QStringLiteral("断开/epoch 变化")
                                                : QStringLiteral("源序号间断，可能缺失分片"),
                           st.firstNs);
            it = streams_.erase(it);
        } else
            ++it;
    }
    if (kind_ != Kind::Uart) {
        if (e.tx) {
            if (kind_ == Kind::Log)
                return;
            quint32 id = 0;
            if (!tx_ || !parseId(tx_->text(), &id) || e.can.id != id ||
                e.can.extended != extended_->isChecked() || e.can.fd != fd_->isChecked())
                return;
        } else if (!appliedRx_.matches(e.channel, e.can.id, e.can.extended, e.can.fd, e.tx))
            return;
    }
    QByteArray b = bytesOf(e);
    const QString prefix = direction(e);
    if (hex_->isChecked() || framing_->currentIndex() == 2) {
        // The displayed raw fragment itself is exact; the gap count still
        // explains that previous source events might be missing.
        appendLine(output, e, prefix, b, e.seq, false);
        if (progress)
            progress->uncertain = false;
        return;
    }
    // Never combine distinct channels, directions, frame formats or CAN IDs.
    QString key = e.sourceKey + QStringLiteral("|") + QString::number(e.epoch) + QStringLiteral("|") +
                  e.channel + QStringLiteral("|") + direction(e) + QStringLiteral("|") +
                  QString::number(e.serial ? 0 : e.can.id) + QStringLiteral("|") +
                  QString::number(e.serial ? 0 : e.can.extended) + QStringLiteral("|") +
                  QString::number(e.serial ? 0 : e.can.fd);
    if (b.isEmpty())
        return;
    if (!streams_.contains(key) && streams_.size() >= 32) {
        auto oldest = streams_.begin();
        for (auto it = streams_.begin(); it != streams_.end(); ++it)
            // Prefer completed streams. Event order is stable across replay speeds
            // and independent of hash iteration order and wall-clock resolution.
            if (it->pending.isEmpty() != oldest->pending.isEmpty()
                    ? it->pending.isEmpty() : it->lastSeq < oldest->lastSeq)
                oldest = it;
        if (!oldest->pending.isEmpty())
            appendLine(output, oldest->lastEvent, direction(oldest->lastEvent), oldest->pending, oldest->lastSeq,
                       true, oldest->fragments, QStringLiteral("独立流缓存已满"), oldest->firstNs);
        streams_.erase(oldest);
    }
    Stream &st = streams_[key];
    if (st.pending.isEmpty()) {
        st.firstSeq = e.seq;
        st.firstNs = e.monoNs;
        st.fragments.clear();
    }
    // When the old buffer exactly fills the segment, a later incoming
    // fragment may contribute no bytes to the first forced segment. Preserve
    // its true prior end and refs until we know whether a delimiter wins.
    bool previousOnly = st.pending.size() == PendingLimit;
    RawEvent previousEnd;
    QVector<quint64> previousRefs;
    if (previousOnly) {
        previousEnd = st.lastEvent;
        previousRefs = st.fragments;
    }
    st.lastSeq = e.seq;
    st.lastArrivalMs = arrivalClock_.elapsed();
    st.lastEvent = e;
    if (st.fragments.size() < 8192)
        st.fragments.append(e.seq);
    const auto previousSize = st.pending.size();
    st.pending.append(b);
    const QByteArray delim = framing_->currentIndex() == 0 ? QByteArray("\r\n") : QByteArray("\n");
    // The old buffer has already been scanned. Only CRLF can span fragments.
    qsizetype from = previousSize;
    if (delim.size() == 2 && from && st.pending.at(from - 1) == '\r')
        --from;
    for (;;) {
        const auto at = st.pending.indexOf(delim, from);
        if (at < 0)
            break;
        // The delimiter (including CRLF across two fragments) belongs to
        // this completed row. Any remainder starts in the current event.
        previousOnly = false;
        QByteArray line = st.pending.left(at);
        st.pending.remove(0, at + delim.size());
        from = 0;
        if (delim == "\n" && line.endsWith('\r'))
            line.chop(1);
        const bool uncertain = progress && progress->uncertain;
        appendLine(output, e, prefix, line, e.seq, uncertain, st.fragments,
                   uncertain ? QStringLiteral("源序号间断后首行，完整性未知") : QString(), st.firstNs);
        if (uncertain)
            progress->uncertain = false;
        st.fragments.clear();
        if (!st.pending.isEmpty())
            st.fragments.append(e.seq);
        st.firstSeq = e.seq;
        st.firstNs = e.monoNs;
    }
    while (st.pending.size() > PendingLimit) {
        const auto &endEvent = previousOnly ? previousEnd : e;
        const auto &refs = previousOnly ? previousRefs : st.fragments;
        appendLine(output, endEvent, prefix, st.pending.left(PendingLimit), endEvent.seq, true, refs, QString(),
                   st.firstNs);
        st.pending.remove(0, PendingLimit);
        previousOnly = false;
        st.fragments.clear();
        // Before this addition the pending buffer was at most PendingLimit.
        // All remaining bytes therefore come from this incoming event.
        if (!st.pending.isEmpty())
            st.fragments.append(e.seq);
        st.firstSeq = e.seq;
        st.firstNs = e.monoNs;
    }
}
void TerminalPanel::appendLine(LineBatch &output, const RawEvent &e, const QString &dir, const QByteArray &b, quint64 seq,
                               bool partial, const QVector<quint64> &fragments, const QString &reason,
                               qint64 firstMonoNs) {
    QString rendered = hex_->isChecked()             ? hexText(b)
                       : codec_->currentIndex() == 0 ? QString::fromUtf8(b)
                                                     : QString::fromLatin1(b);
    TerminalLine line;
    line.sourceKey = e.sourceKey;
    line.channel = e.channel;
    line.canId = e.serial ? 0 : e.can.id;
    line.serial = e.serial;
    line.extended = !e.serial && e.can.extended;
    line.fd = !e.serial && e.can.fd;
    line.tx = e.tx;
    line.rawFragment = hex_->isChecked() || framing_->currentIndex() == 2;
    line.panelRole = kind_ == Kind::Log    ? QStringLiteral("Log")
                     : kind_ == Kind::Uart ? QStringLiteral("UART")
                                           : QStringLiteral("Console");
    line.text = rendered.left(DisplayLineLimit);
    line.fragmentSeqs = fragments.isEmpty() ? QVector<quint64>{seq} : fragments;
    // When the bounded fragment list overflows, retain the real last event as
    // an explicit anchor and label the reference list incomplete.
    line.fragmentRefsComplete = line.fragmentSeqs.last() == seq;
    if (line.fragmentSeqs.last() != seq)
        line.fragmentSeqs.append(seq);
    line.firstMonoNs = firstMonoNs >= 0 ? firstMonoNs : e.monoNs;
    line.lastMonoNs = e.monoNs;
    line.epoch = e.epoch;
    line.firstSeq = line.fragmentSeqs.first();
    line.lastSeq = seq;
    line.complete = !line.rawFragment && (!partial || reason.startsWith(QStringLiteral("源序号间断后首行")));
    line.uncertain = partial || rendered.contains(QChar::ReplacementCharacter) ||
                     rendered.size() > DisplayLineLimit || !line.fragmentRefsComplete;
    line.boundaryReason = reason;
    line.replay = hub_->replayMode();
    if (!rebuilding_ && !e.tx && !line.rawFragment)
        emit textLineReady(line);

    const int payloadLengthBeforePrefix = int(rendered.size());
    if (partial) {
        ++partialCount_;
        rendered.prepend(reason.startsWith(QStringLiteral("源序号间断后首行"))
                             ? QStringLiteral("[%1] ").arg(reason)
                         : reason.isEmpty() ? QStringLiteral("[未终结，超限分段] ")
                                            : QStringLiteral("[未终结，%1] ").arg(reason));
    }
    const int payloadPrefix = int(rendered.size()) - payloadLengthBeforePrefix;
    const int payloadVisible = qMax(0, qMin(int(line.text.size()), DisplayLineLimit - payloadPrefix));
    if (rendered.size() > DisplayLineLimit)
        rendered = rendered.left(DisplayLineLimit) + QStringLiteral(" … [显示截断，原始事件保留]");
    QString full = QStringLiteral("%1  %2  %3").arg(elapsed(e.monoNs), dir, rendered);
    const auto preview = b.left(1024);
    const qint64 cost = full.size() * 2 + line.text.size() * 2 + qint64(line.fragmentSeqs.size()) * 56 +
                        preview.size() * 6 + line.channel.size() * 2 + line.sourceKey.size() * 2 + 768;
    const int start = int(full.size() - rendered.size()) + payloadPrefix;
    output.rows.append({std::move(line), std::move(full), preview, b.size() > 1024, start, payloadVisible, cost});
    output.bytes += cost;
    while (output.rows.size() > TerminalLimit || output.bytes > TerminalViewLimit) {
        output.bytes -= output.rows.first().cost;
        output.rows.removeFirst();
        ++output.dropped;
    }
}
void TerminalPanel::publishLines(const LineBatch &output) {
    if (output.rows.isEmpty() && !output.dropped)
        return;
    QSignalBlocker itemSignals(lines_);
    // Once new rows alone overflow, every older row has already expired.
    const int existing = lines_->count();
    int remove = 0;
    bool lostFocus = false;
    while (remove < existing && (output.dropped || existing - remove + output.rows.size() > TerminalLimit ||
                                  viewBytes_ + output.bytes > TerminalViewLimit)) {
        const auto *old = lines_->item(remove++);
        viewBytes_ -= old->data(Qt::UserRole + 2).toLongLong();
        if (old == lastNotifiedItem_ || old == lines_->currentItem())
            lostFocus = true;
    }
    if (remove) {
        if (lostFocus) {
            lastNotifiedItem_ = nullptr;
            focusedFragmentSeq_ = 0;
        }
        if (lines_->currentRow() >= 0 && lines_->currentRow() < remove) {
            lines_->clearSelection();
            lines_->setCurrentItem(nullptr);
        }
        lines_->model()->removeRows(0, remove);
    }
    rolledLines_ += remove + output.dropped;
    viewBytes_ += output.bytes;
    const auto filter = filter_->text();
    for (const auto &row : output.rows) {
        const auto &line = row.line;
        const auto &full = row.full;
        // Populate roles before insertion so the view sees one complete row.
        auto *item = new QListWidgetItem(full);
        item->setData(Qt::UserRole + 3, QVariant::fromValue(line));
        // Highlighting matches displayed payload only; timestamps, RX/TX metadata
        // and truncation annotations are not fed into the rule engine.
        item->setData(Qt::UserRole + 4, row.payloadStart);
        item->setData(Qt::UserRole + 5, row.payloadVisible);
        QVariantList refs;
        refs.reserve(line.fragmentSeqs.size());
        QStringList ids;
        for (auto n : line.fragmentSeqs) {
            refs.append(QVariant::fromValue(n));
            if (ids.size() < 16)
                ids.append(QString::number(n));
        }
        item->setData(Qt::UserRole, refs.first());
        item->setData(Qt::UserRole + 1, refs);
        const QString boundary = line.rawFragment ? QStringLiteral("原始分片（非组装行）")
                                 : line.complete  ? QStringLiteral("已见行终止符")
                                                  : QStringLiteral("未终结");
        const auto fragmentTime = QStringLiteral("%1 %2–%3 ns")
                                      .arg(observation::timeLabel(hub_))
                                      .arg(line.firstMonoNs)
                                      .arg(line.lastMonoNs);
        item->setToolTip(
            QStringLiteral("%1 / %2 · %3 %4 · epoch %5\n%6%7 · %8\n原始分片首 #%9 / 末 #%10 · 引用 "
                           "%11%12\n%13\n显示行内容 HEX（不等于含终止符/相邻字节的原始帧）：%14%15")
                .arg(line.channel, line.sourceKey.isEmpty() ? QStringLiteral("未知来源") : line.sourceKey,
                     line.serial ? QStringLiteral("UART") : formatId(line.canId),
                     observation::direction(hub_, line.tx))
                .arg(line.epoch)
                .arg(boundary, line.uncertain ? QStringLiteral(" / 完整性不确定") : QString(), fragmentTime)
                .arg(line.firstSeq)
                .arg(line.lastSeq)
                .arg(refs.size())
                .arg(line.fragmentRefsComplete ? QString() : QStringLiteral("（列表截断）"))
                .arg(ids.join(", ") + (refs.size() > 16 ? QStringLiteral(" …") : QString()))
                .arg(hexText(row.preview), row.truncated ? QStringLiteral(" …") : QString()) +
            (line.replay
                 ? QStringLiteral("\n") + observation::timeDetail(hub_) + QStringLiteral("\n") +
                       observation::sourceDetail(hub_) + QStringLiteral("\n") + observation::directionDetail(hub_)
                 : QString{}));
        item->setData(Qt::UserRole + 2, row.cost);
        lines_->addItem(item);
        if (!filter.isEmpty() && !full.contains(filter, Qt::CaseInsensitive))
            item->setHidden(true);
    }
}
void TerminalPanel::refreshPending() {
    qint64 count = 0;
    for (auto it = streams_.cbegin(); it != streams_.cend(); ++it)
        count += it->pending.size();
    QString state = QStringLiteral("缓存 %1 行 · 未完结 %2 B · 裁剪 %3 · 部分行 %4")
                        .arg(lines_->count())
                        .arg(count)
                        .arg(rolledLines_)
                        .arg(partialCount_);
    if (sourceGapCount_)
        state += QStringLiteral(" · 源间断 %1").arg(sourceGapCount_);
    TerminalLine line;
    QString selection, compactSelection;
    if (currentLine(&line)) {
        const quint64 focus =
            line.fragmentSeqs.contains(focusedFragmentSeq_) ? focusedFragmentSeq_ : line.lastSeq;
        const QString boundary = line.rawFragment ? QStringLiteral("分片")
                                 : line.complete  ? QStringLiteral("行")
                                                  : QStringLiteral("未完结");
        compactSelection = QStringLiteral("#%1%2 · ").arg(focus)
                               .arg(line.uncertain ? QStringLiteral("?") : QString());
        selection = QStringLiteral("%1 #%2 · %3片%4 · %5%6 | ")
                        .arg(line.serial ? QStringLiteral("UART") : QStringLiteral("CAN"))
                        .arg(focus)
                        .arg(line.fragmentSeqs.size())
                        .arg(line.fragmentRefsComplete ? QString() : QStringLiteral("+"))
                        .arg(boundary + (line.uncertain ? QStringLiteral(" / 不确定") : QString()),
                             line.serial ? QStringLiteral(" · 回车查附近 CAN")
                                         : QStringLiteral(" · 回车定位原始 CAN"));
    }
    if (!linkFeedback_.isEmpty())
        selection = linkFeedback_ + QStringLiteral(" | ") + selection;
    // Keep a quiet idle line. Non-zero partial, rollover and gap counters
    // remain visible, and the tooltip always includes the complete breakdown.
    QString counts = QStringLiteral("缓存 %1 行").arg(lines_->count());
    if (count) counts += QStringLiteral(" · 未完结 %1 B").arg(count);
    if (rolledLines_) counts += QStringLiteral(" · 裁剪 %1").arg(rolledLines_);
    if (partialCount_) counts += QStringLiteral(" · 部分行 %1").arg(partialCount_);
    if (sourceGapCount_) counts += QStringLiteral(" · 源间断 %1").arg(sourceGapCount_);
    setElidingStatus(pending_, selection + counts, compactSelection + counts, counts);
    pending_->setToolTip(
        (highlightConfigWarning_.isEmpty() ? QString() : highlightConfigWarning_ + QStringLiteral("\n")) +
        selection + state +
        (currentLine(&line) ? QStringLiteral("\n") + lines_->currentItem()->toolTip() : QString()) +
        QStringLiteral("\n仅窗口滚动缓存，裁剪不等于采集丢包或原始记录丢失。"
                       "\n源间断含历史中途起点/序号异常，仅表明该源内容可能不连续，不能归因到特定 CAN ID。"));
}
void TerminalPanel::flushTimeouts() {
    if (hub_->replayMode() || timeout_->value() == 0 || rebuilding_ ||
        (workspaceManaged_ && (!workspaceOnline_ ||
          (kind_ == Kind::Uart ? hub_->externalSerialEpoch(workspaceChannel_) != workspaceEpoch_
                              : hub_->externalCanGeneration() != workspaceGeneration_))))
        return;
    LineBatch output;
    const auto now = arrivalClock_.elapsed();
    for (auto it = streams_.begin(); it != streams_.end(); ++it) {
        auto &st = it.value();
        if (!st.pending.isEmpty() && now - st.lastArrivalMs >= timeout_->value()) {
            appendLine(output, st.lastEvent, direction(st.lastEvent), st.pending, st.lastSeq, true, st.fragments,
                       QStringLiteral("等待超时"), st.firstNs);
            st.pending.clear();
            st.fragments.clear();
        }
    }
    if (!output.rows.isEmpty()) {
        publishLines(output);
        refreshPending();
        followLatest();
    }
}
void TerminalPanel::applyViewFilter() {
    linkFeedback_.clear();
    bool updates = lines_->updatesEnabled();
    lines_->setUpdatesEnabled(false);
    const QString query = filter_->text();
    for (int i = 0; i < lines_->count(); ++i) {
        auto *item = lines_->item(i);
        item->setHidden(!query.isEmpty() && !item->text().contains(query, Qt::CaseInsensitive));
    }
    lines_->setUpdatesEnabled(updates);
    if (lines_->currentItem() && lines_->currentItem()->isHidden())
        focusedFragmentSeq_ = 0;
    refreshPending();
    followLatest();
}
void TerminalPanel::copySelection() {
    QStringList out;
    for (int i = 0; i < lines_->count(); ++i) {
        auto *item = lines_->item(i);
        if (item->isSelected() && !item->isHidden())
            out.append(item->text());
    }
    if (!out.isEmpty())
        QApplication::clipboard()->setText(out.join('\n'));
}
void TerminalPanel::nextMatch() {
    int n = lines_->count();
    if (n <= 0)
        return;
    int start = lines_->currentRow() + 1;
    for (int off = 0; off < n; ++off) {
        int i = (start + off) % n;
        if (!lines_->item(i)->isHidden()) {
            lines_->setCurrentRow(i);
            lines_->scrollToItem(lines_->item(i));
            return;
        }
    }
}
void TerminalPanel::saveView() {
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("保存当前终端视图（非原始记录）"),
                                                QStringLiteral("terminal_view.txt"),
                                                QStringLiteral("UTF-8 文本 (*.txt)"));
    if (path.isEmpty())
        return;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, QStringLiteral("保存失败"), f.errorString());
        return;
    }
    const QByteArray head =
        QStringLiteral("CanDesk terminal view; visible rows only; original raw stream is separate.\n")
            .toUtf8();
    bool ok = f.write(head) == head.size();
    for (int i = 0; i < lines_->count() && ok; ++i) {
        auto *item = lines_->item(i);
        if (item->isHidden())
            continue;
        QByteArray b = item->text().toUtf8() + "\n";
        ok = f.write(b) == b.size();
    }
    if (!ok || !f.commit())
        QMessageBox::warning(this, QStringLiteral("保存失败"), f.errorString());
}

bool TerminalPanel::currentLine(TerminalLine *out) const {
    const auto *i = lines_->currentItem();
    if (!out || !i || i->isHidden())
        return false;
    const QVariant v = i->data(Qt::UserRole + 3);
    if (!v.canConvert<TerminalLine>())
        return false;
    *out = v.value<TerminalLine>();
    return out->lastSeq != 0;
}
void TerminalPanel::notifyLineSelection(QListWidgetItem *item) {
    if (rebuilding_ || !item || item->isHidden())
        return;
    const auto line = item->data(Qt::UserRole + 3).value<TerminalLine>();
    if (!line.lastSeq)
        return;
    lastNotifiedItem_ = item;
    focusedFragmentSeq_ = line.lastSeq;
    linkFeedback_.clear();
    follow_->setChecked(false);
    refreshPending();
    // User selected the real terminal source, never a guessed adjacent CAN frame.
    emit lineSelected(line);
    emit eventSelected(line.lastSeq);
}
bool TerminalPanel::requestRevealCurrent() {
    TerminalLine line;
    if (!currentLine(&line) || line.serial)
        return false;
    const quint64 seq = line.fragmentSeqs.contains(focusedFragmentSeq_) ? focusedFragmentSeq_ : line.lastSeq;
    emit revealRequested(seq);
    return true;
}
bool TerminalPanel::requestNearbyCurrent() {
    TerminalLine line;
    if (!currentLine(&line) || !line.serial)
        return false;
    const quint64 seq = line.fragmentSeqs.contains(focusedFragmentSeq_) ? focusedFragmentSeq_ : line.lastSeq;
    emit nearbyCanRequested(seq);
    return true;
}
bool TerminalPanel::retainedRaw(quint64 seq, RawEvent *out) const {
    if (!out || !seq)
        return false;
    const auto history = hub_->snapshot();
    for (auto it = history.crbegin(); it != history.crend(); ++it)
        if (it->seq == seq) {
            *out = *it;
            return true;
        }
    return false;
}
void TerminalPanel::terminalContextMenu(const QPoint &point) {
    auto *item = lines_->itemAt(point);
    if (!item || item->isHidden())
        return;
    const auto line = item->data(Qt::UserRole + 3).value<TerminalLine>();
    if (!line.lastSeq)
        return;
    const QString renderedItem = item->text();
    const quint64 generation = lineGeneration_;
    if (lines_->currentItem() != item)
        lines_->setCurrentItem(item);
    QMenu menu(this);
    auto *copyLine = menu.addAction(QStringLiteral("复制显示行"));
    QAction *copyId = nullptr;
    if (!line.serial)
        copyId = menu.addAction(QStringLiteral("复制 CAN ID / %1").arg(formatId(line.canId)));
    auto *copyRefs =
        menu.addAction(QStringLiteral("复制已知原始分片序号%1")
                           .arg(line.fragmentRefsComplete ? QString() : QStringLiteral("（不完整）")));
    // Actual full raw bytes may have timestamp-adjacent line content, delimiters,
    // or other lines. Never reconstruct or claim assembled bytes as raw.
    RawEvent raw;
    const bool haveRaw =
        retainedRaw(line.lastSeq, &raw) && raw.serial == line.serial && raw.channel == line.channel &&
        raw.epoch == line.epoch && raw.sourceKey == line.sourceKey && raw.monoNs == line.lastMonoNs &&
        raw.tx == line.tx &&
        (line.serial ||
         (raw.can.id == line.canId && raw.can.extended == line.extended && raw.can.fd == line.fd));
    auto *copyHex = menu.addAction(QStringLiteral("复制末原始事件 #%1 HEX").arg(line.lastSeq));
    copyHex->setEnabled(haveRaw);
    if (!haveRaw)
        copyHex->setToolTip(QStringLiteral("原始末片已滚动裁剪或不在记录缓存"));
    menu.addSeparator();
    const QString prefix = line.serial ? QStringLiteral("按 UART 事件查附近 CAN（仅时间邻近）")
                                       : QStringLiteral("精确定位 CAN 原始分片");
    QMenu *anchors = menu.addMenu(prefix);
    QHash<QAction *, quint64> seqs;
    auto add = [&](quint64 seq, const QString &label) {
        if (seq && !seqs.values().contains(seq))
            seqs[anchors->addAction(label)] = seq;
    };
    add(line.lastSeq, QStringLiteral("末 #%1").arg(line.lastSeq));
    add(line.firstSeq, QStringLiteral("首 #%1").arg(line.firstSeq));
    for (int i = 0; i < line.fragmentSeqs.size() && i < 30; ++i)
        add(line.fragmentSeqs[i], QStringLiteral("片 #%1").arg(line.fragmentSeqs[i]));
    if (line.fragmentSeqs.size() > 30) {
        auto *more = anchors->addAction(QStringLiteral("更多序号可复制；列表显示前 30 与末片"));
        more->setEnabled(false);
    }
    auto *chosen = menu.exec(lines_->viewport()->mapToGlobal(point));
    if (chosen == copyLine)
        QApplication::clipboard()->setText(renderedItem);
    else if (chosen == copyId && copyId)
        QApplication::clipboard()->setText(formatId(line.canId));
    else if (chosen == copyRefs) {
        QStringList refs;
        for (auto seq : line.fragmentSeqs)
            refs << QString::number(seq);
        QApplication::clipboard()->setText(
            refs.join(", ") + (line.fragmentRefsComplete ? QString() : QStringLiteral(" [引用列表不完整]")));
    } else if (chosen == copyHex && haveRaw)
        QApplication::clipboard()->setText(hexText(bytesOf(raw)));
    else if (seqs.contains(chosen)) {
        if (generation != lineGeneration_) {
            linkFeedback_ = QStringLiteral("场景已切换，旧分片定位取消");
            refreshPending();
            return;
        }
        const auto seq = seqs.value(chosen);
        // Preserve exact fragment anchor only if its row still exists.
        if (!revealLine(seq))
            return;
        if (line.serial)
            emit nearbyCanRequested(seq);
        else
            emit revealRequested(seq);
    }
}
void TerminalPanel::selectSeq(quint64 seq) {
    revealLine(seq);
}
bool TerminalPanel::revealLine(quint64 seq) {
    auto fail = [this](const QString &message) {
        QSignalBlocker b(lines_);
        lines_->clearSelection();
        lines_->setCurrentItem(nullptr);
        focusedFragmentSeq_ = 0;
        lastNotifiedItem_ = nullptr;
        linkFeedback_ = message;
        refreshPending();
        pending_->setToolTip(message);
        return false;
    };
    if (!seq)
        return fail(QStringLiteral("没有有效原始事件序号"));
    bool hiddenMatch = false;
    for (int i = lines_->count() - 1; i >= 0; --i) {
        auto *item = lines_->item(i);
        const auto line = item->data(Qt::UserRole + 3).value<TerminalLine>();
        if (line.firstSeq != seq && line.lastSeq != seq && !line.fragmentSeqs.contains(seq))
            continue;
        if (item->isHidden()) {
            hiddenMatch = true;
            continue;
        }
        follow_->setChecked(false);
        QSignalBlocker b(lines_);
        lines_->setCurrentRow(i, QItemSelectionModel::ClearAndSelect);
        focusedFragmentSeq_ = seq;
        lastNotifiedItem_ = nullptr;
        linkFeedback_.clear();
        lines_->scrollToItem(item);
        refreshPending();
        return true;
    }
    if (hiddenMatch)
        return fail(QStringLiteral("精确源事件 #%1 已被终端显示筛选隐藏；未改变筛选").arg(seq));
    return fail(QStringLiteral("原始事件 #%1 未在本终端缓存中组装显示").arg(seq));
}

void TerminalPanel::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    queueCompactPresentation();
    followLatest();
}
void TerminalPanel::followLatest() {
    if (!isVisible() || !follow_->isChecked())
        return;
    QScopedValueRollback<bool> scrolling(autoScrolling_, true);
    lines_->scrollToBottom();
}
void TerminalPanel::updateState() {
    enforceWorkspaceChannel();
    if (workspaceManaged_ && kind_ == Kind::Console && input_ &&
        (workspaceChannel_.isEmpty() || !workspaceOnline_ || workspaceReplay_ ||
         hub_->externalCanGeneration() != workspaceGeneration_ ||
         !hub_->externalCanChannels().contains(workspaceChannel_)))
        input_->clear();
    if (kind_ != Kind::Console) {
        state_->setText(hub_->replayMode() ? QStringLiteral("回放") : QStringLiteral("RX ONLY"));
        state_->setToolTip(kind_ == Kind::Log
                               ? QStringLiteral("独立日志订阅，永久无发送接口")
                               : QStringLiteral("%1 · UART 只接收").arg(channel_->currentText()));
    } else {
        const bool physical = hub_->externalCanTxMode();
        const bool allow = managedCanSend() && hub_->canStartCanTx() && refreshConfig() &&
                           (!hub_->externalCanActive() ||
                            (physical && hub_->externalCanChannels().contains(channel_->currentText())));
        send_->setEnabled(allow);
        send_->setText(physical || workspaceManaged_ ? QStringLiteral("发送") : QStringLiteral("仿真发送"));
        const auto fullState = hub_->replayMode()          ? QStringLiteral("回放 · TX 禁止")
                        : physical                  ? (allow ? QStringLiteral("正常模式 · 回车发送")
                                                             : QStringLiteral("正常模式 · 请检查通道与参数"))
                        : hub_->externalCanActive() ? QStringLiteral("ZLG RX-only · TX 禁止")
                        : workspaceManaged_          ? QStringLiteral("CAN 离线 · 仅接收")
                        : allow                     ? QStringLiteral("仿真 · 回车发送")
                                                    : QStringLiteral("仅接收");
        setElidingStatus(state_, fullState, allow ? QStringLiteral("可发送")
                                                : QStringLiteral("仅接收"));
        state_->setToolTip(state_->text());
        statusTone(state_, false);
        const auto role = allow ? QStringLiteral("pill") : QStringLiteral("muted");
        if (state_->property("rdRole").toString() != role)
            theme::setRole(state_, role);
    }
    if (workspaceManaged_) {
        QString overrideState;
        if (workspaceChannel_.isEmpty())
            overrideState = QStringLiteral("未绑定");
        else if (workspaceReplay_)
            overrideState = QStringLiteral("历史回放 · TX 禁止");
        else if (!workspaceOnline_)
            overrideState = QStringLiteral("离线 · 只读");
        if (!overrideState.isEmpty()) {
            if (kind_ == Kind::Console)
                setElidingStatus(state_, overrideState);
            else
                state_->setText(overrideState);
        }
        state_->setToolTip(state_->text());
    }
    if (send_) {
        send_->setToolTip(state_->text() + QStringLiteral("。点击或按回车直接发送，补齐 CRLF，每帧最多 8 字节。"));
        send_->setAccessibleDescription(send_->toolTip());
    }
    updateBindingPresentation();
}
HighlightRules TerminalPanel::highlightRules() const {
    return highlightDelegate_ ? highlightDelegate_->rules() : HighlightRules{};
}
bool TerminalPanel::setHighlightRules(const HighlightRules &rules, QString *error) {
    if (!highlightDelegate_) return false;
    if (!highlightDelegate_->setRules(rules, error)) return false;
    highlightConfigWarning_.clear();
    updateHighlightPresentation();
    // Keep scroll/selection and raw contents intact; repaint only this view.
    const int scroll = lines_->verticalScrollBar()->value();
    lines_->doItemsLayout();
    lines_->viewport()->update();
    if (follow_->isChecked()) followLatest();
    else lines_->verticalScrollBar()->setValue(scroll);
    refreshPending();
    emit configChanged();
    return true;
}
void TerminalPanel::updateHighlightPresentation() {
    if (!highlightButton_ || !highlightDelegate_) return;
    int enabled = 0;
    for (const auto &rule : highlightDelegate_->rules()) if (rule.enabled) ++enabled;
    const QString description = QStringLiteral("关键词高亮规则：%1 条启用。仅显示着色，不改变过滤、原始记录或发送权限。").arg(enabled);
    highlightButton_->setToolTip(highlightConfigWarning_.isEmpty()
                                     ? description : description + QStringLiteral("\n") + highlightConfigWarning_);
    highlightButton_->setAccessibleDescription(description);
}
void TerminalPanel::showHighlightRules() {
    TerminalHighlightDialog dialog(highlightRules(), this);
    if (dialog.exec() != QDialog::Accepted) return;
    QString error;
    if (!setHighlightRules(dialog.rules(), &error))
        QMessageBox::warning(this, QStringLiteral("关键词规则无效"), error);
}
void TerminalPanel::refreshTheme() {
    refreshToolIcons(this);
    refreshConfig();
    updateState();
    highlightDelegate_->clearWrapCache();
    lines_->viewport()->update();
}
QJsonObject TerminalPanel::config() const {
    QJsonObject o{{"channel", workspaceManaged_ ? workspaceChannel_ : channel_->currentText()}, {"framing", framing_->currentIndex()},
                  {"codec", codec_->currentIndex()},    {"hex", hex_->isChecked()},
                  {"filter", filter_->text()},          {"follow", follow_->isChecked()},
                  {"timeoutMs", timeout_->value()},
                  {"highlightRules", TerminalHighlightEngine::toJson(highlightRules())}};
    if (rx_) {
        o.insert(QStringLiteral("rx"), rx_->text());
        o.insert(QStringLiteral("rxIdFormat"), rxIdFormat_->currentIndex());
        o.insert(QStringLiteral("rxFrameFormat"), rxFrameFormat_->currentIndex());
    }
    if (tx_)
        o.insert(QStringLiteral("tx"), tx_->text());
    if (fd_)
        o.insert(QStringLiteral("fd"), fd_->isChecked());
    if (brs_)
        o.insert(QStringLiteral("brs"), brs_->isChecked());
    if (extended_)
        o.insert(QStringLiteral("extended"), extended_->isChecked());
    return o;
}
void TerminalPanel::applyConfig(const QJsonObject &o) {
    // Older projects intentionally receive default rules. Managed v5 projects
    // reject invalid arrays atomically during MainWindow project validation.
    HighlightRules restored = TerminalHighlightEngine::defaults();
    highlightConfigWarning_.clear();
    if (o.contains("highlightRules")) {
        QString error;
        const auto value = o.value("highlightRules");
        if (!value.isArray() ||
            !TerminalHighlightEngine::fromJson(value.toArray(), &restored, &error)) {
            restored = TerminalHighlightEngine::defaults();
            highlightConfigWarning_ = QStringLiteral("关键词规则无效，已启用默认规则：%1").arg(error);
        }
    }
    QString highlightError;
    if (!highlightDelegate_->setRules(restored, &highlightError)) {
        highlightDelegate_->setRules(TerminalHighlightEngine::defaults());
        highlightConfigWarning_ = QStringLiteral("关键词规则无效：%1").arg(highlightError);
    }
    updateHighlightPresentation();
    const auto text = [&o](const char *key, const QString &fallback, int limit) {
        auto v = o.value(QLatin1String(key));
        return v.isString() ? v.toString().left(limit) : fallback;
    };
    const auto index = [&o](const char *key, QComboBox *box) {
        const auto v = o.value(QLatin1String(key));
        int i = v.toInt(box->currentIndex());
        return i >= 0 && i < box->count() ? i : box->currentIndex();
    };
    const auto flag = [&o](const char *key, QCheckBox *box) {
        return o.value(QLatin1String(key)).toBool(box->isChecked());
    };
    {
        QSignalBlocker ch(channel_), f(framing_), co(codec_), hx(hex_), fl(filter_), fo(follow_),
            ti(timeout_);
        if (!workspaceManaged_) {
            QString chValue = text("channel", channel_->currentText(), 128);
            int ci = channel_->findText(chValue);
            if (ci >= 0)
                channel_->setCurrentIndex(ci);
            else if (kind_ == Kind::Uart && chValue.startsWith(QStringLiteral("SERIAL:")) && chValue.size() > 7) {
                channel_->addItem(chValue);
                channel_->setCurrentIndex(channel_->count() - 1);
            }
        }
        framing_->setCurrentIndex(index("framing", framing_));
        codec_->setCurrentIndex(index("codec", codec_));
        hex_->setChecked(flag("hex", hex_));
        filter_->setText(text("filter", QString(), 512));
        follow_->setChecked(flag("follow", follow_));
        timeout_->setValue(qBound(0, o.value(QStringLiteral("timeoutMs")).toInt(1500), 60000));
        quint32 id = 0;
        if (rx_) {
            QSignalBlocker formatBlock(rxIdFormat_), frameBlock(rxFrameFormat_);
            rxIdFormat_->setCurrentIndex(index("rxIdFormat", rxIdFormat_));
            rxFrameFormat_->setCurrentIndex(index("rxFrameFormat", rxFrameFormat_));
            QString v = text("rx", rx_->text(), 16);
            if (parseId(v, &id))
                rx_->setText(v);
        }
        if (tx_) {
            QString v = text("tx", tx_->text(), 16);
            if (parseId(v, &id))
                tx_->setText(v);
        }
        if (fd_) {
            QSignalBlocker b(fd_);
            fd_->setChecked(flag("fd", fd_));
        }
        if (extended_) {
            QSignalBlocker b(extended_);
            extended_->setChecked(flag("extended", extended_));
        }
        if (brs_) {
            QSignalBlocker b(brs_);
            brs_->setChecked(fd_->isChecked() && flag("brs", brs_));
            brs_->setEnabled(fd_->isChecked());
        }
    }
    rebuild();
    emit configChanged();
}

void TerminalPanel::sendCommand() {
    if (kind_ != Kind::Console || !managedCanSend() || !hub_->canStartCanTx() || !refreshConfig()) {
        updateState();
        return;
    }
    quint32 id = 0;
    if (!parseId(tx_->text(), &id))
        return;
    const QString cmd = input_->text();
    if (cmd.isEmpty())
        return;
    if (!extended_->isChecked() && id > 0x7ff) {
        QMessageBox::warning(this, QStringLiteral("ID 无效"), QStringLiteral("标准帧 ID 不能超过 0x7FF"));
        return;
    }
    const QString channel = workspaceManaged_ ? workspaceChannel_ : channel_->currentText();
    const bool fd = fd_->isChecked(), ext = extended_->isChecked(), brs = brs_->isChecked();
    const QByteArray encoded = codec_->currentIndex() == 0 ? cmd.toUtf8() : cmd.toLatin1();
    if (hub_->externalCanTxMode() && (!hub_->externalCanChannels().contains(channel) || encoded.size()>8190)) {
        QMessageBox::warning(this, QStringLiteral("未发送"),
                             QStringLiteral("请检查在线通道和命令长度，命令最多 8190 字节。"));
        return;
    }
    QString error;
    if (!hub_->prepareManualCanTx() || !managedCanSend()) return;
    if (!hub_->enqueueConsole(channel, id, encoded, fd, ext, brs, &error)) {
        QMessageBox::warning(this, QStringLiteral("发送被拒绝"), error);
        return;
    }
    input_->clear();
}
} // namespace rd
