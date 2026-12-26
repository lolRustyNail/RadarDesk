// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"
#include <QString>
#include <QVector>

namespace rd::drivers {
// Integration design boundary: the current binary is MOCK-only.
// No concrete ZLG physical CAN adapter is linked in v0.2; optional SerialPort RX is separate. Driver workers
// own channel handles and publish original bytes/events into an event hub.
struct CanChannelConfig {
    QString deviceKey;
    QString channelKey;
    quint32 arbitrationBps = 0; // 0 means not configured; never infer it.
    quint32 dataBps = 0;
    bool fd = true;
    bool listenOnly = true; // Must be verified against vendor capability, incl. ACK semantics.
};
struct CanReadBatch {
    QVector<RawEvent> events;
    quint64 deviceReportedLoss = 0;
    QString error;
};
struct WriteStatus {
    bool accepted = false; // SDK accepted a request, not a remote acknowledgement.
    QString error;
};
class ICanAdapter {
  public:
    virtual ~ICanAdapter() = default;
    virtual bool open(const CanChannelConfig &, QString *error) = 0;
    virtual void close() = 0;
    virtual CanReadBatch receiveBatch(int maxEvents) = 0;
    virtual WriteStatus send(const CanPacket &) = 0;
};
struct SerialConfig {
    QString deviceKey;
    int baudRate = 0;
    int dataBits = 8;
    QString parity = "N";
    int stopBits = 1;
};
class ISerialAdapter {
  public:
    virtual ~ISerialAdapter() = default;
    virtual bool open(const SerialConfig &, QString *error) = 0;
    virtual void close() = 0;
    virtual QByteArray readBatch(int maxBytes, QString *error) = 0;
};
// Before implementing a vendor adapter: confirm SDK package/version/license,
// actual device enum, ABI, timestamp epoch/unit, silent mode and driver bitness.
} // namespace rd::drivers
