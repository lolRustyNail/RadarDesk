// SPDX-License-Identifier: MIT
#pragma once
#include <QJsonObject>

namespace rd {
// Classify the archive's declaration, not the operator's name, and not the
// authenticity/completeness of the interrupted original. Only schema 2 can
// contain a RadarDesk-recovered stream. The native writer since v0.8 uses
// metadataKind="recovery-prefix"; "recovered-prefix" is a legacy spelling.
inline bool declaresRecoveredPrefix(const QJsonObject &header) {
    if (header.value("schema").toInt(-1) != 2)
        return false;
    const auto isTag = [](const QJsonValue &value) {
        const auto tag = value.toString();
        return tag == QLatin1String("recovery-prefix") || tag == QLatin1String("recovered-prefix");
    };
    // An explicit top-level origin always wins, including user-supplied. Its
    // configuration is arbitrary and may legitimately have a "recovery" key.
    if (header.contains("metadataKind"))
        return isTag(header.value("metadataKind"));
    // Earlier quick readers also inspected config.kind when no top-level tag
    // existed. Preserve an explicitly tagged, structured historical prefix,
    // never keyword-substring matches or an arbitrary/empty nested object.
    const auto config = header.value("config").toObject();
    return isTag(config.value("kind")) &&
           config.value("recovery").toObject().value("originalLossUnknown").toBool(false);
}
} // namespace rd
