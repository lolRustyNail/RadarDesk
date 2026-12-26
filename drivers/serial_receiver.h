// SPDX-License-Identifier: MIT
#pragma once
#include <QObject>
#include <QString>
#include <QByteArray>
#include <QSerialPort>
#include <QHash>
#include <QStringList>
#include <QQueue>

namespace rd::drivers {
struct SerialRxConfig {
    QString port;
    int baud = 115200;
    int dataBits = 8;
    QChar parity = QLatin1Char('N');
    int stopBits = 1;
    bool allowTx = false; // explicit open-mode opt-in; never arms TX by itself
};
struct SerialTxStatus {
    bool capable = false, armed = false;
    qint64 pendingBytes = 0, inFlightBytes = 0;
    int pendingMessages = 0;
    quint64 bytesWritten = 0, cancelledBytes = 0, uncertainBytes = 0;
};
// UTF-8 text or strict hex bytes; suffix must be empty/LF/CRLF.
bool parseSerialPayload(const QString &input, bool hexMode, const QByteArray &suffix,
                        QByteArray *bytes, QString *error = nullptr);
class SerialReceiver final : public QObject {
    Q_OBJECT
  public:
    explicit SerialReceiver(QObject *parent = nullptr);
    ~SerialReceiver() override;
    bool open(const SerialRxConfig &, QString *error = nullptr);
    void close();
    bool isOpen() const;
    QString portName() const;
    SerialTxStatus txStatus() const;
    bool armTx(QString *error = nullptr);
    void stopTx();
    bool enqueueTx(const QByteArray &bytes, QString *error = nullptr);
    quint64 bytesReceived() const {
        return bytes_;
    }
  signals:
    void received(const QByteArray &);
    // Qt's bytesWritten acknowledges a host-driver write; not wire delivery.
    void txWritten(const QByteArray &);
    void txStateChanged();
    void txNotice(const QString &);
    void stateChanged(bool open);
    void fault(const QString &);

  private:
    QSerialPort port_;
    quint64 bytes_ = 0;
    bool opening_ = false, drainScheduled_ = false;
    bool txCapable_ = false, txArmed_ = false, pumpScheduled_ = false, closing_ = false, writing_ = false;
    QQueue<QByteArray> txPending_;
    QByteArray inFlight_;
    qint64 pendingBytes_ = 0;
    quint64 bytesWritten_ = 0, cancelledBytes_ = 0, uncertainBytes_ = 0;
    quint64 epoch_ = 0;
    void drain();
    void schedulePump();
    void pump();
    void onBytesWritten(qint64 count);
    void onError(QSerialPort::SerialPortError);
};
// Owns at most eight explicitly opened ports; each defaults RX-only with independent TX opt-in/arm.
class SerialRegistry final : public QObject {
    Q_OBJECT
  public:
    explicit SerialRegistry(QObject *parent = nullptr);
    ~SerialRegistry() override;
    static QString canonicalPort(const QString &port);
    static QString sourceForPort(const QString &port);
    bool open(const SerialRxConfig &, QString *error = nullptr);
    void close(const QString &source);
    void closeAll();
    QStringList activeSources() const;
    quint64 bytesReceived(const QString &source) const;
    quint64 generation(const QString &source) const;
    SerialTxStatus txStatus(const QString &source) const;
    bool armTx(const QString &source, QString *error = nullptr);
    void stopTx(const QString &source);
    void stopAllTx();
    bool enqueueTx(const QString &source, const QByteArray &bytes, QString *error = nullptr);
  signals:
    void received(const QString &source, const QByteArray &);
    void txWritten(const QString &source, const QByteArray &);
    void txStateChanged(const QString &source);
    void txNotice(const QString &source, const QString &);
    void stateChanged(const QString &source, bool opened);
    void fault(const QString &source, const QString &error);

  private:
    struct Session {
        SerialReceiver *rx = nullptr;
        quint64 generation = 0;
    };
    QHash<QString, Session> sessions_;
    quint64 nextGeneration_ = 0;
    bool closingAll_ = false;
};
} // namespace rd::drivers
