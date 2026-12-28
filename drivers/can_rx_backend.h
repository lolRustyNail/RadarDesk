// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"
#include <QString>
#include <QVector>
#include <memory>

namespace rd::drivers {
// Original RadarDesk boundary: listen-only defaults, explicit ActiveBench mode.
// No vendor structs or SDK binaries in this interface.
enum class CanBusMode { ListenOnly = 0, ActiveBench = 1 };
enum class RxTermination { Preserve = 0, Disable = 1, Enable = 2 };
struct CanRxChannelConfig {
    int index = 0; // physical 200U channel, maps only to CAN0 or CAN1
    quint32 arbitrationBps = 500000;
    quint32 dataBps = 2000000;
    bool nonIso = false;
    RxTermination termination = RxTermination::Preserve;
};
struct CanRxConfig {
    QString sdkLibraryPath; // explicitly chosen official zlgcan.dll
    unsigned deviceIndex = 0;
    QVector<CanRxChannelConfig> channels;
    CanBusMode mode = CanBusMode::ListenOnly;
};
struct CanRxFrame {
    int channel = 0;
    CanPacket packet;
    qint64 deviceTimestampNs = -1; // vendor device-start clock, not synchronized
    qint64 captureSteadyNs = -1;   // actual steady_clock::time_since_epoch at receive return
};
struct CanRxReadBatch {
    QVector<CanRxFrame> frames;
    quint64 unsupportedFrames = 0; // RTR/error/echo/unknown record; never fabricated
    quint64 invalidFrames = 0;     // bad ID, impossible length/overflow, invalid return
    QString error;
    bool fatal = false; // terminal fault, controller stops explicitly, no reconnect
};
struct CanRxOpenInfo {
    QString sdkDescription;
    QString deviceDescription;
};
struct CanTxResult {
    bool accepted = false; // SDK accepted one request; not bus ACK/completion
    bool fatal = false;
    QString error;
    qint64 captureSteadyNs = -1; // host steady clock at return, not wire time
};
class ICanRxBackend {
  public:
    virtual ~ICanRxBackend() = default;
    virtual bool open(const CanRxConfig &, CanRxOpenInfo *, QString *error) = 0;
    virtual CanRxReadBatch readBatch(int maxEvents) = 0; // bounded, nonblocking SDK reads
    // Worker thread only, same ownership as open/read/close. ActiveBench alone is not authorization.
    virtual bool setTransmitAuthorized(bool authorized, QString *error = nullptr) {
        if (error)
            *error = authorized ? QStringLiteral("Backend does not support active transmit") : QString{};
        return !authorized;
    }
    virtual CanTxResult transmit(int, const CanPacket &) {
        return {false, false, QStringLiteral("Backend does not support active transmit"), -1};
    }
    virtual bool close(QString *error) = 0; // reset opened channels then release device; idempotent
};
// Strict original config validation, file-only SDK probe, and factory.
bool validateCanRxConfig(const CanRxConfig &, QString *error = nullptr);
bool inspectZlgSdk(const QString &path, QString *detail, QString *error);
bool inspectZlgDeployment(const QString &path, QString *detail, QString *error); // app-local exact tree
QString bundledZlgLibraryPath(); // fixed application directory; never PATH or current directory
bool prepareZlgWorkingDirectory(); // process startup only, before opening any devices
bool inspectZlgWorkingDirectory(QString *error = nullptr); // no side effect; repeat before consent
bool inspectZlgSystemRuntime(QString *error = nullptr); // read-only VC120 System32 file check
bool zlgBackendBuilt();
QString zlgBackendBuildStatus();
std::unique_ptr<ICanRxBackend> createZlgRxBackend();
} // namespace rd::drivers
