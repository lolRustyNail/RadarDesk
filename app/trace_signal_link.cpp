// SPDX-License-Identifier: MIT
#include "app/mainwindow.h"
#include "ui/replay_observation.h"
#include "ui/can_field_provenance.h"
#include "dbc/dbc_start_provenance.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QStatusBar>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace rd {
namespace {
QLabel *textLabel(const QString &value, QWidget *parent) {
    auto *l = new QLabel(value, parent);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}
// A frozen view can outlive the current hub history and two archives can reuse seq.
// Only allow subscriptions from the very same event, never a nearby CAN ID or time.
bool inCurrentHistory(const EventHub *hub, const RawEvent &e) {
    const auto events = hub->snapshot();
    const auto it = std::lower_bound(events.cbegin(), events.cend(), e.seq,
                                     [](const RawEvent &a, quint64 seq) { return a.seq < seq; });
    return it != events.cend() && it->seq == e.seq && it->monoNs == e.monoNs && it->epoch == e.epoch &&
           it->channel == e.channel && it->sourceKey == e.sourceKey && it->sourceSeq == e.sourceSeq &&
           !it->serial && it->tx == e.tx && it->can.id == e.can.id && it->can.extended == e.can.extended &&
           it->can.fd == e.can.fd && it->can.brs == e.can.brs && it->can.esi == e.can.esi &&
           it->can.data == e.can.data;
}
QList<QStringList> decodedRows(const DbcMessage &msg, const QMap<QString,double> &values,
                               const QMap<QString,qint64> &raw) {
    QList<QStringList> rows;
    for (const auto &field : msg.fields) {
        if (!values.contains(field.name)) continue; // only the active mux branch
        const auto it = raw.constFind(field.name);
        rows.append(QStringList{field.name, QString::number(values.value(field.name), 'g', 12), field.unit,
                                it == raw.cend() ? QStringLiteral("—") : QString::number(*it),
                                it == raw.cend() ? QString() : field.choices.value(*it)});
    }
    return rows;
}
} // namespace
void MainWindow::connectTraceSignalLink(TracePanel *panel) {
    panel->setSignalDecoder([this](const RawEvent &e) -> QList<QStringList> {
        const auto *db = tx_ ? tx_->databaseForChannel(e.channel) : nullptr;
        const auto *msg = db ? db->find(e.can.id, e.can.extended) : nullptr;
        QMap<QString,double> values;
        QMap<QString,qint64> raw;
        if (!msg || !db->decode(*msg, e.can.data, &values, nullptr, &raw)) return {};
        return decodedRows(*msg, values, raw);
    });
    connect(panel, &TracePanel::signalFrameRequested, this,
            [this, panel](quint64 seq, quint64 scene) { inspectTraceSignals(panel, seq, scene); });
}
void MainWindow::inspectTraceSignals(TracePanel *origin, quint64 seq, quint64 scene) {
    RawEvent e;
    if (!origin || !origin->signalFrame(seq, scene, &e)) {
        statusBar()->showMessage(QStringLiteral("该原始帧已不可用；没有改用其他帧。"), 4000);
        return;
    }
    if (auto *existing = findChild<QDialog *>("traceSignalDialog"); existing && existing->isVisible()) {
        existing->raise();
        return;
    }
    auto *d = new QDialog(this);
    d->setObjectName("traceSignalDialog");
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowModality(Qt::WindowModal);
    d->setWindowTitle(QStringLiteral("本帧信号 · DBC"));
    auto *box = new QVBoxLayout(d);
    const auto *db = tx_->databaseForChannel(e.channel);
    const auto *msg = db ? db->find(e.can.id, e.can.extended) : nullptr;
    const auto fingerprint = dbcStartFingerprint(db);
    const QString identity =
        QStringLiteral("%1   ·   %2   ·   %3 / %4   ·   %5   ·   #%6")
            .arg(e.channel, formatId(e.can.id), e.can.fd ? QStringLiteral("FD") : QStringLiteral("CAN"),
                 e.can.extended ? QStringLiteral("EXT") : QStringLiteral("STD"),
                 observation::direction(hub_, e.tx))
            .arg(seq);
    auto *heading = textLabel(identity, d);
    heading->setObjectName("traceSignalIdentity");
    box->addWidget(heading);
    const QString where = QStringLiteral("来源 %1 · 源序号 %2 · Epoch %3")
                              .arg(e.sourceKey.isEmpty() ? QStringLiteral("未知") : e.sourceKey)
                              .arg(e.sourceSeq)
                              .arg(e.epoch);
    auto *source = textLabel(where.size() > 100 ? where.left(98) + QStringLiteral("…") : where, d);
    source->setObjectName("traceSignalSource");
    theme::setRole(source, QStringLiteral("muted"));
    const auto timeKind = observation::timeLabel(hub_);
    source->setToolTip(where + QStringLiteral(" · %1 %2 ns\n").arg(timeKind).arg(e.monoNs) +
                       observation::timeDetail(hub_) + QStringLiteral("\n") +
                       observation::sourceDetail(hub_) + QStringLiteral("\n") +
                       observation::directionDetail(hub_));
    box->addWidget(source);
    auto *bytes = textLabel(QStringLiteral("DATA HEX  %1").arg(hexBytes(e.can.data)), d);
    bytes->setObjectName("traceSignalBytes");
    bytes->setToolTip(QStringLiteral("来源 %1 · 源序号 %2 · Epoch %3 · %4 %5 ns")
                          .arg(e.sourceKey)
                          .arg(e.sourceSeq)
                          .arg(e.epoch)
                          .arg(timeKind)
                          .arg(e.monoNs) +
                      QStringLiteral("\n") + frame_evidence::summary(hub_, e.can, e.archivedEsiDeclared) +
                      QStringLiteral("\n") + frame_evidence::dlcDescription());
    box->addWidget(bytes);
    auto *status = textLabel({}, d);
    status->setObjectName("traceSignalState");
    box->addWidget(status);
    bool explicitDefinition = false;
    if (hub_->replayMode()) {
        const auto idx = dbcStartChannel(e.channel);
        const auto start = idx < 0 ? DbcStartFingerprint{} : readDbcStartMappings(hub_->replayConfig())[idx];
        const auto summary = dbcStartSummary(start, fingerprint);
        auto *provenance = textLabel(QStringLiteral("只读回放 · 按当前通道 DBC 解码。") + summary, d);
        provenance->setObjectName("traceSignalProvenance");
        provenance->setToolTip(dbcStartBoundaryText());
        box->addWidget(provenance);
        explicitDefinition = compareDbcStart(start, fingerprint) != DbcStartComparison::SameDefinition;
    }
    QMap<QString, double> values;
    QMap<QString, qint64> raw;
    QString why;
    const bool ok = msg && db && db->decode(*msg, e.can.data, &values, &why, &raw) && !values.isEmpty();
    auto *table = new QTableWidget(d);
    table->setObjectName("traceSignalFields");
    table->setColumnCount(5);
    table->setHorizontalHeaderLabels({QStringLiteral("信号"), QStringLiteral("工程值"),
                                      QStringLiteral("单位"), QStringLiteral("原始值"),
                                      QStringLiteral("枚举")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    if (ok) {
        const auto rows = decodedRows(*msg, values, raw);
        for (const auto &cells : rows) {
            const int row = table->rowCount();
            table->insertRow(row);
            for (int col = 0; col < cells.size(); ++col) {
                auto *item = new QTableWidgetItem(cells[col]);
                item->setToolTip(cells[col]);
                table->setItem(row, col, item);
            }
        }
    }
    box->addWidget(table, 1);
    if (table->rowCount() == 1)
        table->setCurrentCell(0, 0);
    auto *ack = new QCheckBox(QStringLiteral("使用当前 DBC（录制开始时的定义不同或未知）"), d);
    ack->setObjectName("traceSignalCurrentDefinition");
    ack->setVisible(ok && !e.tx && explicitDefinition);
    box->addWidget(ack);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, d);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    auto *plot = buttons->addButton(QStringLiteral("查看所选信号曲线"), QDialogButtonBox::ActionRole);
    plot->setObjectName("traceSignalPlot");
    plot->setAutoDefault(false);
    plot->setToolTip(QStringLiteral(
        "订阅通道、ID、标准/扩展及信号；来源或 Epoch 变化以断点区分。当前帧游标不替代为邻近样本。"));
    box->addWidget(buttons);
    const QString detail =
        !db ? QStringLiteral("此通道未映射 DBC。可在通道右键或 DBC 管理中导入；其他通道的定义不会代用。")
        : !msg ? QStringLiteral("此通道的当前 DBC 没有匹配该 CAN ID 与标准/扩展格式的报文。")
        : !ok ? QStringLiteral("无法解码当前帧：%1")
                    .arg(why.isEmpty() ? QStringLiteral("没有活跃信号") : why.left(200))
        : e.tx ? QStringLiteral("%1 · 发送记录只可预览；曲线只接受 RX 样本。").arg(msg->name)
               : QStringLiteral("%1 · %2 个活跃信号；曲线按通道、ID、格式与信号订阅。")
                     .arg(msg->name)
                     .arg(table->rowCount());
    status->setText(detail);
    const auto refresh = [=] {
        plot->setEnabled(!d->property("stale").toBool() && ok && !e.tx && table->currentRow() >= 0 &&
                         !table->selectionModel()->selectedRows().isEmpty() &&
                         (!explicitDefinition || ack->isChecked()));
    };
    const auto stale = [=] {
        d->setProperty("stale", true);
        ack->setEnabled(false);
        plot->setEnabled(false);
        status->setText(QStringLiteral(
            "来源、原始帧或 DBC 已变化。本页保留旧快照；请关闭后重新选择，不会加入错误曲线。"));
    };
    connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    connect(ack, &QCheckBox::toggled, d, [refresh](bool) { refresh(); });
    connect(table, &QTableWidget::itemSelectionChanged, d, refresh);
    connect(hub_, &EventHub::reset, d, stale);
    connect(origin, &QObject::destroyed, d, stale);
    QPointer<TracePanel> guard(origin);
    connect(origin, &TracePanel::configChanged, d, [guard, seq, scene, stale] {
        if (!guard || !guard->signalFrame(seq, scene, nullptr))
            stale();
    });
    connect(tx_, &TxPanel::dbcMappingChanged, d, [e, stale](const QString &channel, const QString &) {
        if (channel == e.channel)
            stale();
    });
    connect(plot, &QPushButton::clicked, d,
            [this, d, guard, e, scene, seq, fingerprint, table, plot, status, stale] {
                if (!plot->isEnabled())
                    return;
                const auto *def = tx_->databaseForChannel(e.channel);
                if (!guard || !guard->signalFrame(seq, scene, nullptr) || !inCurrentHistory(hub_, e) ||
                    !(dbcStartFingerprint(def) == fingerprint)) {
                    stale();
                    return;
                }
                auto *cell = table->item(table->currentRow(), 0);
                if (!cell)
                    return;
                if (!addWatchTarget(e.channel, e.can.id, e.can.extended, cell->text(), false)) {
                    status->setText(statusBar()->currentMessage());
                    return;
                }
                d->accept();
                showScope();
                chooseEvent(e.seq); // shared cursor requires exact seq/time; no nearest substitute
            });
    refresh();
    const auto room = screen() ? screen()->availableGeometry().size() : QSize(800, 600);
    d->resize(qMin(645, room.width() - 24), qMin(420, room.height() - 48));
    d->open();
}
} // namespace rd
