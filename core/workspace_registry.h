// SPDX-License-Identifier: MIT
#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>
#include <optional>

namespace rd {
enum class DeviceKind { Zlg200U, Serial, EthernetPlanned };
enum class ViewKind {
    Trace, Console, Log, Uart, Tx, Scope, Dbc, Statistics, Sessions, Timeline, Watch, Health,
    FaultRules, Inspector
};
struct DeviceProfile {
    QString id, label, port;
    DeviceKind kind = DeviceKind::Zlg200U;
    int canIndex = 0; // physical ZLG device index, not CAN channel
};
struct EndpointProfile {
    QString id, deviceId, label, channel;
    DeviceKind kind = DeviceKind::Zlg200U;
};
struct ViewProfile {
    QString id, title, binding; // binding is a stable endpoint ID, never a raw channel alias
    ViewKind kind = ViewKind::Trace;
};

// Pure project metadata. No device discovery/open/close, runtime state,
// automatic authorization, TX, filesystem probing or historical event changes.
class WorkspaceRegistry {
  public:
    static constexpr int MaxDevices = 32;
    static constexpr int MaxViews = 32;
    static constexpr int MaxSerialDevices = 8;
    const QVector<DeviceProfile> &devices() const { return m_devices; }
    const QVector<ViewProfile> &views() const { return m_views; }
    QVector<EndpointProfile> endpoints() const;
    std::optional<DeviceProfile> device(const QString &id) const;
    std::optional<ViewProfile> view(const QString &id) const;
    std::optional<EndpointProfile> endpoint(const QString &id) const;

    bool addDevice(DeviceKind, const QString &label, const QString &port = {}, int canIndex = 0,
                   QString *id = nullptr, QString *error = nullptr);
    bool removeDevice(const QString &id, QString *error = nullptr);
    // Label-only edits retain device/endpoint identities and dependent
    // bindings. A changed physical CAN index or canonical serial port is an
    // explicit profile replacement: a fresh UUID in the same slot, with
    // old endpoint bindings cleared. resultId receives the current UUID on
    // success (and is empty on failure); stale endpoint IDs never resolve.
    bool renameDevice(const QString &id, const QString &label, QString *error = nullptr);
    bool editDevice(const QString &id, const QString &label, const QString &port, int canIndex,
                    QString *error = nullptr, QString *resultId = nullptr);
    bool addView(ViewKind, const QString &id, const QString &title, QString *error = nullptr);
    bool removeView(const QString &id);
    bool renameView(const QString &id, const QString &title, QString *error = nullptr);
    bool setBinding(const QString &viewId, const QString &endpointId, QString *error = nullptr);
    static bool requiresBinding(ViewKind);
    static QString deviceKindKey(DeviceKind);
    static QString viewKindKey(ViewKind);
    // Portable syntactic profile identity; actual adapter availability is
    // independent, and must still be confirmed by an explicit open action.
    static QString canonicalSerialPort(const QString &);
    QJsonObject toJson() const;
    // Schema version 1. Entire registry remains unchanged on malformed,
    // duplicate, unsupported or dangling/incompatible-binding input.
    bool fromJson(const QJsonObject &, QString *error = nullptr);

  private:
    QVector<DeviceProfile> m_devices;
    QVector<ViewProfile> m_views;
};
} // namespace rd
