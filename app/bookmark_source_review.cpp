// SPDX-License-Identifier: MIT
#include "app/mainwindow.h"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QTableWidget>
#include <QTextCursor>
#include <QVBoxLayout>

namespace rd {
namespace {
bool sameReference(const QString &a, const QString &b) {
    if (a.isEmpty() || b.isEmpty())
        return false;
    // Lexical comparison only: enumerating a project must not probe old paths, shares or devices.
    const auto left = QDir::cleanPath(QDir::fromNativeSeparators(a)),
               right = QDir::cleanPath(QDir::fromNativeSeparators(b));
    // Even Windows can host case-sensitive directories. A differently spelled path with
    // equal content is a possible copy: require explicit review rather than guessing.
    return left == right;
}
QString renderedDigest(const QByteArray &d) {
    return d.size() == 32 ? QString::fromLatin1(d.toHex()) : QStringLiteral("旧工程未记录，不能证明同一文件");
}
QString rawHint(const RawEvent &r) {
    const auto wire = r.serial ? r.data : r.can.data;
    const QString format = r.serial
                               ? QStringLiteral("串口")
                               : QStringLiteral("0x%1 %2 / %3%4%5")
                                     .arg(QString::number(r.can.id, 16).toUpper(),
                                          r.can.extended ? QStringLiteral("EXT") : QStringLiteral("STD"),
                                          r.can.fd ? QStringLiteral("CAN FD") : QStringLiteral("Classic CAN"),
                                          r.can.brs ? QStringLiteral(" / BRS") : QString{},
                                          r.can.esi ? QStringLiteral(" / ESI") : QString{});
    const auto excerpt =
        wire.isEmpty() ? QStringLiteral("（空）") : QString::fromLatin1(wire.left(64).toHex(' ').toUpper());
    return QStringLiteral(
               "已核验当前候选事件 #%1 · %2 ns\n来源 %3 / %4 · %5 · %6\n原始字节（共 %7 字节）：%8%9")
        .arg(r.seq)
        .arg(r.monoNs)
        .arg(r.sourceKey, r.channel, r.tx ? QStringLiteral("TX（历史）") : QStringLiteral("RX"), format)
        .arg(wire.size())
        .arg(excerpt, wire.size() > 64 ? QStringLiteral(" …（仅展示前 64 字节）") : QString{});
}
} // namespace
MainWindow::BookmarkFileState MainWindow::bookmarkFileState(const Bookmark &m) const {
    const auto a = hub_->replayArchive();
    if (!hub_->replayMode() || !a || m.file.isEmpty())
        return BookmarkFileState::Other;
    const auto actual = EventHub::replayFileSha256(a);
    if (actual.size() != 32)
        return BookmarkFileState::Other;
    const bool at = sameReference(m.file, EventHub::replayFilePath(a));
    if (m.fileSha256.isEmpty())
        return at ? BookmarkFileState::Legacy : BookmarkFileState::LegacyOther;
    if (at)
        return m.fileSha256 == actual ? BookmarkFileState::Exact : BookmarkFileState::Replaced;
    return m.fileSha256 == actual ? BookmarkFileState::MovedCopy : BookmarkFileState::Other;
}
bool MainWindow::bookmarkActive(const Bookmark &m) const {
    return hub_->replayMode() ? bookmarkFileState(m) == BookmarkFileState::Exact
                              : m.scene == sceneGeneration_;
}
bool MainWindow::hasBookmarkSourceReview() const {
    if (!hub_->replayMode())
        return false;
    for (const auto &m : bookmarks_) {
        const auto s = bookmarkFileState(m);
        if (s == BookmarkFileState::Legacy || s == BookmarkFileState::Replaced ||
            s == BookmarkFileState::MovedCopy)
            return true;
    }
    return false;
}
void MainWindow::showBookmarkSourceReview() {
    if (auto *old = findChild<QDialog *>("bookmarkSourceReview"); old && old->isVisible()) {
        old->raise();
        return;
    }
    const auto a = hub_->replayArchive();
    const auto actual = EventHub::replayFileSha256(a);
    if (!hub_->replayMode() || !a || actual.size() != 32 || !openingReplayPath_.isEmpty())
        return;
    const auto path = EventHub::replayFilePath(a);
    auto *d = new QDialog(this);
    d->setObjectName("bookmarkSourceReview");
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(QStringLiteral("核对书签来源 · 只读预览"));
    auto *layout = new QVBoxLayout(d);
    auto *intro =
        new QLabel(QStringLiteral("只核对当前已打开的原始记录。预览不会跳转、改写记录或保存工程。"), d);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *others = new QCheckBox(QStringLiteral("同时列出其他路径上未记录文件身份的旧书签"), d);
    others->setObjectName("bookmarkOtherLegacy");
    layout->addWidget(others);
    auto *rows = new QTableWidget(0, 3, d);
    rows->setObjectName("bookmarkSourceTable");
    rows->setAccessibleName(QStringLiteral("待核对书签列表"));
    rows->setHorizontalHeaderLabels(
        {QStringLiteral("状态"), QStringLiteral("序号 / 标签"), QStringLiteral("原文件")});
    rows->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rows->setSelectionBehavior(QAbstractItemView::SelectRows);
    rows->setSelectionMode(QAbstractItemView::SingleSelection);
    rows->verticalHeader()->hide();
    rows->horizontalHeader()->setStretchLastSection(true);
    rows->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    rows->setColumnWidth(
        1, qMax(110, rows->fontMetrics().horizontalAdvance(QStringLiteral("#00000 · 手动书签")) + 18));
    layout->addWidget(rows, 2);
    auto *details = new QPlainTextEdit(d);
    details->setObjectName("bookmarkSourceDetails");
    details->setReadOnly(true);
    details->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    details->setAccessibleName(QStringLiteral("来源、内容指纹和候选事件"));
    layout->addWidget(details, 2);
    auto *preview = new QPushButton(QStringLiteral("预览候选原始事件（不跳转）"), d);
    preview->setObjectName("bookmarkSourcePreview");
    layout->addWidget(preview);
    auto *ack = new QCheckBox(QStringLiteral("我已核对来源和原始事件，明确将此书签关联到当前文件"), d);
    ack->setObjectName("bookmarkSourceAcknowledge");
    layout->addWidget(ack);
    auto *status = new QLabel(d);
    status->setObjectName("bookmarkSourceStatus");
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, d);
    auto *apply = buttons->addButton(QStringLiteral("关联此书签"), QDialogButtonBox::ActionRole);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    apply->setObjectName("bookmarkSourceCommit");
    apply->setAutoDefault(false);
    preview->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    // Snapshot rows by original identity, never a mutable vector position captured across an event loop.
    const auto source = bookmarks_;
    const auto match = [](const Bookmark &x, const Bookmark &y) {
        return x.seq == y.seq && x.monoNs == y.monoNs && x.file == y.file && x.fileSha256 == y.fileSha256 &&
               x.viewId == y.viewId && x.viewRemoved == y.viewRemoved && x.label == y.label &&
               x.scene == y.scene;
    };
    const auto current = [=] {
        return hub_->replayMode() && hub_->replayArchive() == a && openingReplayPath_.isEmpty();
    };
    const auto candidate = [=]() -> int {
        const auto *first = rows->item(rows->currentRow(), 0);
        if (!first || rows->selectionModel()->selectedRows().isEmpty())
            return -1;
        bool ok = false;
        const auto i = first->data(Qt::UserRole).toInt(&ok);
        return ok && i >= 0 && i < source.size() ? i : -1;
    };
    const auto label = [](BookmarkFileState k) {
        if (k == BookmarkFileState::Replaced)
            return QStringLiteral("同路径 · 内容不符");
        if (k == BookmarkFileState::MovedCopy)
            return QStringLiteral("内容相同 · 路径不同");
        return k == BookmarkFileState::LegacyOther ? QStringLiteral("旧书签 · 其他路径")
                                                   : QStringLiteral("旧书签 · 未核验");
    };
    const auto refresh = [=] {
        d->setProperty("previewedIndex", -1);
        ack->setChecked(false);
        ack->setEnabled(false);
        apply->setEnabled(false);
        preview->setEnabled(false);
        const auto i = candidate();
        if (!current()) {
            details->clear();
            status->setText(QStringLiteral("原始记录已经切换，请关闭后重新核对。"));
            return;
        }
        if (i < 0) {
            details->clear();
            status->setText(rows->rowCount() ? QStringLiteral("选择一条书签查看来源。")
                                             : QStringLiteral("当前没有待核对的书签。"));
            return;
        }
        const auto &m = source[i];
        const auto k = bookmarkFileState(m);
        details->setPlainText(
            QStringLiteral(
                "书签 #%1 · %2 ns\n原路径：%3\n原内容 SHA-256：%4\n当前路径：%5\n当前内容 SHA-256：%6")
                .arg(m.seq)
                .arg(m.monoNs)
                .arg(m.file, renderedDigest(m.fileSha256), path, renderedDigest(actual)));
        if (k == BookmarkFileState::Replaced)
            status->setText(
                QStringLiteral("内容不符，禁止关联。请打开正确的原始文件；需要新书签时请另行创建。"));
        else if (k == BookmarkFileState::MovedCopy) {
            preview->setEnabled(true);
            status->setText(
                QStringLiteral("可能是移动或独立副本。只有你明确确认，才会修改此书签的工程路径。"));
        } else if (k == BookmarkFileState::Legacy || k == BookmarkFileState::LegacyOther) {
            preview->setEnabled(true);
            status->setText(QStringLiteral(
                "旧书签缺少文件内容标识，即使序号与时标相同，也不能证明是原记录。请自行辨别。"));
        }
    };
    const auto populate = [=] {
        rows->setRowCount(0);
        for (int i = 0; i < source.size(); ++i) {
            const auto &m = source[i];
            const auto k = bookmarkFileState(m);
            if (k == BookmarkFileState::Other || k == BookmarkFileState::Exact ||
                (k == BookmarkFileState::LegacyOther && !others->isChecked()))
                continue;
            const auto n = rows->rowCount();
            rows->insertRow(n);
            auto *state = new QTableWidgetItem(label(k));
            state->setData(Qt::UserRole, i);
            rows->setItem(n, 0, state);
            auto *caption = new QTableWidgetItem(QStringLiteral("#%1 · %2").arg(m.seq).arg(m.label));
            caption->setToolTip(QStringLiteral("<qt>%1</qt>").arg(caption->text().toHtmlEscaped()));
            rows->setItem(n, 1, caption);
            auto *file = new QTableWidgetItem(QFileInfo(m.file).fileName());
            file->setToolTip(QStringLiteral("<qt>%1</qt>").arg(m.file.toHtmlEscaped()));
            rows->setItem(n, 2, file);
        }
        rows->clearSelection();
        refresh();
    };
    connect(others, &QCheckBox::toggled, d, [populate] { populate(); });
    connect(rows, &QTableWidget::itemSelectionChanged, d, refresh);
    connect(hub_, &EventHub::reset, d, [=] {
        if (!current())
            refresh();
    });
    connect(preview, &QPushButton::clicked, d, [=] {
        const auto i = candidate();
        if (!current() || i < 0 || !preview->isEnabled()) {
            refresh();
            return;
        }
        RawEvent row;
        QString err;
        if (!EventHub::inspectReplayEvent(a, source[i].seq, source[i].monoNs, &row, &err)) {
            refresh();
            status->setText(QStringLiteral("无法核验：") + err);
            return;
        }
        refresh();
        details->setPlainText(rawHint(row) + QStringLiteral("\n\n") + details->toPlainText());
        details->moveCursor(QTextCursor::Start);
        d->setProperty("previewedIndex", i);
        ack->setEnabled(true);
        status->setText(QStringLiteral("这是当前文件的候选事件。默认不关联、不会定位或修改原始记录。"));
    });
    connect(ack, &QCheckBox::toggled, d, [=](bool on) {
        const int i = candidate();
        apply->setEnabled(on && i >= 0 && current() && d->property("previewedIndex").toInt() == i);
    });
    connect(apply, &QPushButton::clicked, d, [=] {
        const auto i = candidate();
        if (!current() || i < 0 || !ack->isChecked() || d->property("previewedIndex").toInt() != i) {
            refresh();
            return;
        }
        const auto &m = source[i];
        const auto k = bookmarkFileState(m);
        if (k != BookmarkFileState::Legacy && k != BookmarkFileState::LegacyOther &&
            k != BookmarkFileState::MovedCopy) {
            refresh();
            return;
        }
        int found = -1;
        for (int j = 0; j < bookmarks_.size(); ++j) {
            const auto &existing = bookmarks_[j];
            if (match(existing, m)) {
                if (found != -1) {
                    found = -2;
                    break;
                }
                found = j;
            } else if (bookmarkFileState(existing) == BookmarkFileState::Exact && existing.seq == m.seq &&
                       existing.monoNs == m.monoNs) {
                status->setText(QStringLiteral("目标记录已有此事件的独立书签；未覆盖或合并。"));
                apply->setEnabled(false);
                return;
            }
        }
        if (found < 0) {
            refresh();
            status->setText(QStringLiteral("书签集合已改变或不唯一，请关闭后重新核对。"));
            return;
        }
        RawEvent checked;
        QString err;
        if (!EventHub::inspectReplayEvent(a, m.seq, m.monoNs, &checked, &err)) {
            refresh();
            status->setText(QStringLiteral("原始事件已失效：") + err);
            return;
        }
        bookmarks_[found].file = path;
        bookmarks_[found].fileSha256 = actual;
        activateBookmarks();
        updateTree();
        updateTimeline();
        updateReplayControls();
        d->accept();
        statusBar()->showMessage(
            QStringLiteral("此书签已关联到当前文件。保存工程后，下次打开仍有效；未改写原始文件。"), 6000);
    });
    populate();
    d->resize(qBound(420, width() - 28, 715), qBound(360, height() - 42, 510));
    d->open();
}
} // namespace rd
