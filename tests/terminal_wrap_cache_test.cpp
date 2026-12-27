// SPDX-License-Identifier: MIT
#include "ui/terminal_highlight_delegate.h"
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCheckBox>
#include <QDebug>
#include <QEventLoop>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QImage>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPointer>
#include <QScrollBar>
#include <QStyleOptionViewItem>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <array>

using namespace rd;
namespace {
int failures = 0;
void check(bool ok, const QString &what) {
    failures += !ok;
    qInfo().noquote() << (ok ? "PASS" : "FAIL") << what;
}
void settle(int ms = 0) {
    if (ms > 0) {
        QEventLoop wait;
        QTimer::singleShot(ms, &wait, &QEventLoop::quit);
        wait.exec();
    }
    QApplication::processEvents();
}
QStyleOptionViewItem option(QListWidget &list, int width = -1) {
    QStyleOptionViewItem o;
    o.initFrom(&list);
    o.widget = &list;
    o.direction = list.layoutDirection();
    o.locale = list.locale();
    o.font = list.font();
    o.fontMetrics = QFontMetrics(o.font);
    o.rect = QRect(0, 0, width < 0 ? list.viewport()->width() : width, 30);
    o.features = QStyleOptionViewItem::WrapText;
    o.displayAlignment = Qt::AlignLeft | Qt::AlignVCenter;
    return o;
}
TerminalHighlightDelegate *delegate(QListWidget *list) {
    return list ? dynamic_cast<TerminalHighlightDelegate *>(list->itemDelegate()) : nullptr;
}
TerminalHighlightDelegate *configure(QListWidget &list, bool cache) {
    auto *d = new TerminalHighlightDelegate(&list, cache);
    list.setItemDelegate(d);
    list.setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    list.setWordWrap(true);
    list.setUniformItemSizes(false);
    list.setResizeMode(QListView::Adjust);
    list.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    return d;
}
QListWidgetItem *row(QListWidget &list, const QString &payload, const QString &prefix, quint64 seq) {
    auto *item = new QListWidgetItem(prefix + payload, &list);
    TerminalLine line;
    line.text = payload;
    line.firstSeq = line.lastSeq = seq;
    line.fragmentSeqs = {seq};
    line.fragmentRefsComplete = true;
    item->setData(Qt::UserRole + 3, QVariant::fromValue(line));
    item->setData(Qt::UserRole + 4, prefix.size());
    item->setData(Qt::UserRole + 5, payload.size());
    return item;
}
bool allHints(QListWidget &cached, QListWidget &uncached, int requestedWidth = -1, bool selected = false) {
    auto *a = delegate(&cached), *b = delegate(&uncached);
    if (!a || !b || cached.count() != uncached.count()) return false;
    auto oa = option(cached, requestedWidth), ob = option(uncached, requestedWidth);
    if (selected) { oa.state |= QStyle::State_Selected; ob.state |= QStyle::State_Selected; }
    bool equal = true;
    // A first pass warms the entire retained set. Test the warm results
    // against the exact original uncached algorithm and the same full QSize.
    for (int i = 0; i < cached.count(); ++i)
        a->sizeHint(oa, cached.model()->index(i, 0));
    for (int i = 0; i < cached.count(); ++i) {
        const auto got = a->sizeHint(oa, cached.model()->index(i, 0));
        const auto want = b->sizeHint(ob, uncached.model()->index(i, 0));
        equal &= got == want && cached.item(i)->text() == uncached.item(i)->text();
    }
    return equal && a->wrapCacheBytes() <= 1024 * 1024 && a->wrapCacheEntries() <= 4096 &&
           b->wrapCacheBytes() == 0 && b->wrapCacheEntries() == 0;
}
bool nativeGeometry(QListWidget &a, QListWidget &b) {
    a.doItemsLayout(); b.doItemsLayout();
    settle(30);
    if (a.viewport()->size() != b.viewport()->size() || a.count() != b.count()) return false;
    bool ok = true;
    for (int i = 0; i < a.count(); ++i) {
        const auto ar = a.visualItemRect(a.item(i)), br = b.visualItemRect(b.item(i));
        ok &= ar.size() == br.size();
    }
    a.scrollToBottom(); b.scrollToBottom();
    settle(20);
    const auto ar = a.visualItemRect(a.item(a.count()-1)), br = b.visualItemRect(b.item(b.count()-1));
    return ok && a.verticalScrollBar()->value() == a.verticalScrollBar()->maximum() &&
           b.verticalScrollBar()->value() == b.verticalScrollBar()->maximum() &&
           a.verticalScrollBar()->maximum() == b.verticalScrollBar()->maximum() &&
           ar.size() == br.size() && ar.intersects(a.viewport()->rect()) && br.intersects(b.viewport()->rect());
}
bool actualRowsEqual(TerminalPanel &panel) {
    auto *list = panel.findChild<QListWidget *>("terminalLines");
    auto *cached = delegate(list);
    if (!list || !cached) return false;
    TerminalHighlightDelegate uncached(list, false);
    if (!uncached.setRules(panel.highlightRules())) return false;
    const auto opt = option(*list);
    bool same = true;
    for (int i = 0; i < list->count(); ++i) {
        const auto index = list->model()->index(i, 0);
        same &= cached->sizeHint(opt, index) == uncached.sizeHint(opt, index);
    }
    return same && cached->wrapCacheBytes() <= 1024 * 1024 && cached->wrapCacheEntries() <= 4096;
}
RawEvent fixture(int role, int i, QByteArray *expected) {
    RawEvent e;
    e.serial = role == 2;
    e.channel = e.serial ? "COM7" : "CAN0";
    e.can.id = role == 0 ? 0x580 : role == 1 ? 0x100 : 0;
    e.data = QByteArray(1, char('A' + role)) + QByteArray::number(i) + "\r\n";
    if (!e.serial) e.can.data = e.data;
    *expected = e.data;
    return e;
}
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    theme::apply(app, theme::Density::Compact, theme::Appearance::Light);
    const bool expectHiDpi = qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI");
    QListWidget cached, uncached;
    auto *cachedDelegate = configure(cached, true), *uncachedDelegate = configure(uncached, false);
    cached.resize(410, 250); uncached.resize(410, 250);
    cached.show(); uncached.show();
    settle(30);
    qInfo() << "native wrapping context" << cached.size() << cached.viewport()->size()
            << "DPR" << cached.devicePixelRatioF() << "font" << cached.font();
    check(!expectHiDpi || cached.devicePixelRatioF() > 1.1, "requested actual fractional-DPI native window");
    const QString emoji = QString::fromUcs4(U"\U0001F600");
    const QString samePayload = QStringLiteral("WARN 同一载荷 alpha beta gamma delta 可换行");
    const QStringList payloads{
        QStringLiteral("INFO short"), samePayload, samePayload, QStringLiteral("ERROR ") + QString(180, 'W'),
        QStringLiteral("WARN 混合 Unicode é e\u0301 ") + emoji + QStringLiteral(" 终端折行"),
        QStringLiteral("DEBUG tab\tcolumns\twide and line\nbreak"),
        QStringLiteral("ERROR Arabic العربية שלום mixed LTR"), QStringLiteral("TRACE empty"), QString()
    };
    for (int i = 0; i < payloads.size(); ++i) {
        const auto prefix = i == 2 ? QStringLiteral("0000000000000012.388 TX extended metadata  ") : QStringLiteral("02.500 RX  ");
        row(cached, payloads[i], prefix, i + 1);
        row(uncached, payloads[i], prefix, i + 1);
    }
    for (auto *l : {&cached, &uncached}) {
        l->item(6)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        l->item(0)->setSizeHint(QSize(130, 25));
        l->item(7)->setData(Qt::UserRole + 3, QVariant()); // ordinary Qt base only
    }
    cachedDelegate->clearCache();
    uncachedDelegate->clearCache();
    check(allHints(cached, uncached) && cachedDelegate->wrapCacheEntries() > 0 &&
          uncachedDelegate->wrapCacheEntries() == 0, "warm/cold exact QSize for full display, Unicode/bidi/tabs/empty and non-Terminal row");
    check(cachedDelegate->cacheBytes() == 0 && uncachedDelegate->cacheBytes() == 0,
          "sizeHint cache does not populate existing regex matching cache");
    check(nativeGeometry(cached, uncached), "first native wrapped layout and bottom viewport match cold reference");
    check(allHints(cached, uncached, 0) && allHints(cached, uncached, 240, true),
          "fallback viewport and selected-state sizes remain exactly uncached");
    for (auto *l : {&cached, &uncached}) l->item(0)->setSizeHint(QSize(177, 257));
    const auto baseChanged = cachedDelegate->sizeHint(option(cached), cached.model()->index(0, 0));
    check(allHints(cached, uncached) && baseChanged.width() == 177 && baseChanged.height() >= 257,
          "same cached text still respects changed explicit native SizeHintRole/base width and height");
    for (auto *l : {&cached, &uncached}) l->item(0)->setSizeHint(QSize());

    // Same public font attributes may carry a different hidden paint-device DPI.
    // The native base is deliberately pinned small so a reference height
    // difference must come from the actual conservative bold text layout.
    QImage dpi96(4, 4, QImage::Format_RGB32), dpi192(4, 4, QImage::Format_RGB32);
    dpi96.setDotsPerMeterX(3780); dpi96.setDotsPerMeterY(3780);
    dpi192.setDotsPerMeterX(7560); dpi192.setDotsPerMeterY(7560);
    auto fontSpec = cached.font(); fontSpec.setPointSizeF(10);
    const QFont font96(fontSpec, &dpi96), font192(fontSpec, &dpi192);
    for (auto *l : {&cached, &uncached}) l->item(3)->setSizeHint(QSize(80, 1));
    auto a96 = option(cached, 220), b96 = option(uncached, 220);
    auto a192 = a96, b192 = b96;
    a96.font = b96.font = font96; a96.fontMetrics = b96.fontMetrics = QFontMetrics(font96);
    a192.font = b192.font = font192; a192.fontMetrics = b192.fontMetrics = QFontMetrics(font192);
    const auto ai = cached.model()->index(3, 0), bi = uncached.model()->index(3, 0);
    const auto ref96 = uncachedDelegate->sizeHint(b96, bi), ref192 = uncachedDelegate->sizeHint(b192, bi);
    qInfo() << "paint-device font DPI reference" << QFontMetricsF(font96).fontDpi()
            << QFontMetricsF(font192).fontDpi() << "font equality" << (font96 == font192)
            << "heights" << ref96 << ref192;
    check(QFontMetricsF(font96).fontDpi() != QFontMetricsF(font192).fontDpi() &&
          ref96.height() != ref192.height() &&
          cachedDelegate->sizeHint(a96, ai) == ref96 && cachedDelegate->sizeHint(a96, ai) == ref96 &&
          cachedDelegate->sizeHint(a192, ai) == ref192 && cachedDelegate->sizeHint(a192, ai) == ref192 &&
          cachedDelegate->sizeHint(a96, ai) == ref96,
          "same text/view/width but different true QFont paint-device DPI never reuses stale height");
    for (auto *l : {&cached, &uncached}) l->item(3)->setSizeHint(QSize());

    for (const int width : {280, 190, 620, 280}) {
        cached.resize(width, 240); uncached.resize(width, 240);
        settle(40);
        check(allHints(cached, uncached) && nativeGeometry(cached, uncached),
              QStringLiteral("real native width %1 including resize back preserves every cached/reference hint").arg(width));
    }
    for (auto *l : {&cached, &uncached}) {
        auto font = l->font();
        font.setPointSize(11);
        l->setFont(font);
        auto special = font;
        special.setPixelSize(14);
        special.setStretch(135);
        special.setLetterSpacing(QFont::AbsoluteSpacing, 1.25);
        l->item(3)->setFont(special);
        l->setLayoutDirection(Qt::RightToLeft);
    }
    theme::setAppearance(app, theme::Appearance::Dark);
    settle(40);
    check(allHints(cached, uncached, 0, true) && nativeGeometry(cached, uncached),
          "dark 11pt, exact mixed FontRole pixel/stretch/spacing, RTL and native wrapped sizing");
    auto invalid = TerminalHighlightEngine::defaults();
    invalid[0].pattern = "("; invalid[0].regex = true;
    const auto beforeInvalid = cachedDelegate->wrapCacheBytes();
    check(!cachedDelegate->setRules(invalid) && cachedDelegate->wrapCacheBytes() == beforeInvalid,
          "failed rule edit preserves existing cache and rules");
    auto noBold = TerminalHighlightEngine::defaults();
    for (auto &r : noBold) r.bold = false;
    check(cachedDelegate->setRules(noBold) && uncachedDelegate->setRules(noBold) &&
          allHints(cached, uncached) && cachedDelegate->wrapCacheBytes() == 0,
          "no-bold rule change returns native base only and clears bold-wrap cache");
    const auto defaults = TerminalHighlightEngine::defaults();
    check(cachedDelegate->setRules(defaults) && uncachedDelegate->setRules(defaults) &&
          allHints(cached, uncached), "restoring bold rules recalculates the same exact heights");

    // 2000 rolled-size rows with unique prefixes and repeated text. Cold view
    // remains a real native delegate, not just a synthetic timing oracle.
    cached.clear(); uncached.clear();
    cachedDelegate->clearCache(); uncachedDelegate->clearCache();
    for (auto *l : {&cached, &uncached}) {
        l->setLayoutDirection(Qt::LeftToRight);
        l->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    }
    for (int i = 0; i < 2000; ++i)
        for (auto *l : {&cached, &uncached})
            row(*l, QStringLiteral("WARN 数据 %1 ").arg(i) + emoji + QStringLiteral(" repeated wrap text"),
                QStringLiteral("%1 RX ").arg(i, 5, 10, QChar('0')), i+1);
    settle(30);
    check(allHints(cached, uncached) && cachedDelegate->wrapCacheEntries() > 1000 &&
          nativeGeometry(cached, uncached) && cachedDelegate->wrapCacheBytes() <= 1024 * 1024,
          "full 2000-row rolling-sized layout equals cold reference and bounded cache holds typical workset");
    for (auto *l : {&cached, &uncached}) {
        l->setCurrentRow(800);
        for (int i = 0; i < 16; ++i) delete l->takeItem(0);
        for (int i = 2000; i < 2016; ++i)
            row(*l, QStringLiteral("WARN 数据 %1 ").arg(i) + emoji + " repeated wrap text",
                QStringLiteral("%1 RX ").arg(i, 5, 10, QChar('0')), i+1);
    }
    check(allHints(cached, uncached) && nativeGeometry(cached, uncached) &&
          cached.currentItem() && uncached.currentItem() && cached.currentItem()->text() == uncached.currentItem()->text() &&
          cachedDelegate->wrapCacheBytes() <= 1024 * 1024,
          "eviction and newly appended rows preserve native sizes and same selected text");
    cached.hide(); uncached.hide();

    // Actual application Terminal panels and recorder: all three independent
    // roles retain exactly the last 2000 lines and every original raw event.
    EventHub hub;
    QWidget host;
    auto *layout = new QHBoxLayout(&host);
    auto *cli = new TerminalPanel(&hub, TerminalPanel::Kind::Console, &host);
    auto *log = new TerminalPanel(&hub, TerminalPanel::Kind::Log, &host);
    auto *uart = new TerminalPanel(&hub, TerminalPanel::Kind::Uart, &host);
    const std::array<TerminalPanel *, 3> panels{{cli, log, uart}};
    std::array<QListWidget *, 3> views{};
    std::array<QCheckBox *, 3> follows{};
    for (int r = 0; r < 3; ++r) {
        auto *p = panels[r];
        auto cfg = p->config();
        cfg["channel"] = r == 2 ? "COM7" : "CAN0";
        if (r < 2) cfg["rx"] = r == 0 ? "0x580" : "0x100";
        cfg["framing"] = r == 2 ? 1 : 0;
        cfg["codec"] = 0; cfg["hex"] = false; cfg["follow"] = true; cfg["timeoutMs"] = 0;
        p->applyConfig(cfg);
        layout->addWidget(p);
        views[r] = p->findChild<QListWidget *>("terminalLines");
        follows[r] = p->findChild<QCheckBox *>("terminalFollow");
    }
    host.resize(1080, 300); host.show(); settle(60);
    if (!std::all_of(views.begin(), views.end(), [](const auto *v) { return v != nullptr; }) ||
        !std::all_of(follows.begin(), follows.end(), [](const auto *v) { return v != nullptr; })) {
        check(false, "actual three Terminal views and follow controls exist");
        return 1;
    }
    QTemporaryDir tmp;
    QString error;
    const auto path = tmp.filePath("synthetic-three-terminals.jsonl");
    if (!tmp.isValid() || !hub.startRecording(path, &error)) {
        check(false, "start actual isolated synthetic recording: " + error);
        return 1;
    }
    constexpr int count = 2005;
    QVector<QByteArray> expected;
    std::array<quint64,3> pausedSelection{};
    for (int i = 0; i < count; ++i) {
        if (i == count - 1) {
            settle(110);
            for (int r = 0; r < 3; ++r) {
                follows[r]->setChecked(false);
                views[r]->setCurrentRow(100);
                TerminalLine line;
                if (panels[r]->currentLine(&line)) pausedSelection[r] = line.lastSeq;
            }
        }
        for (int r = 0; r < 3; ++r) {
            QByteArray bytes;
            hub.injectMock(fixture(r, i, &bytes));
            expected.append(bytes);
        }
        if (i % 80 == 79) settle(42);
    }
    settle(160);
    hub.stopRecording();
    settle(80);
    bool exactRows = true, exactPause = true, bottom = true;
    for (int r = 0; r < 3; ++r) {
        auto *view = views[r];
        TerminalLine selected;
        exactPause &= !follows[r]->isChecked() && pausedSelection[r] != 0 &&
                      panels[r]->currentLine(&selected) && selected.lastSeq == pausedSelection[r];
        exactRows &= view->count() == 2000;
        for (int i = 0; i < view->count(); ++i) {
            const auto line = view->item(i)->data(Qt::UserRole + 3).value<TerminalLine>();
            const int original = count - 2000 + i;
            const auto seq = quint64(original * 3 + r + 1);
            const auto text = QString(QLatin1Char(char('A' + r))) + QString::number(original);
            exactRows &= line.text == text && line.firstSeq == seq && line.lastSeq == seq &&
                         line.fragmentRefsComplete && line.fragmentSeqs == QVector<quint64>{seq};
        }
        follows[r]->setChecked(true); settle(20);
        if (view->count() <= 0) { bottom = false; continue; }
        bottom &= view->verticalScrollBar()->value() == view->verticalScrollBar()->maximum() &&
                  view->visualItemRect(view->item(view->count()-1)).intersects(view->viewport()->rect());
    }
    const auto h = hub.health();
    const auto raw = hub.snapshot();
    bool rawExact = raw.size() == expected.size();
    for (int i = 0; i < qMin(raw.size(), expected.size()); ++i)
        rawExact &= (raw[i].serial ? raw[i].data : raw[i].can.data) == expected[i] && !raw[i].tx;
    EventHub replay;
    const bool reopened = replay.loadReplay(path, &error);
    bool replayBytes = reopened && replay.totalCount() == quint64(expected.size());
    const auto archive = replay.snapshot();
    replayBytes &= archive.size() == expected.size();
    for (int i = 0; i < qMin(archive.size(), expected.size()); ++i)
        replayBytes &= (archive[i].serial ? archive[i].data : archive[i].can.data) == expected[i] && !archive[i].tx;
    check(exactRows && rawExact && replayBytes && h.accepted == quint64(expected.size()) &&
          h.recorded == quint64(expected.size()) && !h.ingressDropped && !h.displayDropped && !h.recordDropped &&
          !hub.txArmed() && !replay.txArmed(),
          "all three actual 2000 rolling line sets, exact raw bytes, complete strict replay and zero losses");
    check(exactPause && bottom, "actual paused selection survives front eviction and resumed follow reaches latest row");
    check(actualRowsEqual(*cli) && actualRowsEqual(*log) && actualRowsEqual(*uart),
          "every actual retained row of each Terminal matches its independent uncached delegate height");
    return failures ? 1 : 0;
}
