// SPDX-License-Identifier: MIT
#pragma once
#include <QJsonObject>
#include <optional>

namespace rd {
// Header declarations are per source session; they do not measure a slice,
// authenticate an original device, or replace strict whole-archive validation.
struct FaultWindowLoss {
    std::optional<quint64> ingress, display, record, externalCan;
};
inline FaultWindowLoss readFaultWindowLoss(const QJsonObject &config, bool physical) {
    if (config.value("lossProvenanceVersion").toInt() != 1)
        return {}; // legacy slice could have invented zeros; do not infer them from its footer
    const auto count = [&](const char *name) -> std::optional<quint64> {
        const auto value = config.value(QLatin1String(name));
        if (!value.isString()) return {};
        const auto s = value.toString();
        if (s.isEmpty() || s.size() > 20) return {};
        for (const auto c : s)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return {};
        bool ok = false;
        const auto n = s.toULongLong(&ok);
        return ok ? std::optional<quint64>(n) : std::nullopt;
    };
    return {count("sourceIngressDropped"), count("sourceDisplayDropped"), count("sourceRecordDropped"),
            physical ? count("sourceExternalCanDropped") : std::nullopt};
}
} // namespace rd
