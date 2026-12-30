// SPDX-License-Identifier: MIT
#include <QTimer>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QContextMenuEvent>
#include <QShowEvent>
#include "ui/signal_scope.h"
#include "ui/theme.h"
#include <QApplication>
#include <QFontMetricsF>
#include <QSizePolicy>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollBar>
#include <QScrollArea>
#include <QFontMetrics>
#include <QSignalBlocker>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

namespace rd {
namespace {
constexpr int MaxSeries = 16, MaxPerSeries = 3000, MaxSamples = 16000;
constexpr qsizetype MaxBytes = 8 * 1024 * 1024;
constexpr qint64 Ns = 1000000000LL, GapNs = Ns;
const QColor Colors[] = {QColor("#0c8197"), QColor("#c15d22"), QColor("#496dcc"), QColor("#a449a6"),
                         QColor("#44964a"), QColor("#bd8e15"), QColor("#3a7d71"), QColor("#c84261"),
                         QColor("#596eb5"), QColor("#28658d"), QColor("#98834e"), QColor("#7e51c2"),
                         QColor("#227f4d"), QColor("#d76b64"), QColor("#4ca9b7"), QColor("#9c6860")};
QColor blend(const QColor &a, const QColor &b, double t) {
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                            a.blueF() * (1 - t) + b.blueF() * t);
}
double luminance(const QColor &c) {
    auto lin = [](double x) { return x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4); };
    return .2126 * lin(c.redF()) + .7152 * lin(c.greenF()) + .0722 * lin(c.blueF());
}
double contrast(const QColor &a, const QColor &b) {
    double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
QColor curveColor(const QColor &base) {
    const auto &t = theme::tokens();
    // Keep each series hue/identity stable; adjust lightness towards the
    // active foreground only when needed against the actual plot surface.
    QColor source = base;
    for (int index = 0; index < 6; ++index)
        if (base == Colors[index]) {
            source = theme::seriesColor(index);
            break;
        }
    QColor result = source;
    for (int i = 1; i <= 8 && contrast(result, t.surface) < 4.2; ++i)
        result = blend(source, t.text, i / 10.0);
    return result;
}
QColor gridColor() {
    const auto &t = theme::tokens();
    return blend(t.surface, t.grid, .75);
}
QFont plotFont(bool bold = false) {
    auto f = QApplication::font();
    f.setPointSizeF(std::max(8.0, f.pointSizeF() - 1));
    f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
    return f;
}
QString number(double x, int precision = 8) {
    return QString::number(x, 'g', precision);
}
QString idText(quint32 id) {
    return QStringLiteral("0x%1").arg(id, 0, 16).toUpper().replace("0X", "0x");
}
QString csvCell(QString text, bool metadata = false) {
    if (metadata) {
        const QString t = text.trimmed();
        if ((!t.isEmpty() && QString("=+-@").contains(t.front())) || text.startsWith('\t') ||
            text.startsWith('\r') || text.startsWith('\n'))
            text.prepend('\'');
    }
    text.replace('"', QStringLiteral("\"\""));
    return '"' + text + '"';
}
bool validMeta(const ScopeSample &s) {
    return !s.channel.isEmpty() && !s.signal.isEmpty() && s.channel.size() <= 128 && s.signal.size() <= 256 &&
           s.unit.size() <= 128 && s.enumLabel.size() <= 256 && s.gapReason.size() <= 256 &&
           s.sourceKey.size() <= 512 && s.definitionKey.size() <= 512 &&
           s.id <= (s.extended ? 0x1fffffffU : 0x7ffU);
}
QString gapDisplay(const ScopeSample &s) {
    return s.gapReason.isEmpty() ? QStringLiteral("无有效值") : s.gapReason;
}
struct Range {
    double lo = 0, hi = 0;
    int visibleCount = 0;
    bool any = false, fixed = false;
};
Range rangeOf(const std::deque<ScopeSample> &a, qint64 start, qint64 end) {
    Range r;
    for (const auto &s : a)
        if (s.valid && s.monoNs >= start && s.monoNs <= end) {
            ++r.visibleCount;
            if (!r.any) {
                r.lo = r.hi = s.value;
                r.any = true;
            } else {
                r.lo = std::min(r.lo, s.value);
                r.hi = std::max(r.hi, s.value);
            }
        }
    return r;
}
double normalized(double value, const Range &r) {
    // Use long double to avoid overflow on extreme finite values.
    const long double hi = r.hi, lo = r.lo, v = value;
    const long double span = hi - lo;
    if (span <= 0)
        return .5;
    // MSVC long double is binary64; halve finite operands if extreme opposite
    // signs would overflow their subtraction. A chart ratio always stays finite.
    const long double ratio = std::isfinite(span) ? (v - lo) / span : (v / 2 - lo / 2) / (hi / 2 - lo / 2);
    if (r.fixed)
        return static_cast<double>(std::clamp(ratio, -100.0L, 101.0L));
    return std::isfinite(ratio) ? std::clamp(static_cast<double>(ratio), 0.0, 1.0) : .5;
}
} // namespace
class ScopeCanvas final : public QWidget {
  public:
    explicit ScopeCanvas(SignalScope *scope) : QWidget(scope), scope_(scope) {
        setObjectName("signalScopeCanvas");
        setMinimumHeight(150);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
    }
    QRectF plotRect() const {
        const int left = scope_->scaleMode_ == 1 ? std::clamp(int(width() * .19), 132, 182) : 50;
        return QRectF(left, 22, std::max(1, width() - left - 17), std::max(1, height() - 57));
    }

  private:
    SignalScope *scope_;
    static QRectF laneRect(const QRectF &b, int index, int count) {
        const double h = b.height() / std::max(1, count);
        const double gap = std::min(4.0, h / 9);
        return QRectF(b.left(), b.top() + index * h + gap, b.width(), std::max(1.0, h - 2 * gap));
    }
    static double plotY(const QRectF &lane, double fraction) {
        // Keep the selected sample and its outline clear of the frame.
        const double inset = std::min(6.0, lane.height() * .12);
        return lane.bottom() - inset - (lane.height() - 2 * inset) * fraction;
    }
    static bool discrete(const SignalScope::Series &s) {
        for (const auto &q : s.samples)
            if (q.valid && !q.enumLabel.isEmpty())
                return true;
        return false;
    }
    static QString tickText(const SignalScope::Series &s, double value, bool state) {
        if (state)
            for (const auto &q : s.samples)
                if (q.valid && q.value == value && !q.enumLabel.isEmpty())
                    return number(value, 5) + QStringLiteral(" · ") + q.enumLabel;
        return number(value, 7);
    }
    static bool joins(const ScopeSample *prev, const ScopeSample &q) {
        return prev && prev->epoch == q.epoch &&
               (prev->sourceKey.isEmpty() || q.sourceKey.isEmpty() || prev->sourceKey == q.sourceKey) &&
               q.monoNs >= prev->monoNs && q.monoNs - prev->monoNs <= GapNs && q.gapReason.isEmpty();
    }
    void drawTrack(QPainter &p, const SignalScope::Series &s, const QRectF &lane, const QRectF &global,
                   qint64 start, qint64 end, const Range &range, bool physical, bool state) {
        auto xFor = [&](qint64 t) {
            return global.left() + global.width() * double(t - start) / std::max<qint64>(1, end - start);
        };
        auto yFor = [&](double value) { return plotY(lane, normalized(value, range)); };
        const auto &t = theme::tokens();
        const QColor curve = curveColor(s.color);
        if (physical) {
            p.fillRect(lane, t.surface);
            p.setPen(QPen(gridColor(), 1));
            for (int i = 0; i <= 5; ++i) {
                const double x = global.left() + global.width() * i / 5;
                p.drawLine(QPointF(x, lane.top()), QPointF(x, lane.bottom()));
            }
            p.drawLine(QPointF(lane.left(), lane.center().y()), QPointF(lane.right(), lane.center().y()));
            p.setPen(QPen(t.line, 1));
            p.drawLine(lane.bottomLeft(), lane.bottomRight());
            const QRectF label(12, lane.top() + 2, lane.left() - 24, lane.height() - 3);
            p.setPen(Qt::NoPen);
            p.setBrush(curve);
            p.drawRoundedRect(QRectF(5, lane.top() + 3, 3, 27), 1.5, 1.5);
            p.setFont(plotFont(true));
            p.setPen(t.text);
            QFontMetrics fm(p.font());
            const QString title = fm.elidedText(
                (range.fixed ? QStringLiteral("固定 · ") : QString()) + s.desc.signal +
                    (s.desc.unit.isEmpty() ? QString() : QStringLiteral("  [%1]").arg(s.desc.unit)),
                Qt::ElideRight, int(label.width()));
            const bool veryCompact = lane.height() < 60;
            p.drawText(QRectF(label.left(), label.top(), label.width(), veryCompact ? 14 : 16),
                       Qt::AlignLeft | Qt::AlignVCenter, title);
            p.setFont(plotFont());
            fm = QFontMetrics(p.font());
            p.setPen(t.secondary);
            const QString info = fm.elidedText(s.desc.channel + QStringLiteral(" · ") + idText(s.desc.id) +
                                                   (s.desc.extended ? QStringLiteral(" EXT") : QString()) +
                                                   (state ? QStringLiteral(" · 阶梯") : QString()),
                                               Qt::ElideRight, int(label.width()));
            p.drawText(QRectF(label.left(), label.top() + (veryCompact ? 14 : 18), label.width(),
                              veryCompact ? 14 : 15),
                       Qt::AlignLeft | Qt::AlignVCenter, info);
            p.setPen(t.muted);
            if (range.any) {
                if (lane.height() < 78) {
                    const QString span = fm.elidedText(tickText(s, range.lo, state) + QStringLiteral(" … ") +
                                                           tickText(s, range.hi, state),
                                                       Qt::ElideRight, int(label.width()));
                    p.drawText(QRectF(label.left(), label.top() + (veryCompact ? 28 : 35), label.width(),
                                      veryCompact ? 14 : 16),
                               Qt::AlignLeft | Qt::AlignVCenter, span);
                } else {
                    const QString mx = fm.elidedText(QStringLiteral("↑ ") + tickText(s, range.hi, state),
                                                     Qt::ElideRight, int(label.width()));
                    const QString mn = fm.elidedText(QStringLiteral("↓ ") + tickText(s, range.lo, state),
                                                     Qt::ElideRight, int(label.width()));
                    p.drawText(QRectF(label.left(), label.top() + 35, label.width(), 16),
                               Qt::AlignLeft | Qt::AlignVCenter, mx);
                    p.drawText(QRectF(label.left(), label.bottom() - 16, label.width(), 16),
                               Qt::AlignLeft | Qt::AlignVCenter, mn);
                }
            } else
                p.drawText(QRectF(label.left(), label.top() + (veryCompact ? 28 : 35), label.width(),
                                  veryCompact ? 14 : 18),
                           Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("暂无有效值"));
        }
        p.save();
        p.setClipRect(range.fixed ? lane.adjusted(0, 6, 0, -6) : lane);
        const bool dense = range.visibleCount > lane.width() * devicePixelRatioF();
        p.setRenderHint(QPainter::Antialiasing, !dense);
        QVector<QLineF> segments;
        segments.reserve(range.visibleCount * (state ? 2 : 1));
        QVector<QPointF> marks, gaps, highlights;
        marks.reserve(range.visibleCount);
        const ScopeSample *previous = nullptr;
        QPointF previousPoint;
        const bool points = range.visibleCount * 8 <= lane.width();
        for (const auto &q : s.samples) {
            if (q.monoNs < start || q.monoNs > end) {
                previous = nullptr;
                continue;
            }
            const double x = xFor(q.monoNs);
            if (!q.valid) {
                p.setPen(QPen(curve, 1, Qt::DotLine));
                p.drawLine(QPointF(x, lane.top() + 2), QPointF(x, lane.bottom() - 2));
                previous = nullptr;
                continue;
            }
            if (!range.any)
                continue;
            const QPointF point(x, yFor(q.value));
            const bool join = joins(previous, q);
            if (join) {
                if (state) {
                    // A step is only a visual connector between observed values.
                    // No synthetic sample is stored or chosen between the points.
                    const QPointF corner(point.x(), previousPoint.y());
                    segments.append(QLineF(previousPoint, corner));
                    segments.append(QLineF(corner, point));
                } else
                    segments.append(QLineF(previousPoint, point));
            }
            if (!q.gapReason.isEmpty() || (previous && !join))
                gaps.push_back(QPointF(x, lane.top() + 2));
            const bool exact =
                scope_->hasCursor_ && q.seq == scope_->cursorSeq_ && q.monoNs == scope_->cursorNs_;
            if (exact)
                highlights.push_back(point);
            else if (!join || (points && x - previousPoint.x() >= 5))
                marks.push_back(point);
            previous = &q;
            previousPoint = point;
        }
        QPen curvePen(curve, dense ? 1.0 : 1.75);
        curvePen.setCosmetic(false);
        curvePen.setCapStyle(Qt::RoundCap);
        p.setPen(curvePen);
        p.setBrush(Qt::NoBrush);
        if (!segments.isEmpty())
            p.drawLines(segments.constData(), segments.size());
        p.setPen(QPen(curve, 1, Qt::DashLine));
        for (const auto &point : gaps)
            p.drawLine(point, point + QPointF(0, 6));
        p.setPen(Qt::NoPen);
        p.setBrush(curve);
        for (const auto &point : marks)
            p.drawEllipse(point, 1.8, 1.8);
        for (const auto &point : highlights) {
            p.setPen(QPen(t.surface, 1.5));
            p.drawEllipse(point, 4.5, 4.5);
        }
        p.restore();
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const auto &t = theme::tokens();
        p.fillRect(rect(), t.canvas);
        p.setFont(plotFont());
        const QRectF box = plotRect();
        p.fillRect(box, t.surface);
        const bool physical = scope_->scaleMode_ == 1;
        const qint64 start = scope_->startNs(), end = scope_->endNs();
        const auto visible = scope_->visibleIndices();
        auto xFor = [&](qint64 ts) {
            return box.left() + box.width() * double(ts - start) / std::max<qint64>(1, end - start);
        };
        p.setPen(t.secondary);
        p.drawText(QRectF(5, 2, std::max(20, width() - 10), 18), Qt::AlignLeft | Qt::AlignVCenter,
                   physical ? QStringLiteral("工程值  /  各轨独立量程")
                            : QStringLiteral("相对幅度  /  每曲线 0–1"));
        if (!physical) {
            p.setPen(QPen(gridColor(), 1));
            for (int i = 0; i <= 5; ++i) {
                const double x = box.left() + box.width() * i / 5;
                p.drawLine(QPointF(x, box.top()), QPointF(x, box.bottom()));
            }
            for (int i = 0; i <= 4; ++i) {
                const double y = plotY(box, i / 4.0);
                p.setPen(QPen(gridColor(), 1));
                p.drawLine(QPointF(box.left(), y), QPointF(box.right(), y));
                p.setPen(t.muted);
                p.drawText(QRectF(0, y - 8, 43, 16), Qt::AlignRight | Qt::AlignVCenter,
                           QString::number(i / 4.0, 'f', 2));
            }
        }
        int plotted = 0;
        for (int i = 0; i < visible.size(); ++i) {
            const auto &s = scope_->series_[visible[i]];
            const auto range = displayRange(s, start, end);
            if (range.any)
                ++plotted;
            drawTrack(p, s, physical ? laneRect(box, i, visible.size()) : box, box, start, end, range,
                      physical, discrete(s));
        }
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setFont(plotFont());
        for (int i = 0; i <= 5; ++i) {
            const double x = box.left() + box.width() * i / 5;
            const double sec = (double(start - scope_->originNs_) + double(end - start) * i / 5) / Ns;
            p.setPen(t.muted);
            p.drawText(QRectF(x - 36, box.bottom() + 4, 72, 15), Qt::AlignCenter,
                       QString::number(sec, 'f', 1));
        }
        p.setPen(QPen(t.line, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);
        p.setPen(t.secondary);
        p.drawText(QRectF(box.left(), height() - 19, box.width(), 18), Qt::AlignCenter,
                   (scope_->property("recordTimeLabel").toString().isEmpty()
                        ? (scope_->property("externalAscTime").toBool() ? QStringLiteral("ASC 文件时间")
                                                                        : QStringLiteral("本机单调时标"))
                        : scope_->property("recordTimeLabel").toString()) +
                       QStringLiteral(" / 相对秒 · 非设备或墙钟时标"));
        if (scope_->hasCursor_ && scope_->cursorNs_ >= start && scope_->cursorNs_ <= end) {
            const double x = xFor(scope_->cursorNs_);
            QColor cursor = t.accent;
            cursor.setAlpha(210);
            p.setPen(QPen(cursor, 1.4, Qt::DashLine));
            p.drawLine(QPointF(x, box.top()), QPointF(x, box.bottom()));
            p.setPen(Qt::NoPen);
            p.setBrush(t.accent);
            QPolygonF triangle;
            triangle << QPointF(x - 4, box.top() - 6) << QPointF(x + 4, box.top() - 6)
                     << QPointF(x, box.top());
            p.drawPolygon(triangle);
        }
        if (!plotted) {
            p.setPen(t.secondary);
            p.setFont(plotFont(true));
            p.drawText(box.adjusted(8, 8, -8, -8), Qt::AlignCenter,
                       visible.isEmpty() ? QStringLiteral("未显示曲线 · 在图例勾选信号")
                                         : QStringLiteral("等待有效样本 · 添加 DBC 观察信号"));
        }
        drawReadouts(p, box, start, end);
    }

    const ScopeSample *pick(QPointF pt) const {
        const auto box = plotRect();
        if (!box.contains(pt))
            return nullptr;
        const qint64 start = scope_->startNs(), end = scope_->endNs();
        const qint64 t = start + qint64((pt.x() - box.left()) / box.width() * (end - start));
        const bool physical = scope_->scaleMode_ == 1;
        const auto visible = scope_->visibleIndices();
        const ScopeSample *chosen = nullptr, *invalidMarker = nullptr;
        quint64 invalidTime = std::numeric_limits<quint64>::max();
        double chosenDistance = std::numeric_limits<double>::infinity();
        for (int i = 0; i < visible.size(); ++i) {
            const auto &s = scope_->series_[visible[i]];
            const auto lane = physical ? laneRect(box, i, visible.size()) : box;
            if (physical && !lane.contains(pt))
                continue;
            const auto range = displayRange(s, start, end);
            const ScopeSample *candidate = nullptr;
            quint64 bestTime = std::numeric_limits<quint64>::max();
            double bestY = std::numeric_limits<double>::infinity();
            for (const auto &q : s.samples) {
                if (q.monoNs < start || q.monoNs > end)
                    continue;
                const quint64 dt = q.monoNs >= t ? quint64(q.monoNs - t) : quint64(t - q.monoNs);
                if (dt > bestTime)
                    continue;
                // Coincident host timestamps can represent distinct raw frames.
                // Use the clicked height to distinguish the actual drawn points;
                // never construct an interpolated cursor sample.
                const double dy = q.valid ? std::abs(pt.y() - plotY(lane, normalized(q.value, range)))
                                          : std::numeric_limits<double>::infinity();
                if (dt < bestTime || dy < bestY) {
                    candidate = &q;
                    bestTime = dt;
                    bestY = dy;
                }
            }
            if (!candidate)
                continue;
            if (physical) {
                chosen = candidate;
                break;
            }
            if (candidate->valid) {
                const double x = box.left() + box.width() * double(candidate->monoNs - start) /
                                                 std::max<qint64>(1, end - start);
                const double distance = std::hypot(x - pt.x(), bestY);
                if (distance < chosenDistance) {
                    chosen = candidate;
                    chosenDistance = distance;
                }
            } else if (bestTime < invalidTime) {
                invalidTime = bestTime;
                invalidMarker = candidate;
            }
        }
        // An all-invalid overlay still draws real gap markers. It may select
        // the nearest such original event, not a fictional numeric value.
        if (!chosen)
            chosen = invalidMarker;
        return chosen;
    }

    QPointF hover_{-1, -1}, press_;
    bool pressed_ = false, dragging_ = false;
    qint64 pressEnd_ = 0;
    ScopeSample a_, b_;
    QHash<QString, QPair<double, double>> limits_;

    Range displayRange(const SignalScope::Series &s, qint64 start, qint64 end) const {
        auto r = rangeOf(s.samples, start, end);
        if (scope_->scaleMode_ == 1 && !limits_.isEmpty()) {
            const auto it = limits_.constFind(SignalScope::key(s.desc));
            if (it != limits_.cend()) {
                r.lo = it->first;
                r.hi = it->second;
                r.fixed = true;
            }
        }
        return r;
    }

    void drawReadouts(QPainter &p, QRectF box, qint64 start, qint64 end) {
        const auto &theme = rd::theme::tokens();
        p.setFont(plotFont());
        auto x = [&](qint64 ns) { return box.left() + box.width() * double(ns - start) / (end - start); };
        if (a_.valid) {
            auto marker = [&](const ScopeSample &s, QString name, QColor color) {
                if (!s.valid || s.monoNs < start || s.monoNs > end)
                    return;
                const double pos = x(s.monoNs);
                p.setPen(QPen(color, 1.4, Qt::DashLine));
                p.drawLine(QPointF(pos, box.top()), QPointF(pos, box.bottom()));
                p.drawText(QPointF(pos > box.right() - 16 ? pos - 14 : pos + 3, box.top() + 14), name);
            };
            marker(a_, "A", theme.accent);
            marker(b_, "B", theme.teal);
            QString text = b_.valid
                ? QStringLiteral("Δt %1 ms   Δ值 %2 %3   ·   %4 / %5")
                      .arg(number(double(b_.monoNs - a_.monoNs) / 1e6), number(b_.value - a_.value),
                           a_.unit, a_.channel, a_.signal)
                : QStringLiteral("A  %1 %2   ·   Shift + 单击同一信号设置 B").arg(number(a_.value), a_.unit);
            p.fillRect(QRect(0, 0, width(), 21), theme.canvas);
            p.setPen(theme.text);
            p.drawText(QRect(6, 0, width()-12, 21), Qt::AlignVCenter,
                       p.fontMetrics().elidedText(text, Qt::ElideRight, width()-12));
        }
        if (pressed_ || !box.contains(hover_))
            return;
        const auto *s = pick(hover_);
        if (!s || std::abs(x(s->monoNs) - hover_.x()) > 24)
            return;
        const auto fm = p.fontMetrics();
        const QString title = s->channel + " / " + s->signal;
        const QString value = (s->valid ? number(s->value) + " " + s->unit + " " + s->enumLabel
                                        : QStringLiteral("无效")) +
            QStringLiteral("   ·   %1 s").arg(number(double(s->monoNs - scope_->originNs_) / Ns, 10));
        const int w = std::min(width(), std::max(fm.horizontalAdvance(title), fm.horizontalAdvance(value)) + 18);
        const int h = 2 * fm.height() + 10;
        const int left = int(hover_.x()) + 14;
        const QRect card(left + w <= width() ? left : std::max(0, left - w - 28),
                         std::clamp(int(hover_.y()) - h / 2, 0, std::max(0, height() - h)), w, h);
        p.setPen(QPen(theme.line));
        p.setBrush(theme.tooltipFill);
        p.drawRoundedRect(card, 4, 4);
        p.setPen(theme.secondary);
        p.drawText(card.adjusted(8, 5, -8, -5), Qt::AlignTop, fm.elidedText(title, Qt::ElideRight, w-16));
        p.setPen(theme.text);
        p.drawText(card.adjusted(8, 5, -8, -5), Qt::AlignBottom, fm.elidedText(value, Qt::ElideRight, w-16));
    }

    void wheelEvent(QWheelEvent *e) override {
        const auto box = plotRect();
        if (!scope_->timeInitialized_ || !box.contains(e->position()) || !e->angleDelta().y() ||
            e->modifiers().testFlag(Qt::ShiftModifier)) {
            e->ignore();
            return;
        }
        auto *combo = scope_->windowBox_;
        const int idx = combo->currentIndex() + (e->angleDelta().y() > 0 ? -1 : 1);
        if (idx < 0 || idx >= combo->count()) {
            e->ignore();
            return;
        }
        const double right = (box.right() - e->position().x()) / box.width();
        const qint64 delta = qRound64(right * (combo->itemData(idx).toInt() - scope_->durationSeconds_) * Ns);
        pin(scope_->endNs(), delta);
        combo->setCurrentIndex(idx);
    }

    void pin(qint64 base, qint64 delta) {
        QSignalBlocker block(scope_->followBox_);
        scope_->followBox_->setChecked(false);
        const qint64 max = std::numeric_limits<qint64>::max();
        scope_->pinnedEnd_ = delta > 0 && base > max - delta ? max : std::max<qint64>(0, base + delta);
    }

    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && plotRect().contains(e->position())) {
            pressed_ = true;
            press_ = e->position();
            pressEnd_ = scope_->endNs();
            setFocus();
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        hover_ = e->position();
        const double dx = hover_.x() - press_.x();
        if (pressed_ && scope_->timeInitialized_ && (dragging_ || std::abs(dx) >= QApplication::startDragDistance())) {
            dragging_ = true;
            setCursor(Qt::ClosedHandCursor);
            pin(pressEnd_, qRound64(-dx / plotRect().width() * scope_->durationSeconds_ * Ns));
            scope_->updateUi();
        } else
            update();
    }
    void leaveEvent(QEvent *) override {
        hover_ = {-1,-1};
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton || !pressed_)
            return;
        pressed_ = false;
        unsetCursor();
        update();
        if (dragging_) {
            dragging_ = false;
            return;
        }
        const auto *s = pick(e->position());
        if (!s)
            return;
        if (!e->modifiers().testFlag(Qt::ShiftModifier)) {
            scope_->setCursor(*s);
            return;
        }
        if (!s->valid)
            return;
        if (!a_.valid || b_.valid || SignalScope::key(a_) != SignalScope::key(*s) ||
            a_.epoch != s->epoch || a_.sourceKey != s->sourceKey) {
            a_ = *s;
            b_ = {};
        } else
            b_ = *s;
    }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Escape) {
            a_ = b_ = {};
            update();
        } else
            QWidget::keyPressEvent(e);
    }

    void contextMenuEvent(QContextMenuEvent *e) override {
        const auto visible = scope_->visibleIndices();
        const auto box = plotRect();
        for (int i = 0; scope_->scaleMode_ == 1 && i < visible.size(); ++i) {
            const auto lane = laneRect(box, i, visible.size());
            if (e->pos().y() < lane.top() || e->pos().y() > lane.bottom())
                continue;
            const auto &s = scope_->series_[visible[i]];
            const auto key = SignalScope::key(s.desc);
            const auto r = displayRange(s, scope_->startNs(), scope_->endNs());
            QDialog dialog(this);
            dialog.setWindowTitle(QStringLiteral("纵轴范围 · ") + s.desc.signal);
            QFormLayout form(&dialog);
            QLineEdit low(number(r.lo, 17)), high(number(r.hi, 17));
            form.addRow(QStringLiteral("下限"), &low);
            form.addRow(QStringLiteral("上限"), &high);
            QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            auto *automatic = buttons.addButton(QStringLiteral("自动量程"), QDialogButtonBox::ResetRole);
            form.addRow(&buttons);
            connect(automatic, &QPushButton::clicked, &dialog, [&] { dialog.done(2); });
            connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
                bool ok1, ok2;
                const double lo = low.text().toDouble(&ok1), hi = high.text().toDouble(&ok2);
                if (ok1 && ok2 && std::isfinite(lo) && std::isfinite(hi) && lo < hi)
                    dialog.accept();
                else
                    QMessageBox::warning(&dialog, dialog.windowTitle(), QStringLiteral("请输入有效数字，下限须小于上限。"));
            });
            const int result = dialog.exec();
            if (result == 2)
                limits_.remove(key);
            else if (result == QDialog::Accepted)
                limits_.insert(key, {low.text().toDouble(), high.text().toDouble()});
            update();
            return;
        }
    }
  public:
    void resetTools() {
        a_ = b_ = {};
        limits_.clear();
        update();
    }
};
SignalScope::SignalScope(QWidget *parent) : QWidget(parent) {
    refreshTimer_ = new QTimer(this);
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(150); // coalesced repaint budget, independent of acquisition
    connect(refreshTimer_, &QTimer::timeout, this, [this] {
        if (isVisible())
            updateUi();
    });

    setObjectName("SignalScope");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(5);
    auto *bar = new QHBoxLayout;
    bar->setSpacing(7);
    heading_ = new QLabel(QStringLiteral("信号趋势"), this);
    heading_->setObjectName("scopeTitle");
    theme::setRole(heading_, "section");
    heading_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    heading_->setToolTip(QStringLiteral("DBC 观察信号实际采样趋势"));
    bar->addWidget(heading_, 1);
    scaleBox_ = new QComboBox;
    scaleBox_->setObjectName("scopeScaleMode");
    scaleBox_->setToolTip(QStringLiteral("工程值分轨使用各自实际单位；归一化对比仅用于形态比较。"));
    scaleBox_->addItem(QStringLiteral("工程值分轨"), 1);
    scaleBox_->addItem(QStringLiteral("归一化对比"), 0);
    scaleBox_->setCurrentIndex(0);
    bar->addWidget(scaleBox_);
    windowBox_ = new QComboBox;
    windowBox_->setObjectName("scopeTimeWindow");
    windowBox_->setToolTip(QStringLiteral("时间窗口长度（ASC 使用原文件时标）"));
    for (int s : {2, 5, 10, 30, 60})
        windowBox_->addItem(QStringLiteral("%1 s").arg(s), s);
    windowBox_->setCurrentIndex(2);
    bar->addWidget(windowBox_);
    followBox_ = new QCheckBox(QStringLiteral("跟随"));
    followBox_->setObjectName("scopeFollow");
    followBox_->setToolTip(QStringLiteral("跟随最新显示；关闭仅冻结图形窗口，采集继续。"));
    followBox_->setChecked(true);
    bar->addWidget(followBox_);
    exportButton_ = new QPushButton(QStringLiteral("CSV"), this);
    exportButton_->setObjectName("scopeExportCsv");
    exportButton_->setToolTip(QStringLiteral("导出全部保留原始趋势样本 · 无法覆盖已有文件"));
    bar->addWidget(exportButton_);
    layout->addLayout(bar);
    summary_ = new QLabel(QStringLiteral("每条曲线按当前窗口独立 min–max 归一化，原始工程值见表。"));
    theme::setRole(summary_, "muted");
    summary_->setWordWrap(false);
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout->addWidget(summary_);
    canvas_ = new ScopeCanvas(this);
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName("scopePlotScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(canvas_);
    layout->addWidget(scroll, 1);
    cursorSummary_ = new QLabel(QStringLiteral("单击定位 · 滚轮缩放 · 拖动平移 · Shift+单击测量 · Esc 清除 · 分轨右键设量程"));
    cursorSummary_->setObjectName("scopeCursorSummary");
    theme::setRole(cursorSummary_, "evidence");
    theme::setState(cursorSummary_, "info");
    cursorSummary_->setWordWrap(false);
    cursorSummary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout->addWidget(cursorSummary_);
    legend_ = new QTableWidget(this);
    legend_->setObjectName("scopeLegend");
    legend_->setColumnCount(5);
    legend_->setHorizontalHeaderLabels({QStringLiteral("显示 / 信号"), QStringLiteral("单位"),
                                        QStringLiteral("窗口 min…max"), QStringLiteral("当前观测 / 原始值"),
                                        QStringLiteral("事件 / Δt")});
    legend_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    legend_->setSelectionBehavior(QAbstractItemView::SelectRows);
    legend_->setAlternatingRowColors(true);
    legend_->verticalHeader()->hide();
    legend_->verticalHeader()->setDefaultSectionSize(24);
    legend_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < 5; ++i)
        legend_->horizontalHeader()->setSectionResizeMode(i, QHeaderView::Interactive);
    legend_->setColumnWidth(1, 60);
    legend_->setColumnWidth(2, 124);
    legend_->setColumnWidth(3, 159);
    legend_->setColumnWidth(4, 138);
    legend_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    legend_->setShowGrid(false);
    legend_->setWordWrap(false);
    legend_->setAccessibleName(QStringLiteral("信号观察图例；左右移动或滚动查看全部列，回车定位当前行显示的真实事件"));
    legend_->installEventFilter(this);
    legend_->viewport()->installEventFilter(this);
    layout->addWidget(legend_);
    connect(scaleBox_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        scaleMode_ = scaleBox_->itemData(i).toInt();
        updateUi();
    });
    connect(windowBox_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        durationSeconds_ = windowBox_->itemData(idx).toInt();
        updateUi();
    });
    connect(followBox_, &QCheckBox::toggled, this, [this](bool follow) {
        if (!follow)
            pinnedEnd_ = timeInitialized_ ? latestNs_ : qint64(durationSeconds_) * Ns;
        updateUi();
    });
    connect(legend_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!rebuildingLegend_ && item->column() == 0 && item->row() < series_.size()) {
            series_[item->row()].visible = item->checkState() == Qt::Checked;
            updateCanvasGeometry();
            canvas_->update();
        }
    });
    connect(legend_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        activateLegendObservation(row);
    });
    connect(exportButton_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出保留原始趋势样本"), QStringLiteral("CanDesk_scope.csv"),
            QStringLiteral("CSV (*.csv)"), nullptr, QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty())
            return;
        QString err;
        if (!exportCsv(path, &err))
            QMessageBox::warning(this, QStringLiteral("CSV 未导出"), err);
        else
            QMessageBox::information(
                this, QStringLiteral("CSV 已导出"),
                QStringLiteral("导出 %1 个保留样本（全部曲线、包含无效/间断标记）。").arg(count_));
    });
    refreshTheme();
}
void SignalScope::refreshTheme() {
    exportButton_->setIcon(theme::icon("export"));
    // Dynamic colors are recalculated on every paint; update legend's stored
    // native foreground brushes immediately for runtime theme changes.
    rebuildingLegend_ = true;
    for (int i = 0; i < legend_->rowCount() && i < series_.size(); ++i)
        if (auto *item = legend_->item(i, 0))
            item->setForeground(curveColor(series_[i].color));
    rebuildingLegend_ = false;
    updateUi();
}
QString SignalScope::key(const ScopeSample &s) {
    return QString::number(s.channel.size()) + ':' + s.channel + '|' + QString::number(s.id) + '|' +
           (s.extended ? 'E' : 'S') + '|' + s.signal;
}
qsizetype SignalScope::sampleCost(const ScopeSample &s) {
    return sizeof(ScopeSample) +
           2 * (s.channel.size() + s.signal.size() + s.unit.size() + s.enumLabel.size() + s.gapReason.size() +
                s.sourceKey.size() + s.definitionKey.size()) +
           128;
}
void SignalScope::setSeries(const QVector<ScopeSample> &descriptors) {
    // Common per-batch refresh should not rebuild the table or rescan history.
    if (descriptors.size() == series_.size()) {
        bool unchanged = true;
        for (int i = 0; i < descriptors.size(); ++i)
            if (key(descriptors[i]) != key(series_[i].desc) ||
                (descriptors[i].unit != series_[i].desc.unit ||
                 descriptors[i].definitionKey != series_[i].desc.definitionKey)) {
                unchanged = false;
                break;
            }
        if (unchanged)
            return;
    }
    canvas_->resetTools();
    QVector<Series> next;
    QSet<QString> seen;
    for (auto d : descriptors) {
        d.seq = 0;
        d.monoNs = 0;
        d.value = 0;
        d.raw = 0;
        d.rawKnown = false;
        d.valid = true;
        d.enumLabel.clear();
        d.gapReason.clear();
        d.epoch = 0;
        d.sourceKey.clear();
        d.sourceSeq = 0;
        d.tx = false;
        const auto k = key(d);
        if (!validMeta(d) || seen.contains(k) || next.size() >= MaxSeries)
            continue;
        seen.insert(k);
        auto it =
            std::find_if(series_.begin(), series_.end(), [&](const Series &s) { return key(s.desc) == k; });
        if (it != series_.end() && it->desc.unit == d.unit && it->desc.definitionKey == d.definitionKey) {
            next.push_back(std::move(*it));
            next.back().desc = d;
        } else {
            Series s;
            s.desc = d;
            s.color = Colors[next.size() % MaxSeries];
            next.push_back(std::move(s));
        }
    }
    // Preserve color where possible but ensure every curve is visually distinct.
    QSet<QRgb> used;
    for (auto &s : next) {
        if (used.contains(s.color.rgb()))
            for (const auto &color : Colors)
                if (!used.contains(color.rgb())) {
                    s.color = color;
                    break;
                }
        used.insert(s.color.rgb());
    }
    series_ = std::move(next);
    count_ = 0;
    bytes_ = 0;
    for (const auto &s : series_)
        for (const auto &a : s.samples) {
            ++count_;
            bytes_ += sampleCost(a);
        }
    updateUi(true);
}
void SignalScope::dropFront(Series &s) {
    if (s.samples.empty())
        return;
    bytes_ -= sampleCost(s.samples.front());
    --count_;
    s.samples.pop_front();
    ++dropped_;
}
void SignalScope::trim() {
    for (auto &s : series_)
        while (s.samples.size() > MaxPerSeries)
            dropFront(s);
    while (count_ > MaxSamples || bytes_ > MaxBytes) {
        int oldest = -1;
        for (int i = 0; i < series_.size(); ++i)
            if (!series_[i].samples.empty() &&
                (oldest < 0 || series_[i].samples.front().monoNs < series_[oldest].samples.front().monoNs))
                oldest = i;
        if (oldest < 0)
            break;
        dropFront(series_[oldest]);
    }
}
void SignalScope::ingest(const QVector<ScopeSample> &samples) {
    // Bounded work per invocation (the model itself remains bounded separately).
    const qsizetype acceptedMax = 65536;
    const qsizetype size = std::min(samples.size(), acceptedMax);
    if (samples.size() > acceptedMax)
        dropped_ += samples.size() - acceptedMax;
    for (qsizetype i = 0; i < size; ++i) {
        ScopeSample a = samples[i];
        auto k = key(a);
        auto it =
            std::find_if(series_.begin(), series_.end(), [&](const Series &s) { return key(s.desc) == k; });
        if (it == series_.end())
            continue;
        if (a.definitionKey.isEmpty())
            a.definitionKey = it->desc.definitionKey;
        if (!validMeta(a) || a.monoNs < 0 || a.seq == 0 || a.unit != it->desc.unit ||
            (!it->desc.definitionKey.isEmpty() && a.definitionKey != it->desc.definitionKey)) {
            ++dropped_;
            it->pendingGap = true;
            it->pendingReason = QStringLiteral("拒绝无效事件元数据");
            continue;
        }
        if (!std::isfinite(a.value)) {
            a.valid = false;
            a.gapReason = QStringLiteral("非有限工程值");
            a.rawKnown = false;
            a.enumLabel.clear();
        }
        if (!a.valid) {
            a.rawKnown = false;
            a.enumLabel.clear();
            if (a.gapReason.isEmpty())
                a.gapReason = QStringLiteral("无有效工程值 / 非活动分支");
        }
        // Reject timestamp/seq regressions within one epoch. A new epoch with a
        // backwards clock restarts time origin rather than pretending continuity.
        if (!it->samples.empty()) {
            const auto &last = it->samples.back();
            const bool sameSource = a.sourceKey == last.sourceKey;
            if ((sameSource && a.epoch < last.epoch) ||
                ((a.epoch == last.epoch || !sameSource) && (a.seq <= last.seq || a.monoNs < last.monoNs))) {
                ++dropped_;
                it->pendingGap = true;
                it->pendingReason = QStringLiteral("重复/倒序事件被拒绝");
                continue;
            }
            if (sameSource && a.epoch != last.epoch && a.monoNs < last.monoNs) {
                for (auto &s : series_) {
                    while (!s.samples.empty())
                        dropFront(s);
                    s.pendingGap = true;
                    s.pendingReason = QStringLiteral("采集时基重置");
                }
                timeInitialized_ = false;
                hasCursor_ = false;
            } else if (!sameSource && !a.sourceKey.isEmpty() && !last.sourceKey.isEmpty() &&
                       a.gapReason.isEmpty())
                a.gapReason = QStringLiteral("数据源变更");
            else if (a.epoch != last.epoch && a.gapReason.isEmpty())
                a.gapReason = QStringLiteral("采集 epoch 变更");
        }
        if (it->pendingGap) {
            if (a.gapReason.isEmpty())
                a.gapReason = it->pendingReason;
            it->pendingGap = false;
            it->pendingReason.clear();
        }
        if (!timeInitialized_) {
            originNs_ = latestNs_ = a.monoNs;
            timeInitialized_ = true;
            if (!following() && !hasCursor_)
                pinnedEnd_ = a.monoNs;
        } else {
            latestNs_ = std::max(latestNs_, a.monoNs);
            originNs_ = std::min(originNs_, a.monoNs);
        }
        bytes_ += sampleCost(a);
        ++count_;
        it->samples.push_back(std::move(a));
        trim();
    }
    if (isVisible() && !refreshTimer_->isActive())
        refreshTimer_->start();
}
void SignalScope::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    updatePaneLayout();
    updateUi();
}
void SignalScope::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    updatePaneLayout();
}
void SignalScope::updatePaneLayout() {
    if (!legend_)
        return;
    const bool compact = width() < 660, shortPane = height() < 355;
    const bool changed = compact != compactLegend_ || shortPane != shortPane_;
    auto *header = legend_->horizontalHeader();
    if (compact != compactLegend_) {
        if (compact) {
            wideHeaderState_ = header->saveState();
            header->setMinimumSectionSize(28);
            header->setSectionResizeMode(0, QHeaderView::Interactive);
            // Identity, engineering value and provenance come first. Unit and
            // range remain real (scrollable) columns rather than lost options.
            header->moveSection(header->visualIndex(3), 1);
            header->moveSection(header->visualIndex(4), 2);
        } else if (!wideHeaderState_.isEmpty()) {
            header->restoreState(wideHeaderState_);
        }
        legend_->horizontalScrollBar()->setValue(0);
    }
    compactLegend_ = compact;
    shortPane_ = shortPane;
    if (changed) {
        auto *box = static_cast<QVBoxLayout *>(layout());
        box->setContentsMargins(compact || shortPane ? 5 : 10, shortPane ? 3 : 8,
                                compact || shortPane ? 5 : 10, shortPane ? 3 : 8);
        box->setSpacing(shortPane ? 2 : 5);
        summary_->setVisible(!shortPane);
        legend_->horizontalHeaderItem(0)->setText(compact ? QStringLiteral("信号 / 来源")
                                                          : QStringLiteral("显示 / 信号"));
        legend_->horizontalHeaderItem(3)->setText(compact ? QStringLiteral("观测值")
                                                          : QStringLiteral("当前观测 / 原始值"));
        updateUi();
    }
    sizeLegend();
}
void SignalScope::sizeLegend() {
    if (!legend_ || sizingLegend_)
        return;
    sizingLegend_ = true;
    const int rowHeight = std::max(24, legend_->fontMetrics().height() + 7);
    legend_->verticalHeader()->setDefaultSectionSize(rowHeight);
    auto *header = legend_->horizontalHeader();
    const int visibleRows = std::clamp(int(series_.size()), 1, shortPane_ ? 1 : 4);
    const auto *scroll = legend_->horizontalScrollBar();
    const int chrome = header->sizeHint().height() + 2 * legend_->frameWidth() +
                       (compactLegend_ || scroll->maximum() > 0 ? scroll->sizeHint().height() : 0);
    // Never pin all rows into the outer widget's *minimum*: let the chart
    // grow, and keep the remaining measurements reachable in the real table.
    legend_->setMinimumHeight(chrome + rowHeight);
    legend_->setMaximumHeight(std::max(chrome + rowHeight, std::min(145, chrome + visibleRows * rowHeight)));
    if (compactLegend_) {
        const int w = std::max(120, legend_->viewport()->width());
        const int first = w * 35 / 100, value = w * 27 / 100;
        header->resizeSection(0, first);
        header->resizeSection(3, value);
        header->resizeSection(4, w - first - value);
    }
    sizingLegend_ = false;
}
void SignalScope::clear() {
    canvas_->resetTools();
    for (auto &s : series_) {
        s.samples.clear();
        s.pendingGap = false;
        s.pendingReason.clear();
    }
    count_ = 0;
    bytes_ = 0;
    dropped_ = 0;
    originNs_ = latestNs_ = pinnedEnd_ = 0;
    timeInitialized_ = false;
    hasCursor_ = false;
    cursorExternal_ = false;
    cursorSeq_ = 0;
    updateUi();
}
void SignalScope::setFollow(bool follow) {
    followBox_->setChecked(follow);
}
bool SignalScope::following() const {
    return followBox_->isChecked();
}
void SignalScope::setWindowSeconds(int s) {
    const int i = windowBox_->findData(s);
    if (i >= 0)
        windowBox_->setCurrentIndex(i);
}
int SignalScope::windowSeconds() const {
    return durationSeconds_;
}
void SignalScope::setScaleMode(int mode) {
    const int i = scaleBox_->findData(mode);
    if (i >= 0)
        scaleBox_->setCurrentIndex(i);
}
int SignalScope::scaleMode() const {
    return scaleMode_;
}
int SignalScope::retainedSampleCount() const {
    return count_;
}
qsizetype SignalScope::retainedBytes() const {
    return bytes_;
}
int SignalScope::seriesCount() const {
    return series_.size();
}
qint64 SignalScope::endNs() const {
    if (!timeInitialized_ && !(hasCursor_ && !following()))
        return qint64(durationSeconds_) * Ns;
    return following() ? latestNs_ : pinnedEnd_;
}
qint64 SignalScope::startNs() const {
    return endNs() - qint64(durationSeconds_) * Ns;
}
QVector<int> SignalScope::visibleIndices() const {
    QVector<int> result;
    for (int i = 0; i < series_.size(); ++i)
        if (series_[i].visible)
            result.push_back(i);
    return result;
}
const ScopeSample *SignalScope::nearest(const Series &s, qint64 ns, bool displayedOnly) const {
    const ScopeSample *best = nullptr;
    quint64 diff = std::numeric_limits<quint64>::max();
    for (const auto &q : s.samples) {
        if (displayedOnly && (q.monoNs < startNs() || q.monoNs > endNs()))
            continue;
        const quint64 d = q.monoNs >= ns ? quint64(q.monoNs) - quint64(ns) : quint64(ns) - quint64(q.monoNs);
        if (d < diff) {
            best = &q;
            diff = d;
        }
    }
    return best;
}
const ScopeSample *SignalScope::exactSample(const Series &s) const {
    if (!hasCursor_)
        return nullptr;
    for (const auto &q : s.samples)
        if (q.seq == cursorSeq_ && q.monoNs == cursorNs_)
            return &q;
    return nullptr;
}
void SignalScope::revealCursor() {
    if (!hasCursor_ || (cursorNs_ >= startNs() && cursorNs_ <= endNs()))
        return;
    if (following()) {
        QSignalBlocker blocker(followBox_);
        followBox_->setChecked(false);
    }
    const qint64 half = qint64(durationSeconds_) * Ns / 2;
    pinnedEnd_ = cursorNs_ > std::numeric_limits<qint64>::max() - half ? std::numeric_limits<qint64>::max()
                                                                       : cursorNs_ + half;
}
void SignalScope::updateCursorSummary() {
    if (!hasCursor_) {
        cursorSummary_->setText(QStringLiteral("单击定位 · 滚轮缩放 · 拖动平移 · Shift+单击测量 · Esc 清除 · 分轨右键设量程"));
        cursorSummary_->setToolTip({});
        return;
    }
    const ScopeSample *exact = nullptr;
    int matched = 0;
    for (const auto &s : series_)
        if (const auto *q = exactSample(s)) {
            if (!exact)
                exact = q;
            ++matched;
        }
    const auto prefix = cursorExternal_ ? QStringLiteral("共享时间游标") : QStringLiteral("事件游标");
    const QString outside =
        cursorNs_ < startNs() || cursorNs_ > endNs() ? QStringLiteral(" · 游标在窗口外") : QString();
    if (exact) {
        cursorSummary_->setText(QStringLiteral("%1 · 同帧 #%2 · %3 s · %4 个精确观测")
                                    .arg(prefix)
                                    .arg(cursorSeq_)
                                    .arg(number(double(cursorNs_ - originNs_) / Ns))
                                    .arg(matched) +
                                outside);
        cursorSummary_->setToolTip(
            (property("externalAscTime").toBool() ? QStringLiteral("asc_time_ns=")
                                                  : QStringLiteral("host_mono_ns=")) +
            QStringLiteral("%1 · exact seq=%2 · 必须时间和序号均一致；其他曲线仅为邻近观测")
                .arg(cursorNs_)
                .arg(cursorSeq_) +
            QStringLiteral("\n") + property("recordTimeDetail").toString());
    } else {
        cursorSummary_->setText(QStringLiteral("%1 · #%2 · %3 s · 无精确观测样本；下表仅列邻近观测及 Δt")
                                    .arg(prefix)
                                    .arg(cursorSeq_)
                                    .arg(number(double(cursorNs_ - originNs_) / Ns)) +
                                outside);
        cursorSummary_->setToolTip(
            (property("externalAscTime").toBool() ? QStringLiteral("asc_time_ns=")
                                                  : QStringLiteral("host_mono_ns=")) +
            QStringLiteral("%1 · 未找到同序号且同时间的保留样本；不做插值").arg(cursorNs_) +
            QStringLiteral("\n") + property("recordTimeDetail").toString());
    }
}
void SignalScope::syncExternalEvent(quint64 seq, qint64 monoNs) {
    if (!seq || monoNs < 0) {
        hasCursor_ = false;
        cursorExternal_ = false;
        updateUi();
        return;
    }
    hasCursor_ = true;
    cursorExternal_ = true;
    cursorSeq_ = seq;
    cursorNs_ = monoNs;
    revealCursor();
    updateUi(); // deliberately no selection signal
}
void SignalScope::setCursor(const ScopeSample &q) {
    const quint64 seq = q.seq;
    const qint64 ns = q.monoNs;
    hasCursor_ = true;
    cursorExternal_ = false;
    cursorNs_ = ns;
    cursorSeq_ = seq;
    revealCursor();
    updateUi();
    emit eventSelected(seq);
    emit sampleSelected(seq, ns);
}
quint64 SignalScope::selectNearest(qint64 ns, const QString &channel, const QString &signal) {
    if (ns < 0)
        return 0;
    const ScopeSample *best = nullptr;
    quint64 d0 = std::numeric_limits<quint64>::max();
    for (const auto &s : series_)
        if ((channel.isEmpty() || s.desc.channel == channel) &&
            (signal.isEmpty() || s.desc.signal == signal)) {
            const auto *q = nearest(s, ns, false);
            if (q) {
                const quint64 d = q->monoNs >= ns ? quint64(q->monoNs - ns) : quint64(ns - q->monoNs);
                if (d < d0) {
                    d0 = d;
                    best = q;
                }
            }
        }
    if (!best)
        return 0;
    const quint64 seq = best->seq;
    setCursor(*best);
    return seq;
}
void SignalScope::buildLegend() {
    rebuildingLegend_ = true;
    legend_->setRowCount(series_.size());
    for (int row = 0; row < series_.size(); ++row) {
        const auto &s = series_[row];
        auto *a = new QTableWidgetItem(
            QStringLiteral("%1 · %2%3 / %4")
                .arg(s.desc.channel, idText(s.desc.id), s.desc.extended ? " EXT" : "", s.desc.signal));
        a->setFlags(a->flags() | Qt::ItemIsUserCheckable);
        a->setCheckState(s.visible ? Qt::Checked : Qt::Unchecked);
        a->setForeground(curveColor(s.color));
        a->setToolTip(a->text());
        legend_->setItem(row, 0, a);
        for (int col = 1; col < 5; ++col)
            legend_->setItem(row, col, new QTableWidgetItem);
    }
    rebuildingLegend_ = false;
    sizeLegend();
}
void SignalScope::updateLegend() {
    rebuildingLegend_ = true;
    for (int row = 0; row < series_.size(); ++row) {
        auto &s = series_[row];
        auto r = rangeOf(s.samples, startNs(), endNs());
        auto *name = legend_->item(row, 0);
        name->setText(compactLegend_ ? QStringLiteral("%1 · %2 / %3%4")
                                           .arg(s.desc.signal, s.desc.channel, idText(s.desc.id),
                                                s.desc.extended ? QStringLiteral(" EXT") : QString())
                                     : name->toolTip());
        legend_->item(row, 1)->setText(s.desc.unit);
        legend_->item(row, 1)->setToolTip(s.desc.unit);
        legend_->item(row, 2)->setText(r.any ? number(r.lo, 6) + " … " + number(r.hi, 6) : "—");
        legend_->item(row, 2)->setToolTip(r.any ? QStringLiteral("窗口实际范围：%1 … %2 %3")
                                                      .arg(number(r.lo, 17), number(r.hi, 17), s.desc.unit)
                                                : QString());
        const auto *exact = exactSample(s);
        const ScopeSample *q = exact;
        if (!q && hasCursor_)
            q = nearest(s, cursorNs_, true);
        else if (!q) {
            // No cursor: the latest observed event in the visible window,
            // including the latest sequence when multiple frames share a time.
            for (auto it = s.samples.rbegin(); it != s.samples.rend() && it->monoNs >= startNs(); ++it)
                if (it->monoNs <= endNs()) {
                    q = &*it;
                    break;
                }
        }
        QString value = "—", event = "—";
        if (q) {
            value = q->valid ? number(q->value, 9) : QStringLiteral("无效");
            if (compactLegend_ && q->valid && !q->unit.isEmpty())
                value += " " + q->unit;
            QString fullValue = q->valid ? number(q->value, 17) : QStringLiteral("无效");
            if (q->rawKnown) {
                const auto raw = QStringLiteral(" [raw %1]").arg(q->raw);
                if (!compactLegend_)
                    value += raw;
                fullValue += raw;
            }
            if (!q->enumLabel.isEmpty()) {
                value += QStringLiteral(" ") + q->enumLabel;
                fullValue += QStringLiteral(" ") + q->enumLabel;
            }
            event = QStringLiteral("#%1").arg(q->seq);
            if (hasCursor_) {
                if (exact)
                    event = QStringLiteral("同帧 ") + event;
                else
                    event = QStringLiteral("邻近 ") + event +
                            QStringLiteral("  Δ%1ms").arg(number(double(q->monoNs - cursorNs_) / 1e6, 5));
            }
            legend_->item(row, 3)->setToolTip(
                q->valid ? QStringLiteral("工程值完整精度：%1 %2（表格显示精简；CSV 保存完整值）")
                               .arg(fullValue, q->unit)
                         : gapDisplay(*q));
            legend_->item(row, 4)->setToolTip(
                QStringLiteral("%1 %2 ns / epoch %3 · %4 / source seq %5 · %6")
                    .arg(property("recordTimeLabel").toString().isEmpty()
                             ? (property("externalAscTime").toBool() ? QStringLiteral("ASC 文件时间")
                                                                     : QStringLiteral("本机单调时标"))
                             : property("recordTimeLabel").toString())
                    .arg(q->monoNs)
                    .arg(q->epoch)
                    .arg(q->sourceKey)
                    .arg(q->sourceSeq)
                    .arg((property("historicalDirection").toBool() ? QStringLiteral("历史 ") : QString()) +
                         (q->tx ? QStringLiteral("TX") : QStringLiteral("RX"))) +
                QStringLiteral("\n") + property("recordTimeDetail").toString());
        }
        if (!q) {
            legend_->item(row, 3)->setToolTip({});
            legend_->item(row, 4)->setToolTip({});
        }
        // Store what was actually painted. A newer sample can arrive before the
        // next coalesced repaint, including at exactly the same host timestamp.
        legend_->item(row, 4)->setData(Qt::UserRole, q ? QVariant::fromValue(q->seq) : QVariant());
        legend_->item(row, 4)->setData(Qt::UserRole + 1, q ? QVariant::fromValue(q->monoNs) : QVariant());
        legend_->item(row, 4)->setData(Qt::UserRole + 2, q ? QVariant::fromValue(q->epoch) : QVariant());
        legend_->item(row, 4)->setData(Qt::UserRole + 3, q ? QVariant(q->sourceKey) : QVariant());
        legend_->item(row, 4)->setData(Qt::UserRole + 4, q ? QVariant::fromValue(q->sourceSeq) : QVariant());
        legend_->item(row, 3)->setText(value);
        legend_->item(row, 4)->setText(event);
        legend_->item(row, 3)->setForeground(q && !q->valid ? theme::color(theme::Tone::Warning)
                                                            : theme::tokens().text);
        legend_->item(row, 4)->setForeground(exact ? theme::color(theme::Tone::Primary)
                                                   : theme::tokens().secondary);
    }
    rebuildingLegend_ = false;
}
void SignalScope::updateCanvasGeometry() {
    const int lanes = visibleIndices().size();
    canvas_->setMinimumHeight(scaleMode_ == 1 ? std::max(150, 57 + 56 * lanes) : 150);
}
void SignalScope::updateUi(bool rebuild) {
    if (rebuild)
        buildLegend();
    updateCanvasGeometry();
    updateLegend();
    updateCursorSummary();
    canvas_->update();
    const auto mode =
        scaleMode_ == 1
            ? QStringLiteral("工程值分轨 · 各轨按可见实际最小/最大值独立定标，单位见左侧；离散阶梯仅视觉连接")
            : QStringLiteral("各曲线独立 min–max 归一化 · 不同单位不能比较纵坐标；实际值见表");
    summary_->setText(QStringLiteral("%1/%2 轨 · %3 · %4 样本 · 丢弃 %5 · 断点不连线")
                          .arg(visibleIndices().size())
                          .arg(series_.size())
                          .arg(following() ? QStringLiteral("实时跟随") : QStringLiteral("显示冻结"))
                          .arg(count_)
                          .arg(dropped_));
    summary_->setToolTip(mode + QStringLiteral("；点为真实样本，超过 1 s / 无效 / epoch 断开，不插值。"));
    heading_->setText(shortPane_ ? (dropped_ ? QStringLiteral("丢弃 %1").arg(dropped_)
                                             : QStringLiteral("%1/%2 轨").arg(visibleIndices().size()).arg(series_.size()))
                                 : QStringLiteral("信号趋势"));
    heading_->setToolTip(summary_->text() + QStringLiteral("\n") + summary_->toolTip());
    heading_->setAccessibleDescription(heading_->toolTip());
    if (cursorSummary_->property("rdState").toString() !=
        (hasCursor_ ? QStringLiteral("info") : QStringLiteral("muted")))
        theme::setState(cursorSummary_, hasCursor_ ? "info" : "muted");
}
QJsonObject SignalScope::config() const {
    return {{"windowSeconds", durationSeconds_}, {"follow", following()}, {"scaleMode", scaleMode_}};
}
void SignalScope::applyConfig(const QJsonObject &o) {
    setWindowSeconds(o.value("windowSeconds").toInt(10));
    setFollow(o.value("follow").toBool(true));
    setScaleMode(o.value("scaleMode").toInt(0)); // absent: legacy overlay
}
bool SignalScope::exportCsv(const QString &path, QString *e) const {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        if (e)
            *e = QStringLiteral("无法创建新文件（不会覆盖已有文件）：%1").arg(file.errorString());
        return false;
    }
    auto write = [&](const QByteArray &b) { return file.write(b) == b.size(); };
    const auto timeCol =
        property("externalAscTime").toBool() ? QByteArray("asc_time_ns") : QByteArray("host_mono_ns");
    bool ok = write(QByteArray("channel,can_id,id_format,signal,unit,seq,") + timeCol +
                    ",epoch,source_key,source_seq,"
                    "direction,valid,physical,raw_integer,enum_label,gap_reason,definition_key\r\n");
    for (const auto &s : series_)
        for (const auto &q : s.samples) {
            if (!ok)
                break;
            QStringList a = {csvCell(q.channel, true),
                             csvCell(idText(q.id)),
                             q.extended ? "extended" : "standard",
                             csvCell(q.signal, true),
                             csvCell(q.unit, true),
                             QString::number(q.seq),
                             QString::number(q.monoNs),
                             QString::number(q.epoch),
                             csvCell(q.sourceKey, true),
                             QString::number(q.sourceSeq),
                             q.tx ? "TX" : "RX",
                             q.valid ? "1" : "0",
                             q.valid ? QString::number(q.value, 'g', 17) : QString(),
                             q.rawKnown ? QString::number(q.raw) : QString(),
                             csvCell(q.enumLabel, true),
                             csvCell(q.gapReason, true),
                             csvCell(q.definitionKey, true)};
            ok = write((a.join(',') + "\r\n").toUtf8());
        }
    if (ok)
        ok = file.flush();
    if (!ok) {
        const auto reason = file.errorString();
        file.close();
        file.remove();
        if (e)
            *e = QStringLiteral("CSV 写入失败：%1").arg(reason);
        return false;
    }
    file.close();
    if (e)
        e->clear();
    return true;
}
void SignalScope::activateLegendObservation(int row) {
    if (row < 0 || row >= series_.size())
        return;
    const auto *cell = legend_->item(row, 4);
    if (!cell || !cell->data(Qt::UserRole).isValid())
        return;
    const quint64 seq = cell->data(Qt::UserRole).toULongLong();
    const qint64 ns = cell->data(Qt::UserRole + 1).toLongLong();
    for (const auto &sample : series_[row].samples)
        if (sample.seq == seq && sample.monoNs == ns &&
            sample.epoch == cell->data(Qt::UserRole + 2).toULongLong() &&
            sample.sourceKey == cell->data(Qt::UserRole + 3).toString() &&
            sample.sourceSeq == cell->data(Qt::UserRole + 4).toULongLong()) {
            setCursor(sample);
            return;
        }
    // Evicted between paints: never silently navigate to a substitute.
    updateUi();
}
bool SignalScope::eventFilter(QObject *object, QEvent *event) {
    if (legend_ && object == legend_->viewport() && event->type() == QEvent::Resize)
        sizeLegend();
    if (object == legend_ && event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
            key->modifiers() == Qt::NoModifier) {
            if (!key->isAutoRepeat())
                activateLegendObservation(legend_->currentRow());
            return true;
        }
    }
    return QWidget::eventFilter(object, event);
}
} // namespace rd
