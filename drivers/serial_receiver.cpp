// SPDX-License-Identifier: MIT
#include "drivers/serial_receiver.h"
#include <QTimer>
#include <QThread>
#include <QFileInfo>
#include <QRegularExpression>

namespace rd::drivers {
namespace {
constexpr qint64 TxByteLimit = 64 * 1024;
constexpr int TxMessageLimit = 64;
constexpr int TxChunkLimit = 4096;
bool fail(QString *error, const QString &s) {
    if (error)
        *error = s;
    return false;
}
} // namespace
bool parseSerialPayload(const QString &input, bool hexMode, const QByteArray &suffix,
                        QByteArray *bytes, QString *error) {
    if (error)
        error->clear();
    if (!bytes)
        return fail(error, QStringLiteral("Missing payload output"));
    bytes->clear();
    if (!suffix.isEmpty() && suffix != "\n" && suffix != "\r\n")
        return fail(error, QStringLiteral("Invalid line ending"));
    if (input.size() > TxByteLimit * 3)
        return fail(error, QStringLiteral("Input exceeds serial TX limit"));
    QByteArray data;
    if (hexMode) {
        QByteArray compact;
        for (QChar ch : input) {
            if (ch.isSpace())
                continue;
            const ushort u = ch.unicode();
            if (!((u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F')))
                return fail(error, QStringLiteral("HEX requires only hex digits and separator whitespace"));
            compact.append(char(u));
        }
        if (compact.size() % 2)
            return fail(error, QStringLiteral("HEX requires an even number of digits"));
        data = QByteArray::fromHex(compact);
    } else {
        data = input.toUtf8();
    }
    data.append(suffix);
    if (data.isEmpty() || data.size() > TxByteLimit)
        return fail(error, QStringLiteral("Serial payload must contain 1–65536 bytes"));
    *bytes = std::move(data);
    return true;
}
SerialReceiver::SerialReceiver(QObject *parent) : QObject(parent) {
    connect(&port_, &QSerialPort::readyRead, this, &SerialReceiver::drain);
    connect(&port_, &QSerialPort::bytesWritten, this, &SerialReceiver::onBytesWritten);
    connect(&port_, &QSerialPort::errorOccurred, this, &SerialReceiver::onError);
}
SerialReceiver::~SerialReceiver() {
    close();
}
bool SerialReceiver::isOpen() const {
    return port_.isOpen();
}
QString SerialReceiver::portName() const {
    return port_.portName();
}
bool SerialReceiver::open(const SerialRxConfig &c, QString *error) {
    Q_ASSERT(QThread::currentThread() == thread());
    if (error)
        error->clear();
    if (port_.isOpen())
        return fail(error, QStringLiteral("Serial is already open; close it first"));
    const QString name = c.port.trimmed();
    if (name.isEmpty() || name.size() > 120 || name.contains(QChar::Null) || name.contains('\n') ||
        name.contains('\r'))
        return fail(error, QStringLiteral("Invalid explicit port name"));
    if (c.baud < 300 || c.baud > 4000000 || c.dataBits < 5 || c.dataBits > 8 ||
        (c.stopBits != 1 && c.stopBits != 2))
        return fail(error, QStringLiteral("Invalid baud, data bits or stop bits"));
    if (c.parity != 'N' && c.parity != 'E' && c.parity != 'O')
        return fail(error, QStringLiteral("Parity must be N/E/O"));
    ++epoch_;
    bytes_ = 0;
    txCapable_ = c.allowTx;
    txArmed_ = pumpScheduled_ = writing_ = false;
    txPending_.clear();
    inFlight_.clear();
    pendingBytes_ = 0;
    bytesWritten_ = cancelledBytes_ = uncertainBytes_ = 0;
    drainScheduled_ = false;
    opening_ = true;
    port_.setPortName(name);
    port_.clearError();
    port_.setReadBufferSize(64 * 1024);
    // No RTS/DTR setter is called. OS/driver opening itself may change lines.
    const bool configured =
        port_.setBaudRate(c.baud) && port_.setDataBits(static_cast<QSerialPort::DataBits>(c.dataBits)) &&
        port_.setParity(c.parity == 'N'   ? QSerialPort::NoParity
                        : c.parity == 'E' ? QSerialPort::EvenParity
                                          : QSerialPort::OddParity) &&
        port_.setStopBits(c.stopBits == 1 ? QSerialPort::OneStop : QSerialPort::TwoStop) &&
        port_.setFlowControl(QSerialPort::NoFlowControl);
    const bool ok = configured && port_.open(c.allowTx ? QIODevice::ReadWrite : QIODevice::ReadOnly);
    opening_ = false;
    if (!ok) {
        const QString reason = port_.errorString();
        if (port_.isOpen())
            port_.close();
        txCapable_ = false;
        return fail(error, reason);
    }
    emit stateChanged(true);
    emit txStateChanged();
    drain();
    return true;
}
void SerialReceiver::close() {
    if (closing_)
        return;
    ++epoch_;
    drainScheduled_ = pumpScheduled_ = false;
    if (!port_.isOpen())
        return;
    closing_ = true;
    stopTx();
    const auto unknown = inFlight_.size();
    uncertainBytes_ += quint64(unknown);
    inFlight_.clear();
    txCapable_ = false;
    port_.close();
    if (unknown)
        emit txNotice(QStringLiteral("%1 previously accepted TX bytes remained unconfirmed at close; delivery unknown, no retry")
                          .arg(unknown));
    emit txStateChanged();
    closing_ = false;
    emit stateChanged(false);
}
SerialTxStatus SerialReceiver::txStatus() const {
    return {txCapable_ && isOpen(), txArmed_ && isOpen(), pendingBytes_,
            inFlight_.size(), int(txPending_.size()), bytesWritten_,
            cancelledBytes_, uncertainBytes_};
}
bool SerialReceiver::armTx(QString *error) {
    Q_ASSERT(QThread::currentThread() == thread());
    if (error)
        error->clear();
    if (!port_.isOpen() || !txCapable_ || closing_)
        return fail(error, QStringLiteral("Port was not explicitly opened with TX capability"));
    if (!inFlight_.isEmpty() && !txArmed_)
        return fail(error, QStringLiteral("Previously submitted bytes await confirmation; wait or close"));
    if (!txArmed_) {
        txArmed_ = true;
        emit txStateChanged();
    }
    return true;
}
void SerialReceiver::stopTx() {
    Q_ASSERT(QThread::currentThread() == thread());
    const auto cancelled = pendingBytes_;
    const bool changed = txArmed_ || cancelled;
    txArmed_ = false;
    txPending_.clear();
    pendingBytes_ = 0;
    cancelledBytes_ += quint64(cancelled);
    // Qt/OS-accepted in-flight bytes are NOT cleared: some may already be on
    // the wire. Report only subsequent bytesWritten confirmations, never retry.
    if (changed)
        emit txStateChanged();
    if (cancelled || !inFlight_.isEmpty())
        emit txNotice(QStringLiteral("Stopped: %1 app-queued bytes cancelled; %2 submitted bytes may still complete")
                          .arg(cancelled).arg(inFlight_.size()));
}
bool SerialReceiver::enqueueTx(const QByteArray &data, QString *error) {
    Q_ASSERT(QThread::currentThread() == thread());
    if (error)
        error->clear();
    if (!isOpen() || !txCapable_ || !txArmed_ || closing_)
        return fail(error, QStringLiteral("Serial TX is not armed"));
    if (data.isEmpty() || data.size() > TxByteLimit ||
        txPending_.size() + (!inFlight_.isEmpty() ? 1 : 0) >= TxMessageLimit ||
        data.size() > TxByteLimit - pendingBytes_ - inFlight_.size())
        return fail(error, QStringLiteral("Serial TX queue limit (64 KiB / 64 messages)"));
    txPending_.enqueue(data);
    pendingBytes_ += data.size();
    emit txStateChanged();
    schedulePump();
    return true;
}
void SerialReceiver::schedulePump() {
    if (pumpScheduled_ || writing_ || !txArmed_ || !isOpen() || closing_ ||
        !inFlight_.isEmpty() || txPending_.isEmpty())
        return;
    pumpScheduled_ = true;
    const auto generation = epoch_;
    QTimer::singleShot(0, this, [this, generation] {
        if (epoch_ != generation)
            return;
        pumpScheduled_ = false;
        pump();
    });
}
void SerialReceiver::pump() {
    if (!txArmed_ || !isOpen() || closing_ || !inFlight_.isEmpty() || txPending_.isEmpty())
        return;
    const auto generation = epoch_;
    const QByteArray chunk = txPending_.head().left(TxChunkLimit);
    // Stage before calling Qt: even if an error or bytesWritten signal is
    // delivered synchronously, the staged bytes cannot be mistaken for
    // cancellable application bytes. Close reports unconfirmed staging.
    txPending_.head().remove(0, chunk.size());
    pendingBytes_ -= chunk.size();
    const bool sameMessageRemainder = !txPending_.head().isEmpty();
    if (!sameMessageRemainder)
        txPending_.dequeue();
    inFlight_ = chunk;
    writing_ = true;
    const qint64 accepted = port_.write(chunk);
    writing_ = false;
    if (generation != epoch_ || !isOpen())
        return;
    const auto synchronousConfirmed = chunk.size() - inFlight_.size();
    if (accepted <= 0 || accepted > chunk.size() || accepted < synchronousConfirmed) {
        const QString why = port_.errorString();
        close();
        emit fault(QStringLiteral("Serial TX write acceptance uncertain; closed, no retry: ") + why);
        return;
    }
    if (accepted < chunk.size()) {
        // Qt accepted only a prefix. Requeue exactly the unaccepted suffix
        // ahead of other application bytes, unless Stop disarmed during write.
        const auto remaining = chunk.mid(accepted);
        inFlight_.chop(remaining.size());
        if (txArmed_) {
            if (sameMessageRemainder && !txPending_.isEmpty())
                txPending_.head().prepend(remaining);
            else
                txPending_.prepend(remaining);
            pendingBytes_ += remaining.size();
        } else {
            cancelledBytes_ += quint64(remaining.size());
        }
    }
    emit txStateChanged();
    schedulePump();
}
void SerialReceiver::onBytesWritten(qint64 count) {
    if (!isOpen() || closing_ || count <= 0)
        return;
    if (count > inFlight_.size()) {
        close();
        emit fault(QStringLiteral("Unexpected serial write completion count; no retry"));
        return;
    }
    const QByteArray confirmed = inFlight_.left(count);
    inFlight_.remove(0, count);
    bytesWritten_ += quint64(count);
    emit txWritten(confirmed);
    emit txStateChanged();
    schedulePump();
}
void SerialReceiver::drain() {
    if (opening_ || !port_.isOpen())
        return;
    // Yield every 16 chunks (64 KiB) to keep the UI event loop responsive.
    const quint64 generation = epoch_;
    for (int n = 0; n < 16 && port_.isOpen() && generation == epoch_ && port_.bytesAvailable() > 0; ++n) {
        const auto chunk = port_.read(qMin<qint64>(4096, port_.bytesAvailable()));
        if (chunk.isEmpty())
            break;
        bytes_ += quint64(chunk.size());
        emit received(chunk);
    }
    if (port_.isOpen() && generation == epoch_ && port_.bytesAvailable() > 0 && !drainScheduled_) {
        drainScheduled_ = true;
        QTimer::singleShot(0, this, [this, generation] {
            if (generation != epoch_)
                return;
            drainScheduled_ = false;
            drain();
        });
    }
}
void SerialReceiver::onError(QSerialPort::SerialPortError code) {
    if (opening_ || closing_ || code == QSerialPort::NoError || !port_.isOpen())
        return;
    const QString msg = port_.errorString();
    // No hidden auto-reconnection; resource/read/driver errors close securely.
    close();
    emit fault(msg);
}
SerialRegistry::SerialRegistry(QObject *parent) : QObject(parent) {}
SerialRegistry::~SerialRegistry() {
    closeAll();
}
QString SerialRegistry::canonicalPort(const QString &input) {
    QString name = input.trimmed();
    if (name.isEmpty() || name.size() > 120 || name.contains(QChar::Null) || name.contains('\n') ||
        name.contains('\r'))
        return {};
#ifdef Q_OS_WIN
    if (name.startsWith(QString::fromLatin1("\\\\.\\")))
        name.remove(0, 4);
    const QRegularExpression re(QStringLiteral("^COM([1-9][0-9]{0,4})$"),
                                QRegularExpression::CaseInsensitiveOption);
    auto m = re.match(name);
    return m.hasMatch() ? QStringLiteral("COM") + m.captured(1) : QString();
#else
    if (!name.startsWith(QStringLiteral("/dev/")))
        return {};
    QFileInfo f(name);
    const QString canonical = f.canonicalFilePath();
    if (canonical.isEmpty() || !canonical.startsWith(QStringLiteral("/dev/")) || canonical.size() > 120 ||
        f.isDir() || f.isFile())
        return {};
    return canonical;
#endif
}
QString SerialRegistry::sourceForPort(const QString &port) {
    const auto name = canonicalPort(port);
    return name.isEmpty() ? QString() : QStringLiteral("SERIAL:") + name;
}
bool SerialRegistry::open(const SerialRxConfig &config, QString *error) {
    if (error)
        error->clear();
    const auto name = canonicalPort(config.port);
    const auto source = QStringLiteral("SERIAL:") + name;
    if (closingAll_ || name.isEmpty())
        return fail(error, QStringLiteral("Invalid explicit local serial port"));
    if (sessions_.contains(source))
        return fail(error, QStringLiteral("This physical serial port is already open"));
    if (sessions_.size() >= 8)
        return fail(error, QStringLiteral("Maximum of 8 simultaneous serial ports"));
    auto *rx = new SerialReceiver(this);
    sessions_.insert(source, {rx, ++nextGeneration_});
    connect(rx, &SerialReceiver::stateChanged, this, [this, source, rx](bool opened) {
        if (sessions_.value(source).rx != rx)
            return;
        if (opened) {
            emit stateChanged(source, true);
            return;
        }
        sessions_.remove(source);
        emit stateChanged(source, false);
        rx->deleteLater();
    });
    connect(rx, &SerialReceiver::received, this, [this, source, rx](const QByteArray &b) {
        if (sessions_.value(source).rx == rx)
            emit received(source, b);
    });
    connect(rx, &SerialReceiver::txWritten, this, [this, source, rx](const QByteArray &bytes) {
        if (sessions_.value(source).rx == rx)
            emit txWritten(source, bytes);
    });
    connect(rx, &SerialReceiver::txStateChanged, this, [this, source, rx] {
        if (sessions_.value(source).rx == rx)
            emit txStateChanged(source);
    });
    connect(rx, &SerialReceiver::txNotice, this, [this, source, rx](const QString &message) {
        if (sessions_.value(source).rx == rx)
            emit txNotice(source, message);
    });
    connect(rx, &SerialReceiver::fault, this,
            [this, source](const QString &msg) { emit fault(source, msg); });
    auto normalized = config;
    normalized.port = name;
    if (!rx->open(normalized, error)) {
        if (sessions_.value(source).rx == rx)
            sessions_.remove(source);
        rx->deleteLater();
        return false;
    }
    if (sessions_.value(source).rx != rx || !rx->isOpen())
        return fail(error, QStringLiteral("Serial session closed during registration"));
    return true;
}
void SerialRegistry::close(const QString &source) {
    if (auto *rx = sessions_.value(source).rx)
        rx->close();
}
void SerialRegistry::closeAll() {
    closingAll_ = true;
    const auto sources = activeSources();
    for (const auto &source : sources)
        close(source);
    closingAll_ = false;
}
QStringList SerialRegistry::activeSources() const {
    auto keys = sessions_.keys();
    keys.sort();
    return keys;
}
quint64 SerialRegistry::bytesReceived(const QString &source) const {
    auto *rx = sessions_.value(source).rx;
    return rx ? rx->bytesReceived() : 0;
}
quint64 SerialRegistry::generation(const QString &source) const {
    return sessions_.value(source).generation;
}
SerialTxStatus SerialRegistry::txStatus(const QString &source) const {
    auto *rx = sessions_.value(source).rx;
    return rx ? rx->txStatus() : SerialTxStatus{};
}
bool SerialRegistry::armTx(const QString &source, QString *error) {
    auto *rx = sessions_.value(source).rx;
    return rx ? rx->armTx(error) : fail(error, QStringLiteral("Unknown serial source"));
}
void SerialRegistry::stopTx(const QString &source) {
    if (auto *rx = sessions_.value(source).rx)
        rx->stopTx();
}
void SerialRegistry::stopAllTx() {
    for (const auto &source : activeSources())
        stopTx(source);
}
bool SerialRegistry::enqueueTx(const QString &source, const QByteArray &bytes, QString *error) {
    auto *rx = sessions_.value(source).rx;
    return rx ? rx->enqueueTx(bytes, error) : fail(error, QStringLiteral("Unknown serial source"));
}
} // namespace rd::drivers
