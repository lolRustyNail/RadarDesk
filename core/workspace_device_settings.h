// SPDX-License-Identifier: MIT
#pragma once

#include <QChar>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <array>
#include <cmath>

namespace rd {
// Pure portable persisted-format metadata: no hardware access, runtime
// authorization, SDK path, active mode or physical termination writes.
// Share the exact parser between v5 project preflight and the offline forms.
namespace workspace_device_detail {
inline bool exactInt(const QJsonValue &value, int low, int high, int &out) {
    if (!value.isDouble())
        return false;
    const double n = value.toDouble();
    if (!std::isfinite(n) || n < low || n > high || n != int(n))
        return false;
    out = int(n);
    return true;
}
} // namespace workspace_device_detail

inline const QVector<quint32> &workspaceArbRates() {
    static const QVector<quint32> rates{50000,100000,125000,250000,500000,800000,1000000};
    return rates;
}
inline const QVector<quint32> &workspaceDataRates() {
    static const QVector<quint32> rates{100000,125000,250000,500000,800000,1000000,2000000,4000000,5000000};
    return rates;
}

struct WorkspaceCanFormat {
    bool enabled = false;
    int arbitration = 500000, data = 2000000;
    bool nonIso = false;
};

// An entirely empty object denotes the existing offline defaults. Otherwise
// all schema-1 required fields must be present and well typed. Validate before
// assigning out: a failed parse leaves any existing draft untouched.
inline bool parseWorkspaceCanFormat(const QJsonObject &json, std::array<WorkspaceCanFormat,2> *out,
                                    QString *error = nullptr) {
    if (error) error->clear();
    const auto reject = [&](const QString &why) { if (error) *error = why; return false; };
    using workspace_device_detail::exactInt;
    std::array<WorkspaceCanFormat,2> values{};
    values[0].enabled = true;
    if (!json.isEmpty()) {
        int version = 0;
        const auto entries = json.value("channels").toArray();
        if (!exactInt(json.value("schema"),1,1,version) || !json.value("channels").isArray() ||
            entries.size() != 2)
            return reject(QStringLiteral("CAN 工作区配置版本或通道数无效。"));
        bool seen[2]{};
        for (const auto &value : entries) {
            const auto entry = value.toObject();
            int index = -1, arb = 0, data = 0;
            if (!value.isObject() || !exactInt(entry.value("index"),0,1,index) || seen[index] ||
                !entry.value("enabled").isBool() || !entry.value("nonIso").isBool() ||
                !exactInt(entry.value("arbitrationBps"),50000,1000000,arb) ||
                !exactInt(entry.value("dataBps"),100000,5000000,data) ||
                !workspaceArbRates().contains(quint32(arb)) || !workspaceDataRates().contains(quint32(data)))
                return reject(QStringLiteral("CAN 工作区配置含重复通道或不支持的位速率/协议。"));
            seen[index] = true;
            values[index] = {entry.value("enabled").toBool(),arb,data,entry.value("nonIso").toBool()};
        }
    }
    if (out) *out = values;
    return true;
}

struct WorkspaceSerialFormat {
    int baud = 115200, dataBits = 8, stopBits = 1;
    QChar parity = QLatin1Char('N');
};

inline bool parseWorkspaceSerialFormat(const QJsonObject &json, WorkspaceSerialFormat *out,
                                       QString *error = nullptr) {
    if (error) error->clear();
    using workspace_device_detail::exactInt;
    WorkspaceSerialFormat value;
    if (!json.isEmpty()) {
        int version = 0;
        const auto parity = json.value("parity").toString();
        if (!exactInt(json.value("schema"),1,1,version) ||
            !exactInt(json.value("baud"),300,4000000,value.baud) ||
            !exactInt(json.value("dataBits"),5,8,value.dataBits) ||
            !exactInt(json.value("stopBits"),1,2,value.stopBits) ||
            !json.value("parity").isString() || (parity != "N" && parity != "E" && parity != "O")) {
            if (error) *error = QStringLiteral("UART 工作区参数版本、波特率、数据位、校验或停止位无效。");
            return false;
        }
        value.parity = parity.at(0);
    }
    if (out) *out = value;
    return true;
}
} // namespace rd
