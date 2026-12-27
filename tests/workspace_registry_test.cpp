// SPDX-License-Identifier: MIT
#include "core/workspace_registry.h"
#include "core/workspace_device_settings.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QUuid>
#include <cstdio>
#include <utility>

using namespace rd;
namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *description) {
    ++checks;
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", description);
    }
}
QJsonObject changeArrayField(QJsonObject root, const QString &array, int index, const QString &key,
                             const QJsonValue &value) {
    auto a = root.value(array).toArray();
    auto o = a.at(index).toObject();
    o.insert(key, value);
    a.replace(index, o);
    root.insert(array, a);
    return root;
}
void rejectUnchanged(WorkspaceRegistry &registry, const QJsonObject &bad, const char *description) {
    const auto before = registry.toJson();
    QString error;
    check(!registry.fromJson(bad, &error) && !error.isEmpty() && registry.toJson() == before, description);
}
QJsonObject canFormat(int a0, int d0, int a1, int d1) {
    return QJsonObject{{"schema",1},{"channels",QJsonArray{
        QJsonObject{{"index",0},{"enabled",false},{"arbitrationBps",a0},{"dataBps",d0},{"nonIso",true}},
        QJsonObject{{"index",1},{"enabled",true},{"arbitrationBps",a1},{"dataBps",d1},{"nonIso",false}}}}};
}
bool sameCan(const WorkspaceCanFormat &a, const WorkspaceCanFormat &b) {
    return a.enabled == b.enabled && a.arbitration == b.arbitration && a.data == b.data && a.nonIso == b.nonIso;
}
bool sameSerial(const WorkspaceSerialFormat &a, const WorkspaceSerialFormat &b) {
    return a.baud == b.baud && a.dataBits == b.dataBits && a.stopBits == b.stopBits && a.parity == b.parity;
}
void testDeviceFormats() {
    QString error = "stale";
    std::array<WorkspaceCanFormat,2> can{};
    WorkspaceSerialFormat serial;
    check(parseWorkspaceCanFormat({},&can,&error) && error.isEmpty() &&
          sameCan(can[0],{true,500000,2000000,false}) && sameCan(can[1],{false,500000,2000000,false}),
          "empty CAN format uses existing offline defaults");
    error = "stale";
    check(parseWorkspaceSerialFormat({},&serial,&error) && error.isEmpty() &&
          sameSerial(serial,{115200,8,1,QLatin1Char('N')}),
          "empty serial format uses existing offline defaults");
    // Independent fixed expectations, not derived from the production lists.
    for (int arb : {50000,100000,125000,250000,500000,800000,1000000})
        for (int data : {100000,125000,250000,500000,800000,1000000,2000000,4000000,5000000}) {
            check(parseWorkspaceCanFormat(canFormat(arb,data,800000,5000000),&can,&error) &&
                  error.isEmpty() && sameCan(can[0],{false,arb,data,true}) &&
                  sameCan(can[1],{true,800000,5000000,false}),
                  "all previously offered CAN timings remain independently accepted on both channels");
        }
    const auto validCan = canFormat(250000,1000000,1000000,4000000);
    auto reversed = validCan;
    const auto rows = reversed.value("channels").toArray();
    reversed["channels"] = QJsonArray{rows.at(1),rows.at(0)};
    reversed["allowTx"] = true; // extra non-format fields remain ignored
    check(parseWorkspaceCanFormat(reversed,&can,&error) && sameCan(can[0],{false,250000,1000000,true}) &&
          sameCan(can[1],{true,1000000,4000000,false}),"two unique channel indices independent of array order");
    const auto originalCan = can;
    const auto rejectCan = [&](const QJsonObject &bad, const char *reason) {
        error.clear();
        check(!parseWorkspaceCanFormat(bad,&can,&error) && !error.isEmpty() &&
              sameCan(can[0],originalCan[0]) && sameCan(can[1],originalCan[1]) &&
              !parseWorkspaceCanFormat(bad,nullptr),reason);
    };
    auto bad = validCan; bad["schema"] = "1"; rejectCan(bad,"CAN schema text not silently coerced");
    bad = validCan; bad["schema"] = 2; rejectCan(bad,"unknown CAN schema rejected");
    bad = validCan; bad.remove("schema"); rejectCan(bad,"nonempty CAN format requires schema");
    bad = validCan; bad.remove("channels"); rejectCan(bad,"missing channel list rejected");
    bad = validCan; bad["channels"] = QJsonObject{}; rejectCan(bad,"wrong channel list type rejected");
    bad = validCan; bad["channels"] = QJsonArray{rows.at(0)}; rejectCan(bad,"truncated channel list rejected");
    bad = validCan; bad["channels"] = QJsonArray{rows.at(0),rows.at(1),rows.at(0)}; rejectCan(bad,"oversized channel array rejected");
    bad = validCan; bad["channels"] = QJsonArray{rows.at(0),false}; rejectCan(bad,"non-object channel rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"index",0),"duplicate CAN channel rejected without partial commit");
    rejectCan(changeArrayField(validCan,"channels",1,"index",2),"out-of-range CAN channel rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"index",0.5),"fractional CAN index rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"index",true),"boolean CAN index rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"enabled",1),"numeric enabled flag rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"nonIso","false"),"string protocol flag rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"arbitrationBps",123456),"unsupported in-range arbitration rate rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"dataBps",3000000),"unsupported in-range CAN data rate rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"dataBps",2000000.5),"fractional CAN data rate rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"dataBps",5000001),"out-of-range CAN data rate rejected");
    rejectCan(changeArrayField(validCan,"channels",1,"arbitrationBps",QStringLiteral("500000")),"text bitrate rejected");
    bad = validCan;
    auto incomplete = rows;
    auto last = incomplete.at(1).toObject(); last.remove("nonIso"); incomplete.replace(1,last);
    bad["channels"] = incomplete; rejectCan(bad,"missing required protocol flag rejected");
    auto bothOff = changeArrayField(validCan,"channels",1,"enabled",false);
    check(parseWorkspaceCanFormat(bothOff,&can,&error) && !can[0].enabled && !can[1].enabled,
          "valid offline all-disabled draft remains supported");

    for (int baud : {300,57600,4000000})
        for (int bits : {5,6,7,8})
            for (int stop : {1,2})
                for (const QString &parity : {QStringLiteral("N"),QStringLiteral("E"),QStringLiteral("O")}) {
                    const QJsonObject valid{{"schema",1},{"baud",baud},{"dataBits",bits},{"stopBits",stop},
                                           {"parity",parity},{"allowTx",true}};
                    check(parseWorkspaceSerialFormat(valid,&serial,&error) && error.isEmpty() &&
                          sameSerial(serial,{baud,bits,stop,parity.at(0)}),
                          "all legal offline serial format boundaries and parities preserved");
                }
    const QJsonObject validSerial{{"schema",1},{"baud",57600},{"dataBits",7},{"parity","E"},{"stopBits",2}};
    check(parseWorkspaceSerialFormat(validSerial,&serial,&error) && sameSerial(serial,{57600,7,2,QLatin1Char('E')}),
          "non-default UART format exact");
    const auto originalSerial = serial;
    const auto rejectSerial = [&](const QJsonObject &bad, const char *reason) {
        error.clear();
        check(!parseWorkspaceSerialFormat(bad,&serial,&error) && !error.isEmpty() &&
              sameSerial(serial,originalSerial) && !parseWorkspaceSerialFormat(bad,nullptr),reason);
    };
    for (const QString &required : {QStringLiteral("schema"),QStringLiteral("baud"),QStringLiteral("dataBits"),
                                     QStringLiteral("parity"),QStringLiteral("stopBits")}) {
        bad = validSerial; bad.remove(required); rejectSerial(bad,"nonempty UART object requires each format field");
    }
    bad = validSerial; bad["schema"] = true; rejectSerial(bad,"boolean UART schema rejected");
    bad = validSerial; bad["schema"] = 1.5; rejectSerial(bad,"fractional UART schema rejected even without SerialPort");
    bad = validSerial; bad["schema"] = 2; rejectSerial(bad,"unknown UART schema rejected");
    bad = validSerial; bad["baud"] = 299; rejectSerial(bad,"UART baud below minimum rejected");
    bad = validSerial; bad["baud"] = 4000001; rejectSerial(bad,"UART baud above maximum rejected");
    bad = validSerial; bad["baud"] = "57600"; rejectSerial(bad,"UART text baud rejected");
    bad = validSerial; bad["dataBits"] = 7.5; rejectSerial(bad,"fractional UART bits rejected");
    bad = validSerial; bad["dataBits"] = 9; rejectSerial(bad,"out-of-range UART bits rejected");
    bad = validSerial; bad["stopBits"] = 0; rejectSerial(bad,"unsupported stop bits rejected");
    bad = validSerial; bad["stopBits"] = true; rejectSerial(bad,"boolean stop bits rejected");
    bad = validSerial; bad["parity"] = "e"; rejectSerial(bad,"unsupported parity rejected");
    bad = validSerial; bad["parity"] = QJsonValue(QJsonValue::Null); rejectSerial(bad,"null parity rejected");
    check(parseWorkspaceCanFormat(validCan,nullptr,&error) && error.isEmpty() &&
          parseWorkspaceSerialFormat(validSerial,nullptr,&error) && error.isEmpty(),
          "same parsers permit pure preflight with no output draft");
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    testDeviceFormats();
    WorkspaceRegistry registry;
    QString error, zlg, uart, ethernet;
    check(registry.devices().isEmpty() && registry.views().isEmpty() && registry.endpoints().isEmpty(),
          "empty registry has no implicit hardware or views");
    check(!registry.device("CAN0") && !registry.endpoint("CAN0") && !registry.view("traceDock"),
          "no alias or missing object resolves");
    check(registry.fromJson(registry.toJson(), &error) && error.isEmpty(), "empty version1 round trip");

    check(registry.addDevice(DeviceKind::Zlg200U, QStringLiteral(" ZLG 台架 "), {}, 7, &zlg, &error),
          "explicit ZLG profile created");
    check(!QUuid(zlg).isNull() && QUuid(zlg).toString(QUuid::WithoutBraces) == zlg &&
              registry.device(zlg)->label == QStringLiteral("ZLG 台架") && registry.device(zlg)->canIndex == 7,
          "stable UUID and label/index preserved");
    const QString can0 = zlg + "/can0", can1 = zlg + "/can1";
    check(registry.endpoints().size() == 2 && registry.endpoint(can0)->channel == "CAN0" &&
              registry.endpoint(can1)->channel == "CAN1" && registry.endpoint(can0)->deviceId == zlg,
          "one ZLG device has two independent stable logical endpoints");
    check(!registry.endpoint("CAN0") && !registry.endpoint(zlg), "only endpoint identity resolves");
    check(!registry.addDevice(DeviceKind::Zlg200U, "duplicate", {}, 8, nullptr, &error) && !error.isEmpty(),
          "second ZLG profile rejected");
    check(!registry.addDevice(DeviceKind::Zlg200U, "bad", {}, 32, nullptr, &error),
          "device index bounded by adapter contract");
    check(!registry.addDevice(DeviceKind::Zlg200U, "bad", "COM1", 0, nullptr, &error),
          "ZLG profile cannot carry serial port");
    check(registry.addDevice(DeviceKind::Serial, QStringLiteral("诊断串口"), " com7 ", 0, &uart, &error) &&
              registry.device(uart)->port == "COM7",
          "COM canonicalization portable across host OS");
    const QString uartEndpoint = uart + "/uart";
    check(registry.endpoint(uartEndpoint)->channel == "SERIAL:COM7" &&
              registry.endpoint(uartEndpoint)->deviceId == uart,
          "serial endpoint has canonical independent source");
    check(!registry.addDevice(DeviceKind::Serial, "duplicate", QString::fromLatin1("\\\\.\\cOm7"), 0, nullptr,
                              &error),
          "Windows device namespace alias cannot duplicate canonical port");
    check(!registry.addDevice(DeviceKind::Serial, "bad", "COM8", 1, nullptr, &error),
          "serial profile cannot carry CAN device index");
    check(registry.addDevice(DeviceKind::EthernetPlanned, "Ethernet future", {}, 0, &ethernet, &error) &&
              registry.endpoints().size() == 3 && !registry.endpoint(ethernet + "/ethernet"),
          "planned Ethernet never pretends to be a live endpoint");
    check(!registry.addDevice(DeviceKind::EthernetPlanned, "bad", "COM99", 0, nullptr, &error),
          "planned Ethernet cannot hold serial configuration");
    check(!registry.addDevice(static_cast<DeviceKind>(99), "unknown", {}, 0, nullptr, &error),
          "unknown device kind rejected");
    check(!registry.addDevice(DeviceKind::EthernetPlanned, "bad\n", {}, 0, nullptr, &error),
          "raw label control character rejected before trimming");
    check(!registry.addDevice(DeviceKind::EthernetPlanned, QString(129, QChar('x')), {}, 0, nullptr, &error),
          "label length cap");

    for (const QString &port : {QStringLiteral("COM0"), QStringLiteral("COM01"), QStringLiteral("COM100000"),
                                QStringLiteral("SERIAL:COM8"), QStringLiteral("C:/COM8"),
                                QStringLiteral("COM8\n"), QStringLiteral("/dev/serial/by-id/alias"),
                                QStringLiteral("/dev/../ttyUSB0"), QStringLiteral("/dev/pts/01"),
                                QString::fromLatin1("\\\\./dev/ttyUSB0"),
                                QString::fromLatin1("\\\\.\\/dev/ttyUSB0"), QStringLiteral("COM7/../COM8")})
        check(WorkspaceRegistry::canonicalSerialPort(port).isEmpty(), "invalid control/path/device alias rejected");
    check(WorkspaceRegistry::canonicalSerialPort(QString::fromLatin1("\\\\.\\com99999")) == "COM99999",
          "canonical explicit Windows maximum");
    check(WorkspaceRegistry::canonicalSerialPort("/dev/ttyUSB0") == "/dev/ttyUSB0" &&
              WorkspaceRegistry::canonicalSerialPort("/dev/pts/3") == "/dev/pts/3",
          "canonical-looking Unix device names persisted without probing");

    for (auto [kind, id] : {std::pair{ViewKind::Trace, "traceDock"}, std::pair{ViewKind::Console, "consoleDock"},
                            std::pair{ViewKind::Log, "logDock"}, std::pair{ViewKind::Tx, "txDock"},
                            std::pair{ViewKind::Uart, "uartDock"}, std::pair{ViewKind::Scope, "scopeDock"},
                            std::pair{ViewKind::Dbc, "dbcDock"}, std::pair{ViewKind::Statistics, "statsDock"},
                            std::pair{ViewKind::Sessions, "sessionsDock"}, std::pair{ViewKind::Timeline, "timelineDock"},
                            std::pair{ViewKind::Watch, "watchDock"}, std::pair{ViewKind::Health, "healthDock"},
                            std::pair{ViewKind::FaultRules, "rulesDock"}, std::pair{ViewKind::Inspector, "inspectDock"}})
        check(registry.addView(kind, id, id, &error), "all supported view kinds add");
    check(!registry.addView(ViewKind::Trace, "traceDock", "duplicate", &error), "duplicate view key rejected");
    check(!registry.addView(ViewKind::Trace, "x\n", "bad", &error) &&
              !registry.addView(ViewKind::Trace, "", "bad", &error) &&
              !registry.addView(ViewKind::Trace, "bad/slash", "bad", &error),
          "malformed view IDs rejected");
    check(!registry.addView(ViewKind::Trace, zlg, "device ID collision", &error), "global identity collision");
    check(!registry.addView(static_cast<ViewKind>(99), "badKind", "bad", &error), "unknown view kind rejected");
    check(!registry.addView(ViewKind::Trace, "badTitle", "title\n", &error), "raw title control rejected");
    check(registry.setBinding("traceDock", can0, &error) && registry.setBinding("consoleDock", can1, &error) &&
              registry.setBinding("logDock", can0, &error) && registry.setBinding("txDock", can1, &error) &&
              registry.setBinding("uartDock", uartEndpoint, &error),
          "compatible independent view bindings");
    check(registry.view("traceDock")->binding == can0 && registry.view("logDock")->binding == can0 &&
              registry.view("consoleDock")->binding == can1,
          "overlapping passive view subscriptions allowed, no duplicate device");
    check(!registry.setBinding("traceDock", uartEndpoint, &error) &&
              registry.view("traceDock")->binding == can0 && !registry.setBinding("uartDock", can0, &error),
          "incompatible binding rejected without changing current selection");
    check(!registry.setBinding("scopeDock", can0, &error) &&
              !registry.setBinding("traceDock", "CAN0", &error) &&
              !registry.setBinding("uartDock", "SERIAL:COM7", &error),
          "global views cannot bind and raw aliases never resolve");
    check(!registry.setBinding("missing", "", &error), "unknown view cannot unbind");
    check(registry.setBinding("scopeDock", "", &error) && registry.setBinding("logDock", "", &error) &&
              registry.view("logDock")->binding.isEmpty(),
          "explicit unbind supported");
    check(registry.setBinding("logDock", can0, &error), "restore exact binding");
    check(WorkspaceRegistry::requiresBinding(ViewKind::Trace) && WorkspaceRegistry::requiresBinding(ViewKind::Console) &&
              WorkspaceRegistry::requiresBinding(ViewKind::Log) && WorkspaceRegistry::requiresBinding(ViewKind::Uart) &&
              WorkspaceRegistry::requiresBinding(ViewKind::Tx) && !WorkspaceRegistry::requiresBinding(ViewKind::Scope) &&
              !WorkspaceRegistry::requiresBinding(ViewKind::Inspector),
          "binding-required taxonomy stable");
    const QJsonObject saved = registry.toJson();
    WorkspaceRegistry restored;
    check(restored.fromJson(saved, &error) && error.isEmpty() && restored.toJson() == saved &&
              restored.endpoint(can1)->id == can1 && restored.view("uartDock")->binding == uartEndpoint,
          "strict JSON roundtrip preserves stable entities and binding");
    check(!saved.contains("armed") && !saved.contains("connected") &&
              !saved.value("devices").toArray().at(0).toObject().contains("connected"),
          "no runtime connected/arm state persisted");

    auto invalid = saved;
    invalid["version"] = 2;
    rejectUnchanged(restored, invalid, "unknown version rejected atomically");
    invalid = saved;
    invalid["version"] = 1.5;
    rejectUnchanged(restored, invalid, "fractional version rejected");
    invalid = saved;
    invalid["connected"] = true;
    rejectUnchanged(restored, invalid, "unknown root runtime field rejected");
    invalid = saved;
    invalid.remove("views");
    rejectUnchanged(restored, invalid, "missing views array rejected");
    invalid = saved;
    invalid["devices"] = true;
    rejectUnchanged(restored, invalid, "wrong field type rejected");
    rejectUnchanged(restored, changeArrayField(saved, "devices", 0, "id", "CAN0"), "invalid device identity");
    rejectUnchanged(restored, changeArrayField(saved, "devices", 1, "id", zlg), "duplicate device identity");
    rejectUnchanged(restored, changeArrayField(saved, "devices", 0, "canIndex", 0.25), "fractional physical index");
    rejectUnchanged(restored, changeArrayField(saved, "devices", 0, "kind", "mock"), "unknown device kind");
    rejectUnchanged(restored, changeArrayField(saved, "devices", 1, "port", "com7"), "noncanonical saved serial port");
    rejectUnchanged(restored, changeArrayField(saved, "devices", 1, "armed", true), "runtime field forbidden in device");
    rejectUnchanged(restored, changeArrayField(saved, "views", 0, "id", "consoleDock"), "duplicate imported view");
    rejectUnchanged(restored, changeArrayField(saved, "views", 0, "binding", "CAN0"), "raw imported alias rejected");
    rejectUnchanged(restored, changeArrayField(saved, "views", 0, "binding", uartEndpoint),
                    "imported incompatible endpoint rejected");
    rejectUnchanged(restored, changeArrayField(saved, "views", 0, "binding", zlg + "/can2"),
                    "imported dangling endpoint rejected");
    rejectUnchanged(restored, changeArrayField(saved, "views", 5, "binding", can1),
                    "global imported binding rejected");
    invalid = saved;
    auto da = invalid["devices"].toArray();
    auto duplicateSerial = da.at(1).toObject();
    duplicateSerial["id"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    da.append(duplicateSerial);
    invalid["devices"] = da;
    rejectUnchanged(restored, invalid, "duplicate canonical imported serial profile rejected");
    invalid = saved;
    QJsonArray tooMany;
    for (int i = 0; i <= WorkspaceRegistry::MaxDevices; ++i)
        tooMany.append(0);
    invalid["devices"] = tooMany;
    rejectUnchanged(restored, invalid, "device import caps before parsing elements");
    invalid = saved;
    invalid["views"] = tooMany;
    rejectUnchanged(restored, invalid, "view import caps before parsing elements");

    check(registry.removeDevice(zlg, &error) && !registry.device(zlg) && !registry.endpoint(can0) &&
              registry.view("traceDock")->binding.isEmpty() && registry.view("consoleDock")->binding.isEmpty() &&
              registry.view("logDock")->binding.isEmpty() && registry.view("txDock")->binding.isEmpty() &&
              registry.view("uartDock")->binding == uartEndpoint,
          "device removal clears only dependent bindings and keeps views");
    QString newZlg;
    check(registry.addDevice(DeviceKind::Zlg200U, "replacement", {}, 7, &newZlg, &error) && newZlg != zlg &&
              !registry.setBinding("traceDock", can0, &error) &&
              registry.view("traceDock")->binding.isEmpty(),
          "replacement device never silently reuses previous ID or binding");
    check(registry.setBinding("traceDock", newZlg + "/can0", &error),
          "explicit binding to replacement endpoint");
    check(registry.removeDevice(uart, &error) && registry.view("uartDock")->binding.isEmpty(),
          "serial removal unbinds dependent view");
    check(!registry.removeDevice(uart, &error) && !error.isEmpty(), "unknown device removal reported");
    check(registry.removeView("traceDock") && !registry.view("traceDock") && !registry.removeView("traceDock"),
          "view removal exact and persists no hidden binding");

    // v0.9.1 editing is a metadata transaction. Label-only/alias changes
    // preserve identity; a different physical source explicitly replaces it.
    WorkspaceRegistry edits;
    QString editCan, editSerial, otherSerial, planned, resultId;
    check(edits.addDevice(DeviceKind::Zlg200U, "CAN bench", {}, 2, &editCan, &error) &&
              edits.addDevice(DeviceKind::Serial, "UART bench", "COM11", 0, &editSerial, &error) &&
              edits.addDevice(DeviceKind::Serial, "Second UART", "COM12", 0, &otherSerial, &error) &&
              edits.addDevice(DeviceKind::EthernetPlanned, "Future Ethernet", {}, 0, &planned, &error),
          "edit fixture explicit independent device profiles");
    const QString oldCan0 = editCan + "/can0", oldCan1 = editCan + "/can1";
    const QString oldSerial = editSerial + "/uart";
    check(edits.addView(ViewKind::Trace, "editTrace", "Trace", &error) &&
              edits.addView(ViewKind::Log, "editLog", "Log", &error) &&
              edits.addView(ViewKind::Console, "editConsole", "Console", &error) &&
              edits.addView(ViewKind::Uart, "editUart", "UART", &error) &&
              edits.addView(ViewKind::Uart, "editUart2", "UART 2", &error) &&
              edits.setBinding("editTrace", oldCan0, &error) &&
              edits.setBinding("editLog", oldCan0, &error) &&
              edits.setBinding("editConsole", oldCan1, &error) &&
              edits.setBinding("editUart", oldSerial, &error) &&
              edits.setBinding("editUart2", otherSerial + "/uart", &error),
          "edit fixture overlapping bindings across both CAN and UART channels");
    check(edits.renameDevice(editCan, QStringLiteral(" 新名称 "), &error) &&
              edits.device(editCan)->label == QStringLiteral("新名称") &&
              edits.endpoint(oldCan0)->label.contains(QStringLiteral("新名称")) &&
              edits.view("editTrace")->binding == oldCan0 &&
              edits.view("editConsole")->binding == oldCan1,
          "device label rename updates derived labels but preserves stable endpoint bindings");
    check(edits.renameDevice(planned, "Ethernet concept", &error) && edits.device(planned)->label == "Ethernet concept" &&
              !edits.endpoint(planned + "/ethernet"),
          "planned Ethernet rename retains identity but never creates endpoint");
    check(edits.renameView("editTrace", QStringLiteral(" CAN 数据 "), &error) &&
              edits.view("editTrace")->title == QStringLiteral("CAN 数据") &&
              edits.view("editTrace")->id == "editTrace" && edits.view("editTrace")->binding == oldCan0,
          "view rename keeps stable ID and binding");
    auto editBefore = edits.toJson();
    check(!edits.renameDevice("missing", "Unknown", &error) && !error.isEmpty() &&
              edits.toJson() == editBefore,
          "missing device rename rejected atomically");
    check(!edits.renameDevice(editCan, "hidden\n", &error) && edits.toJson() == editBefore &&
              !edits.renameDevice(editCan, "  ", &error) && edits.toJson() == editBefore,
          "device rename rejects raw controls and empty labels without mutation");
    check(!edits.renameView("missing", "Valid", &error) && edits.toJson() == editBefore &&
              !edits.renameView("editTrace", "bad\n", &error) && edits.toJson() == editBefore &&
              !edits.renameView("editTrace", " ", &error) && edits.toJson() == editBefore &&
              !edits.renameView("editTrace", QString(129, QChar('x')), &error) &&
              edits.toJson() == editBefore,
          "view rename rejects unknown ID, controls, empty and oversized title atomically");
    check(edits.editDevice(editCan, "CAN label only", {}, 2, &error, &resultId) &&
              resultId == editCan && edits.view("editLog")->binding == oldCan0 &&
              edits.view("editConsole")->binding == oldCan1,
          "same CAN physical identity edit preserves bindings and UUID");
    check(edits.editDevice(editSerial, "UART label only", QString::fromLatin1("\\\\.\\com11"), 0,
                           &error, &resultId) &&
              resultId == editSerial && edits.device(editSerial)->port == "COM11" &&
              edits.view("editUart")->binding == oldSerial,
          "canonical Windows namespace alias no-op keeps serial identity and binding");
    editBefore = edits.toJson();
    resultId = "sentinel";
    check(!edits.editDevice(editSerial, "would rename", "com12", 0, &error, &resultId) &&
              !error.isEmpty() && resultId.isEmpty() && edits.toJson() == editBefore,
          "duplicate serial port edit rejected atomically, output cleared");
    check(!edits.editDevice(editCan, "would rename", {}, 32, &error, &resultId) &&
              edits.toJson() == editBefore && resultId.isEmpty() &&
              !edits.editDevice(editCan, "would rename", "COM11", 2, &error, &resultId) &&
              edits.toJson() == editBefore,
          "invalid CAN identity edit rejects index/port without partial label change");
    check(!edits.editDevice(editSerial, "would rename", "COM0", 0, &error, &resultId) &&
              edits.toJson() == editBefore &&
              !edits.editDevice(editSerial, "would rename", "COM13", 1, &error, &resultId) &&
              edits.toJson() == editBefore,
          "invalid serial identity edit rejects malformed port/foreign CAN index");
    check(!edits.editDevice(planned, "would rename", "COM9", 0, &error, &resultId) &&
              edits.toJson() == editBefore &&
              !edits.editDevice("missing", "Unknown", {}, 0, &error, &resultId) &&
              edits.toJson() == editBefore,
          "planned device port or unknown ID edit rejected atomically");
    check(edits.editDevice(editCan, "CAN moved", {}, 3, &error, &resultId) && resultId != editCan &&
              QUuid(resultId).toString(QUuid::WithoutBraces) == resultId &&
              !edits.device(editCan) && !edits.endpoint(oldCan0) && !edits.endpoint(oldCan1) &&
              edits.devices().at(0).id == resultId && edits.device(resultId)->canIndex == 3,
          "CAN index change replaces UUID in same slot and invalidates both old endpoints");
    const QString newCan = resultId;
    check(edits.view("editTrace")->binding.isEmpty() && edits.view("editLog")->binding.isEmpty() &&
              edits.view("editConsole")->binding.isEmpty() &&
              edits.view("editUart")->binding == oldSerial &&
              edits.view("editUart2")->binding == otherSerial + "/uart",
          "CAN physical edit clears all dependent bindings only");
    check(!edits.setBinding("editTrace", oldCan0, &error) &&
              edits.setBinding("editTrace", newCan + "/can0", &error),
          "stale CAN endpoint cannot reconnect; explicit new binding allowed");
    QString selectSerial = editSerial;
    check(edits.editDevice(selectSerial, "UART moved", "COM13", 0, &error, &selectSerial) &&
              !selectSerial.isEmpty() && selectSerial != editSerial &&
              edits.devices().at(1).id == selectSerial && !edits.device(editSerial) &&
              !edits.endpoint(oldSerial) && edits.endpoint(selectSerial + "/uart")->channel == "SERIAL:COM13",
          "serial identity edit supports in-place result ID and rotates endpoint namespace");
    check(edits.view("editUart")->binding.isEmpty() &&
              edits.view("editUart2")->binding == otherSerial + "/uart" &&
              edits.view("editTrace")->binding == newCan + "/can0" &&
              !edits.setBinding("editUart", oldSerial, &error),
          "serial physical edit clears dependent view, preserves unrelated bindings, rejects stale ID");
    const QString movedSerial = selectSerial;
    check(edits.setBinding("editUart", movedSerial + "/uart", &error) &&
              edits.editDevice(movedSerial, "UART returned", "COM11", 0, &error, &resultId) &&
              resultId != movedSerial && resultId != editSerial && !edits.endpoint(movedSerial + "/uart") &&
              !edits.endpoint(oldSerial) && edits.view("editUart")->binding.isEmpty(),
          "returning to former physical port still creates a fresh endpoint identity");
    WorkspaceRegistry editedRestored;
    check(editedRestored.fromJson(edits.toJson(), &error) && editedRestored.toJson() == edits.toJson() &&
              !editedRestored.endpoint(oldSerial) && !editedRestored.endpoint(oldCan0),
          "physical replacements roundtrip in unchanged strict schema without alias resurrection");
    rejectUnchanged(editedRestored, changeArrayField(edits.toJson(), "views", 0, "binding", oldCan0),
                    "stale old endpoint imported after physical replacement rejected atomically");

    WorkspaceRegistry caps;
    for (int i = 1; i <= WorkspaceRegistry::MaxSerialDevices; ++i)
        check(caps.addDevice(DeviceKind::Serial, "serial", QString("COM%1").arg(i), 0, nullptr, &error),
              "serial profile within cap");
    check(!caps.addDevice(DeviceKind::Serial, "ninth", "COM9", 0, nullptr, &error), "serial cap enforced");
    for (int i = caps.devices().size(); i < WorkspaceRegistry::MaxDevices; ++i)
        check(caps.addDevice(DeviceKind::EthernetPlanned, "planned", {}, 0, nullptr, &error), "device within cap");
    check(!caps.addDevice(DeviceKind::EthernetPlanned, "extra", {}, 0, nullptr, &error), "total device cap enforced");
    for (int i = 0; i < WorkspaceRegistry::MaxViews; ++i)
        check(caps.addView(ViewKind::Trace, QString("trace%1").arg(i), "Trace", &error), "view within cap");
    check(!caps.addView(ViewKind::Trace, "extra", "Trace", &error), "view cap enforced");
    const QString cappedOld = caps.devices().first().id;
    check(caps.editDevice(cappedOld, "serial label at capacity", "COM1", 0, &error, &resultId) &&
              resultId == cappedOld && caps.devices().size() == WorkspaceRegistry::MaxDevices,
          "same identity edit allowed at total and serial profile capacity");
    check(caps.editDevice(cappedOld, "serial replacement at capacity", "COM9", 0, &error, &resultId) &&
              resultId != cappedOld && caps.devices().size() == WorkspaceRegistry::MaxDevices,
          "physical replacement allowed at total and serial profile capacity");
    check(caps.renameView("trace0", "renamed at capacity", &error) &&
              caps.views().size() == WorkspaceRegistry::MaxViews,
          "view rename does not consume another profile slot");
    WorkspaceRegistry cappedRestored;
    check(cappedRestored.fromJson(caps.toJson(), &error) && cappedRestored.toJson() == caps.toJson(),
          "valid maximum-sized registry roundtrip");
    std::printf("workspace registry: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
