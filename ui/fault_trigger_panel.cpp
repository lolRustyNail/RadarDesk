// SPDX-License-Identifier: MIT
#include "ui/fault_trigger_panel.h"
#include "ui/theme.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace rd {
namespace {
QString roleText(TriggerRole r) {
    switch (r) {
    case TriggerRole::CanLog:
        return QStringLiteral("CAN Log");
    case TriggerRole::Uart:
        return QStringLiteral("UART");
    case TriggerRole::ConsoleRx:
        return QStringLiteral("Console RX");
    default:
        return QStringLiteral("全部 RX");
    }
}
QTableWidget *table(QWidget *parent, const QStringList &headings) {
    auto *t = new QTableWidget(0, headings.size(), parent);
    t->setHorizontalHeaderLabels(headings);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(25);
    t->horizontalHeader()->setMinimumSectionSize(40);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setAlternatingRowColors(true);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}
void cell(QTableWidget *t, int row, int col, const QString &value) {
    if (!t->item(row, col))
        t->setItem(row, col, new QTableWidgetItem);
    t->item(row, col)->setText(value);
    t->item(row, col)->setToolTip(value);
}
} // namespace
FaultTriggerPanel::FaultTriggerPanel(QWidget *parent) : QWidget(parent) {
    setObjectName("faultTriggerPanel");
    qRegisterMetaType<rd::TriggerHit>();
    auto *l = new QVBoxLayout(this);
    l->setContentsMargins(6, 6, 6, 6);
    l->setSpacing(5);
    auto *title = new QLabel(QStringLiteral("被动故障书签"), this);
    theme::setRole(title, "title");
    l->addWidget(title);
    auto *info =
        new QLabel(QStringLiteral("完整可信 RX → 书签。无发送、无自动写入。回放或载入自动停用。"), this);
    theme::setRole(info, "muted");
    info->setWordWrap(true);
    l->addWidget(info);
    status_ = new QLabel(this);
    status_->setObjectName("faultTriggerStatus");
    status_->setWordWrap(true);
    l->addWidget(status_);
    arm_ = new QPushButton(QStringLiteral("开启被动规则"), this);
    arm_->setObjectName("faultTriggerArm");
    l->addWidget(arm_);
    auto *head = new QLabel(QStringLiteral("规则草稿 · 最多 8 条"), this);
    theme::setRole(head, "section");
    l->addWidget(head);
    rulesTable_ =
        table(this, {QStringLiteral("规则 / 关键字"), QStringLiteral("来源"), QStringLiteral("冷却")});
    rulesTable_->setObjectName("faultRulesTable");
    rulesTable_->setMinimumHeight(96);
    rulesTable_->horizontalHeader()->setStretchLastSection(false);
    rulesTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    rulesTable_->setColumnWidth(1, 70);
    rulesTable_->setColumnWidth(2, 62);
    l->addWidget(rulesTable_, 1);
    auto *row = new QHBoxLayout;
    add_ = new QPushButton(QStringLiteral("新增"), this);
    add_->setObjectName("faultAddRule");
    edit_ = new QPushButton(QStringLiteral("编辑"), this);
    edit_->setObjectName("faultEditRule");
    remove_ = new QPushButton(QStringLiteral("删除"), this);
    remove_->setObjectName("faultRemoveRule");
    row->addWidget(add_);
    row->addWidget(edit_);
    row->addWidget(remove_);
    l->addLayout(row);
    auto *hitsTitle = new QLabel(QStringLiteral("本次命中 · 定位末片"), this);
    theme::setRole(hitsTitle, "section");
    l->addWidget(hitsTitle);
    hitsTable_ = table(this, {QStringLiteral("事件 / 时间"), QStringLiteral("规则"), QStringLiteral("摘要")});
    hitsTable_->setObjectName("faultHitsTable");
    hitsTable_->setColumnWidth(0, 82);
    hitsTable_->setColumnWidth(1, 62);
    hitsTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    l->addWidget(hitsTable_, 2);
    auto *go = new QPushButton(QStringLiteral("定位选中事件"), this);
    go->setObjectName("faultGoHit");
    go->setEnabled(false);
    l->addWidget(go);
    connect(hitsTable_, &QTableWidget::itemSelectionChanged, this,
            [this, go] { go->setEnabled(hitsTable_->currentRow() >= 0); });
    const auto navigate = [this] {
        const int i = hitsTable_->currentRow();
        if (i >= 0 && i < hits_.size())
            emit eventRequested(hits_[i].lastSeq);
    };
    connect(go, &QPushButton::clicked, this, navigate);
    connect(hitsTable_, &QTableWidget::cellDoubleClicked, this, [navigate](int, int) { navigate(); });
    connect(add_, &QPushButton::clicked, this, [this] { editRule(-1); });
    connect(edit_, &QPushButton::clicked, this, [this] { editRule(rulesTable_->currentRow()); });
    connect(remove_, &QPushButton::clicked, this, [this] {
        auto r = engine_.rules();
        int i = rulesTable_->currentRow();
        if (i >= 0 && i < r.size()) {
            r.removeAt(i);
            setRules(r);
        }
    });
    connect(rulesTable_, &QTableWidget::itemSelectionChanged, this, &FaultTriggerPanel::refreshState);
    connect(arm_, &QPushButton::clicked, this, [this] {
        if (engine_.armed())
            engine_.arm(false);
        else
            engine_.arm(true);
        refreshState();
    });
    setRules({TriggerRule{QStringLiteral("异常日志示例"), QStringLiteral("[WARN]"), TriggerRole::CanLog,
                          QString(), false, 1000}});
}
bool FaultTriggerPanel::setRules(const QVector<TriggerRule> &rules, QString *error) {
    if (!engine_.setRules(rules, error))
        return false;
    refreshRules();
    refreshState();
    emit configChanged();
    return true;
}
bool FaultTriggerPanel::applyConfig(const QJsonObject &o, QString *error) {
    bool ok = engine_.applyConfig(o, error);
    clearHits();
    refreshRules();
    refreshState();
    return ok;
}
void FaultTriggerPanel::setReplayMode(bool replay) {
    if (engine_.replayMode() == replay)
        return;
    engine_.setReplayMode(replay);
    refreshState();
}
void FaultTriggerPanel::resetScene() {
    engine_.resetScene();
    clearHits();
    refreshState();
}
void FaultTriggerPanel::clearHits() {
    hits_.clear();
    hitsTable_->setRowCount(0);
}
void FaultTriggerPanel::refreshRules() {
    const auto &r = engine_.rules();
    rulesTable_->setRowCount(r.size());
    for (int i = 0; i < r.size(); ++i) {
        cell(rulesTable_, i, 0, r[i].name + QStringLiteral(" / ") + r[i].contains);
        cell(rulesTable_, i, 1,
             roleText(r[i].role) +
                 (r[i].channel.isEmpty() ? QString() : QStringLiteral(" · ") + r[i].channel));
        cell(rulesTable_, i, 2, QString::number(r[i].cooldownMs) + QStringLiteral(" ms"));
    }
}
void FaultTriggerPanel::refreshState() {
    status_->setText(engine_.replayMode() ? QStringLiteral("回放 · 被动规则关闭")
                     : engine_.armed()
                         ? QStringLiteral("已开启 · 本次保留 %1 条命中（最多200）").arg(hits_.size())
                         : QStringLiteral("未开启 · 修改规则后必须手动开启"));
    theme::setState(status_, engine_.replayMode() ? "muted" : engine_.armed() ? "success" : "warning");
    theme::setRole(arm_, engine_.armed() ? "danger" : "primary");
    arm_->setText(engine_.armed() ? QStringLiteral("停止被动规则") : QStringLiteral("开启被动规则"));
    arm_->setEnabled(!engine_.replayMode() && !engine_.rules().isEmpty());
    add_->setEnabled(engine_.rules().size() < FaultTriggerEngine::MaxRules);
    const bool selected =
        rulesTable_->currentRow() >= 0 && rulesTable_->currentRow() < engine_.rules().size();
    edit_->setEnabled(selected);
    remove_->setEnabled(selected);
}
void FaultTriggerPanel::editRule(int pos) {
    auto rules = engine_.rules();
    if (pos >= rules.size() || (pos < 0 && rules.size() >= FaultTriggerEngine::MaxRules))
        return;
    TriggerRule initial = pos < 0 ? TriggerRule{QStringLiteral("新规则"),
                                                QStringLiteral("ERROR"),
                                                TriggerRole::Any,
                                                QString(),
                                                false,
                                                1000}
                                  : rules[pos];
    QDialog d(this);
    d.setWindowTitle(pos < 0 ? QStringLiteral("新增被动书签规则") : QStringLiteral("编辑规则"));
    auto *l = new QFormLayout(&d);
    auto *name = new QLineEdit(initial.name, &d);
    name->setMaxLength(64);
    auto *pattern = new QLineEdit(initial.contains, &d);
    pattern->setMaxLength(128);
    auto *role = new QComboBox(&d);
    for (int i = 0; i < 4; ++i)
        role->addItem(roleText(static_cast<TriggerRole>(i)), i);
    role->setCurrentIndex(static_cast<int>(initial.role));
    auto *channel = new QLineEdit(initial.channel, &d);
    channel->setMaxLength(128);
    channel->setPlaceholderText(QStringLiteral("空 = 全部，如 CAN0 / COM7 / SERIAL:COM5"));
    auto *cs = new QCheckBox(QStringLiteral("区分大小写"), &d);
    cs->setChecked(initial.caseSensitive);
    auto *cool = new QSpinBox(&d);
    cool->setRange(100, 600000);
    cool->setSingleStep(100);
    cool->setValue(initial.cooldownMs);
    cool->setSuffix(QStringLiteral(" ms"));
    l->addRow(QStringLiteral("规则名"), name);
    l->addRow(QStringLiteral("包含文本（非正则）"), pattern);
    l->addRow(QStringLiteral("来源"), role);
    l->addRow(QStringLiteral("确切通道"), channel);
    l->addRow(cs);
    l->addRow(QStringLiteral("每规则冷却"), cool);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    l->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
        TriggerRule r{
            name->text().trimmed(),    pattern->text(), static_cast<TriggerRole>(role->currentData().toInt()),
            channel->text().trimmed(), cs->isChecked(), cool->value()};
        QString error;
        if (!FaultTriggerEngine::validate(r, &error)) {
            QMessageBox::warning(&d, QStringLiteral("规则无效"), error);
            return;
        }
        if (pos < 0)
            rules.append(r);
        else
            rules[pos] = r;
        if (setRules(rules, &error))
            d.accept();
        else
            QMessageBox::warning(&d, QStringLiteral("规则无效"), error);
    });
    d.exec();
}
void FaultTriggerPanel::observe(const TriggerObservation &o) {
    const auto results = engine_.observe(o);
    for (const auto &h : results) {
        if (hits_.size() >= 200) {
            hits_.removeFirst();
            hitsTable_->removeRow(0);
        }
        const int row = hits_.size();
        hits_.append(h);
        hitsTable_->insertRow(row);
        cell(hitsTable_, row, 0,
             QStringLiteral("#%1 · %2s").arg(h.lastSeq).arg(double(h.lastMonoNs) / 1e9, 0, 'f', 3));
        cell(hitsTable_, row, 1, h.rule);
        cell(hitsTable_, row, 2, h.channel + QStringLiteral(" · ") + h.excerpt);
        emit bookmarkRequested(h);
    }
    if (!results.isEmpty()) {
        hitsTable_->scrollToBottom();
        refreshState();
    }
}
} // namespace rd
