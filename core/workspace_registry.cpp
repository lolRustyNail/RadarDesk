// SPDX-License-Identifier: MIT
#include "core/workspace_registry.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace rd {
namespace {
constexpr int MaxText = 128;
constexpr int MaxViewId = 96;
constexpr int MaxPort = 120;
constexpr int MaxDeviceIndex = 31;

bool fail(QString *error, const QString &message) {
    if (error)
        *error = message;
    return false;
}
void clearError(QString *error) {
    if (error)
        error->clear();
}

// Keep labels readable and bounded. UTF-16 surrogate pairs (e.g. emoji)
// are fine; unpaired surrogates, invisible formatting/control and line
// separators are not accepted as persistent metadata.
bool validTextCharacters(const QString &text) {
    for (qsizetype i = 0; i < text.size(); ++i) {
        const auto c = text.at(i);
        if (c.isHighSurrogate()) {
            if (i + 1 >= text.size() || !text.at(i + 1).isLowSurrogate())
                return false;
            ++i;
            continue;
        }
        if (c.isLowSurrogate())
            return false;
        switch (c.category()) {
        case QChar::Other_Control:
        case QChar::Other_Format:
        case QChar::Separator_Line:
        case QChar::Separator_Paragraph:
            return false;
        default:
            break;
        }
    }
    return true;
}
bool validText(const QString &text, int limit = MaxText) {
    return !text.isEmpty() && text.size() <= limit && text == text.trimmed() && validTextCharacters(text);
}
bool validDeviceId(const QString &id) {
    if (id.size() != 36)
        return false;
    const QUuid uuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}
bool validViewId(const QString &id) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_.:-]{0,95}$"));
    return id.size() <= MaxViewId && validText(id, MaxViewId) && re.match(id).hasMatch();
}
bool sameKeys(const QJsonObject &object, std::initializer_list<const char *> expected) {
    if (object.size() != qsizetype(expected.size()))
        return false;
    for (const char *key : expected)
        if (!object.contains(QString::fromLatin1(key)))
            return false;
    return true;
}
bool readString(const QJsonObject &object, const char *key, QString *out) {
    const auto value = object.value(QString::fromLatin1(key));
    if (!value.isString())
        return false;
    *out = value.toString();
    return true;
}
bool readInt(const QJsonObject &object, const char *key, int minimum, int maximum, int *out) {
    const auto value = object.value(QString::fromLatin1(key));
    if (!value.isDouble())
        return false;
    const double n = value.toDouble();
    if (!std::isfinite(n) || n < minimum || n > maximum || std::trunc(n) != n)
        return false;
    *out = int(n);
    return true;
}
std::optional<DeviceKind> parseDeviceKind(const QString &key) {
    for (auto kind : {DeviceKind::Zlg200U, DeviceKind::Serial, DeviceKind::EthernetPlanned})
        if (WorkspaceRegistry::deviceKindKey(kind) == key)
            return kind;
    return std::nullopt;
}
std::optional<ViewKind> parseViewKind(const QString &key) {
    for (auto kind : {ViewKind::Trace, ViewKind::Console, ViewKind::Log, ViewKind::Uart, ViewKind::Tx,
                      ViewKind::Scope, ViewKind::Dbc, ViewKind::Statistics, ViewKind::Sessions,
                      ViewKind::Timeline, ViewKind::Watch, ViewKind::Health, ViewKind::FaultRules,
                      ViewKind::Inspector})
        if (WorkspaceRegistry::viewKindKey(kind) == key)
            return kind;
    return std::nullopt;
}
QVector<EndpointProfile> deviceEndpoints(const DeviceProfile &d) {
    if (d.kind == DeviceKind::Zlg200U) {
        return {{d.id + QStringLiteral("/can0"), d.id, d.label + QStringLiteral(" · CAN0"),
                 QStringLiteral("CAN0"), d.kind},
                {d.id + QStringLiteral("/can1"), d.id, d.label + QStringLiteral(" · CAN1"),
                 QStringLiteral("CAN1"), d.kind}};
    }
    if (d.kind == DeviceKind::Serial) {
        return {{d.id + QStringLiteral("/uart"), d.id, d.label + QStringLiteral(" · ") + d.port,
                 QStringLiteral("SERIAL:") + d.port, d.kind}};
    }
    return {}; // Ethernet is explicitly planned, not a runnable endpoint.
}
// Exact stable endpoint IDs only; no matching by channel/port aliases.
void clearDependentBindings(QVector<ViewProfile> &views, const DeviceProfile &device) {
    QSet<QString> removedIds;
    for (const auto &ep : deviceEndpoints(device))
        removedIds.insert(ep.id);
    for (auto &v : views)
        if (removedIds.contains(v.binding))
            v.binding.clear();
}
bool compatible(ViewKind kind, const EndpointProfile &ep) {
    switch (kind) {
    case ViewKind::Trace:
    case ViewKind::Console:
    case ViewKind::Log:
    case ViewKind::Tx:
        return ep.kind == DeviceKind::Zlg200U &&
               (ep.channel == QStringLiteral("CAN0") || ep.channel == QStringLiteral("CAN1"));
    case ViewKind::Uart:
        return ep.kind == DeviceKind::Serial && ep.channel.startsWith(QStringLiteral("SERIAL:"));
    default:
        return false;
    }
}
bool validateDeviceSpec(const QVector<DeviceProfile> &devices, DeviceKind kind, const QString &label,
                        const QString &requestedPort, int index, QString *normalizedPort, QString *error) {
    if (devices.size() >= WorkspaceRegistry::MaxDevices)
        return fail(error, QStringLiteral("Maximum number of device profiles reached (32)"));
    if (WorkspaceRegistry::deviceKindKey(kind).isEmpty())
        return fail(error, QStringLiteral("Unknown device kind"));
    if (!validText(label))
        return fail(error, QStringLiteral("Invalid device label"));
    if (kind == DeviceKind::Zlg200U) {
        if (index < 0 || index > MaxDeviceIndex || !requestedPort.isEmpty())
            return fail(error, QStringLiteral("ZLG profile needs device index 0–31 and no serial port"));
        if (std::any_of(devices.cbegin(), devices.cend(), [](const auto &d) {
                return d.kind == DeviceKind::Zlg200U;
            }))
            return fail(error, QStringLiteral("Only one ZLG 200U profile is supported"));
        normalizedPort->clear();
        return true;
    }
    if (index != 0)
        return fail(error, QStringLiteral("Device index applies only to ZLG profiles"));
    if (kind == DeviceKind::EthernetPlanned) {
        if (!requestedPort.isEmpty())
            return fail(error, QStringLiteral("Planned Ethernet profile has no active endpoint"));
        normalizedPort->clear();
        return true;
    }
    const QString port = WorkspaceRegistry::canonicalSerialPort(requestedPort);
    if (port.isEmpty())
        return fail(error, QStringLiteral("Invalid explicit serial profile port"));
    int serialCount = 0;
    for (const auto &d : devices) {
        if (d.kind != DeviceKind::Serial)
            continue;
        ++serialCount;
        if (d.port == port)
            return fail(error, QStringLiteral("Duplicate canonical serial port in project"));
    }
    if (serialCount >= WorkspaceRegistry::MaxSerialDevices)
        return fail(error, QStringLiteral("Maximum of 8 serial profiles"));
    *normalizedPort = port;
    return true;
}
} // namespace

QString WorkspaceRegistry::deviceKindKey(DeviceKind kind) {
    switch (kind) {
    case DeviceKind::Zlg200U:
        return QStringLiteral("zlg200u");
    case DeviceKind::Serial:
        return QStringLiteral("serial");
    case DeviceKind::EthernetPlanned:
        return QStringLiteral("ethernetPlanned");
    }
    return {};
}
QString WorkspaceRegistry::viewKindKey(ViewKind kind) {
    switch (kind) {
    case ViewKind::Trace: return QStringLiteral("trace");
    case ViewKind::Console: return QStringLiteral("console");
    case ViewKind::Log: return QStringLiteral("log");
    case ViewKind::Uart: return QStringLiteral("uart");
    case ViewKind::Tx: return QStringLiteral("tx");
    case ViewKind::Scope: return QStringLiteral("scope");
    case ViewKind::Dbc: return QStringLiteral("dbc");
    case ViewKind::Statistics: return QStringLiteral("statistics");
    case ViewKind::Sessions: return QStringLiteral("sessions");
    case ViewKind::Timeline: return QStringLiteral("timeline");
    case ViewKind::Watch: return QStringLiteral("watch");
    case ViewKind::Health: return QStringLiteral("health");
    case ViewKind::FaultRules: return QStringLiteral("faultRules");
    case ViewKind::Inspector: return QStringLiteral("inspector");
    }
    return {};
}
bool WorkspaceRegistry::requiresBinding(ViewKind kind) {
    switch (kind) {
    case ViewKind::Trace:
    case ViewKind::Console:
    case ViewKind::Log:
    case ViewKind::Uart:
    case ViewKind::Tx:
        return true;
    default:
        return false;
    }
}
QString WorkspaceRegistry::canonicalSerialPort(const QString &input) {
    if (input.size() > MaxPort + 4 || !validTextCharacters(input))
        return {};
    QString name = input.trimmed();
    if (!validText(name, MaxPort))
        return {};
    // Normalize Windows names on every host. Persisting a Windows project
    // on Linux must not depend on attached hardware or host-specific aliases.
    const bool windowsPrefix = name.startsWith(QString::fromLatin1("\\\\.\\"));
    if (windowsPrefix)
        name.remove(0, 4);
    static const QRegularExpression com(QStringLiteral("^COM([1-9][0-9]{0,4})$"),
                                        QRegularExpression::CaseInsensitiveOption);
    const auto match = com.match(name);
    if (match.hasMatch())
        return QStringLiteral("COM") + match.captured(1);
    if (windowsPrefix)
        return {};
    // On Unix, allow only explicit canonical-looking tty/PTY/rfcomm device
    // names. Do not probe the filesystem or persist a by-id symlink alias:
    // the real serial adapter will independently validate a selected device
    // when the operator explicitly opens it.
    static const QRegularExpression unixPort(
        QStringLiteral("^/dev/(?:tty[A-Za-z0-9][A-Za-z0-9_.-]*|rfcomm[0-9]+|pts/(?:0|[1-9][0-9]{0,5})|cu\\.[A-Za-z0-9][A-Za-z0-9_.-]*)$"));
    return unixPort.match(name).hasMatch() && !name.contains(QStringLiteral("..")) ? name : QString();
}
QVector<EndpointProfile> WorkspaceRegistry::endpoints() const {
    QVector<EndpointProfile> result;
    result.reserve(m_devices.size() + 1);
    for (const auto &d : m_devices) {
        const auto values = deviceEndpoints(d);
        for (const auto &ep : values)
            result.push_back(ep);
    }
    return result;
}
std::optional<DeviceProfile> WorkspaceRegistry::device(const QString &id) const {
    for (const auto &d : m_devices)
        if (d.id == id)
            return d;
    return std::nullopt;
}
std::optional<ViewProfile> WorkspaceRegistry::view(const QString &id) const {
    for (const auto &v : m_views)
        if (v.id == id)
            return v;
    return std::nullopt;
}
std::optional<EndpointProfile> WorkspaceRegistry::endpoint(const QString &id) const {
    for (const auto &d : m_devices) {
        const auto values = deviceEndpoints(d);
        for (const auto &ep : values)
            if (ep.id == id)
                return ep;
    }
    return std::nullopt;
}
bool WorkspaceRegistry::addDevice(DeviceKind kind, const QString &label, const QString &port, int canIndex,
                                  QString *id, QString *error) {
    clearError(error);
    if (id)
        id->clear();
    if (label.size() > MaxText || !validTextCharacters(label))
        return fail(error, QStringLiteral("Invalid device label"));
    const QString normalizedLabel = label.trimmed();
    QString normalizedPort;
    if (!validateDeviceSpec(m_devices, kind, normalizedLabel, port, canIndex, &normalizedPort, error))
        return false;
    QString generated;
    do {
        generated = QUuid::createUuid().toString(QUuid::WithoutBraces);
    } while (device(generated) || view(generated));
    m_devices.push_back({generated, normalizedLabel, normalizedPort, kind, canIndex});
    if (id)
        *id = generated;
    return true;
}
bool WorkspaceRegistry::removeDevice(const QString &id, QString *error) {
    clearError(error);
    for (qsizetype i = 0; i < m_devices.size(); ++i) {
        if (m_devices.at(i).id != id)
            continue;
        clearDependentBindings(m_views, m_devices.at(i));
        m_devices.removeAt(i);
        return true;
    }
    return fail(error, QStringLiteral("Unknown device profile ID"));
}
bool WorkspaceRegistry::renameDevice(const QString &id, const QString &label, QString *error) {
    const QString requestedId = id;
    const QString requestedLabel = label;
    clearError(error);
    const auto current = device(requestedId);
    if (!current)
        return fail(error, QStringLiteral("Unknown device profile ID"));
    return editDevice(requestedId, requestedLabel, current->port, current->canIndex, error);
}
bool WorkspaceRegistry::editDevice(const QString &id, const QString &label, const QString &port, int canIndex,
                                   QString *error, QString *resultId) {
    // Copy inputs before writing outputs: callers may update their selected
    // device ID in place by passing the same QString as id and resultId.
    const QString requestedId = id;
    const QString requestedLabel = label;
    const QString requestedPort = port;
    clearError(error);
    if (resultId)
        resultId->clear();
    for (qsizetype i = 0; i < m_devices.size(); ++i) {
        const DeviceProfile current = m_devices.at(i);
        if (current.id != requestedId)
            continue;
        if (requestedLabel.size() > MaxText || !validTextCharacters(requestedLabel))
            return fail(error, QStringLiteral("Invalid device label"));
        const QString normalizedLabel = requestedLabel.trimmed();
        // Validate against every other profile. Removing this profile only
        // from the validation copy permits edit-at-capacity and self aliases,
        // while still catching collisions with any other physical device.
        auto others = m_devices;
        others.removeAt(i);
        QString normalizedPort;
        if (!validateDeviceSpec(others, current.kind, normalizedLabel, requestedPort, canIndex,
                                &normalizedPort, error))
            return false;
        const bool physicalChanged = current.canIndex != canIndex || current.port != normalizedPort;
        DeviceProfile replacement{current.id, normalizedLabel, normalizedPort, current.kind, canIndex};
        if (physicalChanged) {
            // New physical identity = new UUID, rather than reusing the old
            // endpoint namespace. An explicitly stale binding from another
            // view, project field or UI selection cannot target replacement.
            do {
                replacement.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            } while (device(replacement.id) || view(replacement.id));
        }
        // Prepare both halves of the transaction before publishing either.
        // Pure metadata; never opens a device or restores authorization.
        auto updatedDevices = m_devices;
        updatedDevices[i] = replacement;
        auto updatedViews = m_views;
        if (physicalChanged)
            clearDependentBindings(updatedViews, current);
        m_devices = std::move(updatedDevices);
        m_views = std::move(updatedViews);
        if (resultId)
            *resultId = replacement.id;
        return true;
    }
    return fail(error, QStringLiteral("Unknown device profile ID"));
}
bool WorkspaceRegistry::addView(ViewKind kind, const QString &id, const QString &title, QString *error) {
    clearError(error);
    if (m_views.size() >= MaxViews)
        return fail(error, QStringLiteral("Maximum number of view profiles reached (32)"));
    if (viewKindKey(kind).isEmpty())
        return fail(error, QStringLiteral("Unknown view kind"));
    if (!validViewId(id) || view(id) || device(id))
        return fail(error, QStringLiteral("Invalid or duplicate view ID"));
    if (title.size() > MaxText || !validTextCharacters(title) || !validText(title.trimmed()))
        return fail(error, QStringLiteral("Invalid view title"));
    m_views.push_back({id, title.trimmed(), {}, kind});
    return true;
}
bool WorkspaceRegistry::removeView(const QString &id) {
    for (qsizetype i = 0; i < m_views.size(); ++i)
        if (m_views.at(i).id == id) {
            m_views.removeAt(i);
            return true;
        }
    return false;
}
bool WorkspaceRegistry::renameView(const QString &id, const QString &title, QString *error) {
    const QString requestedId = id;
    const QString requestedTitle = title;
    clearError(error);
    if (requestedTitle.size() > MaxText || !validTextCharacters(requestedTitle) ||
        !validText(requestedTitle.trimmed()))
        return fail(error, QStringLiteral("Invalid view title"));
    for (auto &v : m_views)
        if (v.id == requestedId) {
            v.title = requestedTitle.trimmed();
            return true;
        }
    return fail(error, QStringLiteral("Unknown view profile ID"));
}
bool WorkspaceRegistry::setBinding(const QString &viewId, const QString &endpointId, QString *error) {
    clearError(error);
    for (auto &v : m_views) {
        if (v.id != viewId)
            continue;
        if (endpointId.isEmpty()) {
            v.binding.clear();
            return true;
        }
        if (!requiresBinding(v.kind))
            return fail(error, QStringLiteral("Project-wide view cannot bind an endpoint"));
        const auto ep = endpoint(endpointId);
        if (!ep)
            return fail(error, QStringLiteral("Unknown stable endpoint ID (channel aliases are not bindings)"));
        if (!compatible(v.kind, *ep))
            return fail(error, QStringLiteral("Endpoint is incompatible with view kind"));
        v.binding = ep->id;
        return true;
    }
    return fail(error, QStringLiteral("Unknown view profile ID"));
}
QJsonObject WorkspaceRegistry::toJson() const {
    QJsonArray devices, views;
    for (const auto &d : m_devices) {
        devices.append(QJsonObject{{"id", d.id}, {"label", d.label}, {"port", d.port},
                                   {"kind", deviceKindKey(d.kind)}, {"canIndex", d.canIndex}});
    }
    for (const auto &v : m_views) {
        views.append(QJsonObject{{"id", v.id}, {"title", v.title}, {"binding", v.binding},
                                 {"kind", viewKindKey(v.kind)}});
    }
    return QJsonObject{{"version", 1}, {"devices", devices}, {"views", views}};
}
bool WorkspaceRegistry::fromJson(const QJsonObject &json, QString *error) {
    clearError(error);
    int version = 0;
    if (!sameKeys(json, {"version", "devices", "views"}) || !readInt(json, "version", 1, 1, &version) ||
        !json.value("devices").isArray() || !json.value("views").isArray())
        return fail(error, QStringLiteral("Invalid workspace registry schema (expected strict version 1)"));
    const auto devices = json.value("devices").toArray();
    const auto views = json.value("views").toArray();
    if (devices.size() > MaxDevices || views.size() > MaxViews)
        return fail(error, QStringLiteral("Workspace registry input exceeds profile limits"));
    WorkspaceRegistry candidate;
    for (const auto &value : devices) {
        if (!value.isObject())
            return fail(error, QStringLiteral("Invalid device profile object"));
        const auto object = value.toObject();
        QString id, label, port, key;
        int index = 0;
        if (!sameKeys(object, {"id", "label", "port", "kind", "canIndex"}) ||
            !readString(object, "id", &id) || !readString(object, "label", &label) ||
            !readString(object, "port", &port) || !readString(object, "kind", &key) ||
            !readInt(object, "canIndex", 0, MaxDeviceIndex, &index) ||
            !validDeviceId(id) || candidate.device(id))
            return fail(error, QStringLiteral("Malformed or duplicate device profile ID/fields"));
        const auto kind = parseDeviceKind(key);
        if (!kind)
            return fail(error, QStringLiteral("Unknown device kind in registry"));
        QString normalizedPort;
        if (!validateDeviceSpec(candidate.m_devices, *kind, label, port, index, &normalizedPort, error))
            return false;
        if (normalizedPort != port)
            return fail(error, QStringLiteral("Noncanonical stored serial port; explicit profile migration required"));
        candidate.m_devices.push_back({id, label, normalizedPort, *kind, index});
    }
    for (const auto &value : views) {
        if (!value.isObject())
            return fail(error, QStringLiteral("Invalid view profile object"));
        const auto object = value.toObject();
        QString id, title, binding, key;
        if (!sameKeys(object, {"id", "title", "binding", "kind"}) ||
            !readString(object, "id", &id) || !readString(object, "title", &title) ||
            !readString(object, "binding", &binding) || !readString(object, "kind", &key) ||
            !validText(title) || binding.size() > 64)
            return fail(error, QStringLiteral("Malformed view profile fields"));
        const auto kind = parseViewKind(key);
        if (!kind)
            return fail(error, QStringLiteral("Unknown view kind in registry"));
        if (!candidate.addView(*kind, id, title, error))
            return false;
        if (!candidate.setBinding(id, binding, error))
            return false;
    }
    m_devices = std::move(candidate.m_devices);
    m_views = std::move(candidate.m_views);
    return true;
}
} // namespace rd
