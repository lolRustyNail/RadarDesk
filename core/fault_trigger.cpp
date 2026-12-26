// SPDX-License-Identifier: MIT
#include "core/fault_trigger.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMetaType>
#include <QtGlobal>

namespace rd {
namespace {
bool fail(QString *e, const QString &s) {
    if (e)
        *e = s;
    return false;
}
bool cleanText(const QString &s, int max, bool required) {
    if (s.size() > max || (required && s.trimmed().isEmpty()))
        return false;
    for (const auto c : s)
        if (c.category() == QChar::Other_Control)
            return false;
    return true;
}
} // namespace
bool FaultTriggerEngine::validate(const TriggerRule &r, QString *error) {
    if (error)
        error->clear();
    const int role = static_cast<int>(r.role);
    if (!cleanText(r.name, 64, true) || !cleanText(r.contains, 128, true) ||
        !cleanText(r.channel, 128, false) || role < 0 || role > 3 || r.cooldownMs < 100 ||
        r.cooldownMs > 600000)
        return fail(error, QStringLiteral("规则名/非空关键字、来源、通道或 100..600000 ms 冷却参数无效"));
    return true;
}
void FaultTriggerEngine::clearTransient() {
    lastHitNs_.fill(-1, rules_.size());
    order_.clear();
    recent_.clear();
}
bool FaultTriggerEngine::setRules(const QVector<TriggerRule> &rules, QString *error) {
    if (rules.size() > MaxRules)
        return fail(error, QStringLiteral("最多 8 条被动书签规则"));
    for (const auto &r : rules)
        if (!validate(r, error))
            return false;
    armed_ = false;
    rules_ = rules;
    clearTransient();
    if (error)
        error->clear();
    return true;
}
bool FaultTriggerEngine::arm(bool enabled) {
    if (!enabled) {
        armed_ = false;
        clearTransient();
        return true;
    }
    if (replay_ || rules_.isEmpty())
        return false;
    if (!armed_) {
        clearTransient();
        armed_ = true;
    }
    return true;
}
void FaultTriggerEngine::setReplayMode(bool replay) {
    if (replay != replay_) {
        replay_ = replay;
        resetScene();
    }
}
void FaultTriggerEngine::resetScene() {
    armed_ = false;
    clearTransient();
}
QVector<TriggerHit> FaultTriggerEngine::observe(const TriggerObservation &o) {
    QVector<TriggerHit> result;
    if (!armed_ || replay_ || o.replay || o.tx || !o.complete || o.uncertain || !o.firstSeq || !o.lastSeq ||
        o.firstSeq > o.lastSeq || o.firstMonoNs < 0 || o.lastMonoNs < o.firstMonoNs || o.text.isEmpty() ||
        o.text.size() > 65536 || o.channel.isEmpty() || o.channel.size() > 128 || o.sourceKey.size() > 256)
        return result;
    // Hash exact observation identity; JSON array preserves boundaries (no delimiter ambiguity).
    const QByteArray identity =
        QJsonDocument(QJsonArray{o.channel, o.sourceKey, QString::number(o.epoch),
                                 QString::number(o.firstSeq), QString::number(o.lastSeq), o.text})
            .toJson(QJsonDocument::Compact);
    const QByteArray digest = QCryptographicHash::hash(identity, QCryptographicHash::Sha256);
    for (int i = 0; i < rules_.size(); ++i) {
        const auto &r = rules_[i];
        if ((r.role != TriggerRole::Any && r.role != o.role) ||
            (!r.channel.isEmpty() && r.channel != o.channel) ||
            !o.text.contains(r.contains, r.caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive))
            continue;
        QByteArray k = QByteArray::number(i) + ':' + digest;
        if (recent_.contains(k))
            continue;
        // Mark matching observation seen even when cooling down: overlapping consumers
        // can arrive later than each other without creating another hit.
        recent_.insert(k);
        order_.enqueue(k);
        while (order_.size() > MaxRecent)
            recent_.remove(order_.dequeue());
        const auto prev = lastHitNs_.at(i);
        if (prev >= 0 && (o.lastMonoNs <= prev || o.lastMonoNs - prev < qint64(r.cooldownMs) * 1000000LL))
            continue;
        lastHitNs_[i] = o.lastMonoNs;
        result.append(TriggerHit{r.name, o.channel, o.sourceKey, o.text.left(160), o.epoch, o.firstSeq,
                                 o.lastSeq, o.firstMonoNs, o.lastMonoNs});
    }
    return result;
}
QJsonObject FaultTriggerEngine::config() const {
    QJsonArray a;
    for (const auto &r : rules_)
        a.append(QJsonObject{{"name", r.name},
                             {"contains", r.contains},
                             {"role", static_cast<int>(r.role)},
                             {"channel", r.channel},
                             {"caseSensitive", r.caseSensitive},
                             {"cooldownMs", r.cooldownMs}});
    return QJsonObject{{"version", 1}, {"rules", a}};
}
bool FaultTriggerEngine::applyConfig(const QJsonObject &o, QString *error) {
    // Even rejected imported config must not retain an armed rule set.
    resetScene();
    if (o.isEmpty())
        return setRules({}, error);
    if (o["version"].toInt(-1) != 1 || !o["rules"].isArray() || o["rules"].toArray().size() > MaxRules)
        return fail(error, QStringLiteral("不支持的故障规则配置"));
    QVector<TriggerRule> a;
    for (const auto &v : o["rules"].toArray()) {
        if (!v.isObject())
            return fail(error, QStringLiteral("规则格式错误"));
        auto r = v.toObject();
        if (!r["name"].isString() || !r["contains"].isString() || !r["role"].isDouble() ||
            !r["channel"].isString() || !r["caseSensitive"].isBool() || !r["cooldownMs"].isDouble())
            return fail(error, QStringLiteral("规则字段类型错误"));
        TriggerRule rule{r["name"].toString(),
                         r["contains"].toString(),
                         static_cast<TriggerRole>(r["role"].toInt(-1)),
                         r["channel"].toString(),
                         r["caseSensitive"].toBool(),
                         r["cooldownMs"].toInt(-1)};
        if (!validate(rule, error))
            return false;
        a.append(rule);
    }
    return setRules(a, error);
}
} // namespace rd
