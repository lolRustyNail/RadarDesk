// SPDX-License-Identifier: MIT
#pragma once
#include "drivers/can_rx_backend.h"
#include <QByteArray>
#include <QString>
#include <QVector>
#include <memory>

namespace rd::drivers::zlg {
// Original semantic seam; no ZLG ABI structures or proprietary SDK content.
// Only the guarded Win64 implementation translates official vendor declarations.
struct ReceivedRecord {
    quint32 id = 0;
    bool extended = false, rtr = false, error = false, echo = false, unknown = false;
    bool brs = false, esi = false;
    unsigned length = 0;
    QByteArray bytes;
    quint64 timestampUs = 0;
};
struct ReceiveResult {
    quint64 returned = 0; // count before validating against requested capacity
    QVector<ReceivedRecord> records;
    qint64 captureSteadyNs = -1;
};
struct TransmitResult {
    quint64 returned = 0;
    qint64 captureSteadyNs = -1;
};
class Calls {
  public:
    virtual ~Calls() = default;
    virtual bool load(const QString &absolutePath, QString *description, QString *error) = 0;
    virtual bool openDevice(unsigned model, unsigned index, unsigned reserved, QString *error) = 0;
    virtual bool deviceInfo(unsigned *channels, QString *description, QString *error) = 0;
    virtual bool online(QString *error) = 0;
    virtual bool setProperty(const QByteArray &path, const QByteArray &value, QString *error) = 0;
    virtual bool mergeDisabled(const QByteArray &path, QString *error) = 0;
    virtual bool init(int index, unsigned type, unsigned mode, QString *error) = 0;
    virtual bool start(int index, QString *error) = 0;
    virtual bool available(int index, bool fd, quint64 *count, QString *error) = 0;
    virtual bool receive(int index, bool fd, int maxCount, int waitMs, ReceiveResult *result,
                         QString *error) = 0;
    virtual bool transmitOne(int index, const CanPacket &, TransmitResult *, QString *error) = 0;
    virtual bool reset(int index, QString *error) = 0;
    virtual bool closeDevice(QString *error) = 0;
};
std::unique_ptr<ICanRxBackend> makeRxPolicy(std::unique_ptr<Calls> calls);
#ifdef RADARDESK_HAVE_ZLG_RX
std::unique_ptr<Calls> makeWindowsCalls();
#endif
} // namespace rd::drivers::zlg
