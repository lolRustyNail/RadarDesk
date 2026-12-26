// SPDX-License-Identifier: MIT
#include "drivers/zlg_rx_policy.h"
#include <limits>

namespace rd::drivers::zlg {
namespace {
constexpr unsigned Model200U = 41; // official ZCAN_USBCANFD_200U, checked in Win64 implementation
constexpr unsigned CanFdType = 1, ListenOnly = 1, ActiveNormal = 0;
constexpr int BatchMax = 256, SliceMax = 32, VisitMax = 16;
QByteArray property(int index, const char *key) {
    return QByteArray::number(index) + '/' + key;
}
void assign(QString *out, const QString &text) {
    if (out)
        *out = text;
}
class Policy final : public ICanRxBackend {
  public:
    explicit Policy(std::unique_ptr<Calls> calls) : calls_(std::move(calls)) {}
    ~Policy() override {
        close(nullptr);
    }
    bool open(const CanRxConfig &config, CanRxOpenInfo *info, QString *error) override {
        assign(error, {});
        if (info)
            *info = {};
        if (!releaseError_.isEmpty()) {
            assign(error,
                   QStringLiteral("Previous vendor release failed; adapter quarantined: ") + releaseError_);
            return false;
        }
        if (opened_) {
            assign(error, QStringLiteral("Device already open"));
            return false;
        }
        if (!validateCanRxConfig(config, error))
            return false;
        authorized_ = false;
        mode_ = config.mode;
        QString e, sdk, device;
        if (!calls_->load(config.sdkLibraryPath, &sdk, &e))
            return failOpen(e, error);
        if (!calls_->openDevice(Model200U, config.deviceIndex, 0, &e))
            return failOpen(e, error);
        opened_ = true;
        unsigned channels = 0;
        if (!calls_->deviceInfo(&channels, &device, &e))
            return failOpen(e, error);
        if (channels != 2)
            return failOpen(QStringLiteral("Unexpected channel count for USBCANFD-200U"), error);
        if (!calls_->online(&e))
            return failOpen(e, error);
        for (const auto &ch : config.channels) {
            const int i = ch.index;
            if (!calls_->setProperty(property(i, "canfd_standard"), ch.nonIso ? "1" : "0", &e) ||
                !calls_->setProperty(property(i, "canfd_abit_baud_rate"),
                                     QByteArray::number(ch.arbitrationBps), &e) ||
                !calls_->setProperty(property(i, "canfd_dbit_baud_rate"), QByteArray::number(ch.dataBps), &e))
                return failOpen(e, error);
            if (!calls_->init(i, CanFdType, mode_ == CanBusMode::ListenOnly ? ListenOnly : ActiveNormal, &e))
                return failOpen(e, error);
            initialized_.append(i);
            if (ch.termination != RxTermination::Preserve &&
                !calls_->setProperty(property(i, "initenal_resistance"),
                                     ch.termination == RxTermination::Enable ? "1" : "0", &e))
                return failOpen(e, error);
        }
        // Official device-wide property, once, after valid initialization and before any StartCAN.
        // If setting/query is unsupported, separate receive API is not safely established.
        const int first = initialized_.first();
        if (!calls_->setProperty(property(first, "set_device_recv_merge"), "0", &e) ||
            !calls_->mergeDisabled(property(first, "get_device_recv_merge/1"), &e))
            return failOpen(e, error);
        for (int i : initialized_) {
            if (!calls_->start(i, &e))
                return failOpen(e, error);
            slots_.append({i, false});
            slots_.append({i, true});
        }
        cursor_ = 0;
        if (info) {
            info->sdkDescription = sdk;
            info->deviceDescription = device;
        }
        return true;
    }
    CanRxReadBatch readBatch(int maxEvents) override {
        CanRxReadBatch result;
        if (!opened_ || slots_.isEmpty() || maxEvents <= 0)
            return result;
        QString e;
        if (!calls_->online(&e))
            return fatal(std::move(result), e);
        int budget = qMin(maxEvents, BatchMax), empty = 0, visits = 0;
        // Round-robin across channel × format, bounded total records including invalid/unsupported.
        while (budget > 0 && empty < slots_.size() && visits++ < VisitMax) {
            const Slot slot = slots_.at(cursor_);
            cursor_ = (cursor_ + 1) % slots_.size();
            quint64 available = 0;
            if (!calls_->available(slot.index, slot.fd, &available, &e))
                return fatal(std::move(result), e);
            if (available >= std::numeric_limits<quint32>::max()) {
                ++result.invalidFrames;
                return fatal(std::move(result), QStringLiteral("Invalid receive count (UINT_MAX)"));
            }
            if (!available) {
                ++empty;
                continue;
            }
            const int request = int(qMin<quint64>(available, quint64(qMin(budget, SliceMax))));
            ReceiveResult received;
            if (!calls_->receive(slot.index, slot.fd, request, 0, &received, &e)) {
                ++result.invalidFrames;
                return fatal(std::move(result), e);
            }
            if (received.returned > quint64(request) ||
                received.returned != quint64(received.records.size()) ||
                (received.returned > 0 && received.captureSteadyNs < 0)) {
                ++result.invalidFrames;
                return fatal(std::move(result), QStringLiteral("Invalid SDK receive result"));
            }
            if (!received.returned) {
                ++empty;
                continue;
            } // buffer drained between count and read
            empty = 0;
            budget -= int(received.returned);
            for (const auto &raw : received.records) {
                if (raw.rtr || raw.error || raw.echo || raw.unknown) {
                    ++result.unsupportedFrames;
                    continue;
                }
                if (raw.length > 64 || raw.bytes.size() != qsizetype(raw.length) ||
                    raw.timestampUs > quint64(std::numeric_limits<qint64>::max() / 1000) ||
                    (!slot.fd && (raw.brs || raw.esi))) {
                    ++result.invalidFrames;
                    continue;
                }
                CanPacket packet;
                packet.id = raw.id;
                packet.extended = raw.extended;
                packet.fd = slot.fd;
                packet.brs = raw.brs;
                packet.esi = raw.esi;
                packet.data = raw.bytes;
                QString reason;
                if (!validateCan(packet, &reason)) {
                    ++result.invalidFrames;
                    continue;
                }
                CanRxFrame mapped;
                mapped.channel = slot.index;
                mapped.packet = std::move(packet);
                mapped.deviceTimestampNs = qint64(raw.timestampUs * 1000);
                mapped.captureSteadyNs = received.captureSteadyNs;
                result.frames.append(std::move(mapped));
            }
        }
        if (!calls_->online(&e))
            return fatal(std::move(result), e);
        return result;
    }
    bool setTransmitAuthorized(bool authorized, QString *error) override {
        assign(error, {});
        authorized_ = false;
        if (!authorized)
            return true;
        if (mode_ != CanBusMode::ActiveBench || !opened_ || slots_.isEmpty() || !releaseError_.isEmpty()) {
            assign(error, QStringLiteral("Transmit requires an open, healthy ActiveBench session"));
            return false;
        }
        QString e;
        if (!calls_->online(&e)) {
            const auto failure = fatal({}, e);
            assign(error, failure.error);
            return false;
        }
        authorized_ = true;
        return true;
    }
    CanTxResult transmit(int channel, const CanPacket &packet) override {
        if (!authorized_ || mode_ != CanBusMode::ActiveBench || !opened_ || slots_.isEmpty())
            return {false, false, QStringLiteral("Transmit is not authorized for this ActiveBench session"),
                    -1};
        if (!initialized_.contains(channel))
            return {false, false, QStringLiteral("Physical channel is not open"), -1};
        QString e;
        if (packet.esi)
            return {false, false, QStringLiteral("ESI is receive-only metadata"), -1};
        if (!validateCan(packet, &e))
            return {false, false, e, -1};
        auto failTx = [this](const QString &why) {
            const auto f = fatal({}, why);
            return CanTxResult{false, true, f.error, -1};
        };
        if (!calls_->online(&e))
            return failTx(e);
        TransmitResult outcome;
        // Exactly one vendor request. A result other than one is not retried;
        // stop and release session instead, avoiding ambiguous duplicate requests.
        if (!calls_->transmitOne(channel, packet, &outcome, &e))
            return failTx(e);
        if (outcome.returned != 1 || outcome.captureSteadyNs < 0)
            return failTx(QStringLiteral("SDK accepted-count not exactly one or invalid host timestamp; no "
                                         "retry (actual count %1)")
                              .arg(outcome.returned));
        return {true, false, {}, outcome.captureSteadyNs};
    }
    bool close(QString *error) override {
        assign(error, {});
        QStringList errors;
        QString e;
        // Invalidate before calls; do not retry/reconnect after a failure.
        authorized_ = false;
        mode_ = CanBusMode::ListenOnly;
        slots_.clear();
        cursor_ = 0;
        while (!initialized_.isEmpty()) {
            const int i = initialized_.takeLast();
            if (!calls_->reset(i, &e))
                errors.append(e.isEmpty() ? QStringLiteral("Reset channel failed") : e);
        }
        if (opened_) {
            opened_ = false;
            if (!calls_->closeDevice(&e))
                errors.append(e.isEmpty() ? QStringLiteral("Close device failed") : e);
        }
        if (!errors.isEmpty()) {
            if (!releaseError_.isEmpty())
                releaseError_ += QStringLiteral("; ");
            releaseError_ += errors.join(QStringLiteral("; "));
        }
        // Preserve uncertainty across idempotent close calls, particularly when
        // the first release happened inside a fatal read before controller stop.
        assign(error, releaseError_);
        return releaseError_.isEmpty();
    }

  private:
    struct Slot {
        int index;
        bool fd;
    };
    bool failOpen(const QString &reason, QString *error) {
        QString cleanup;
        close(&cleanup);
        assign(error, message(reason, cleanup));
        return false;
    }
    CanRxReadBatch fatal(CanRxReadBatch result, const QString &reason) {
        QString cleanup;
        close(&cleanup);
        result.fatal = true;
        result.error = message(reason, cleanup);
        return result;
    }
    static QString message(QString reason, const QString &cleanup) {
        if (reason.isEmpty())
            reason = QStringLiteral("ZLG operation failed");
        if (!cleanup.isEmpty())
            reason += QStringLiteral("; cleanup: ") + cleanup;
        return reason;
    }
    std::unique_ptr<Calls> calls_;
    QVector<int> initialized_;
    QVector<Slot> slots_;
    int cursor_ = 0;
    bool opened_ = false, authorized_ = false;
    CanBusMode mode_ = CanBusMode::ListenOnly;
    QString releaseError_;
};
} // namespace
std::unique_ptr<ICanRxBackend> makeRxPolicy(std::unique_ptr<Calls> calls) {
    return calls ? std::make_unique<Policy>(std::move(calls)) : nullptr;
}
} // namespace rd::drivers::zlg
