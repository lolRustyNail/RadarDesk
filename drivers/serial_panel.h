// SPDX-License-Identifier: MIT
#pragma once
#include <QWidget>
#include <QPointer>
#include <QSet>
#include <QHash>
#include "drivers/serial_receiver.h"
class QLineEdit;
class QSpinBox;
class QComboBox;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
namespace rd {
class EventHub;
namespace drivers {
class SerialPanel final : public QWidget {
    Q_OBJECT
  public:
    explicit SerialPanel(rd::EventHub *, QWidget *parent = nullptr);
    ~SerialPanel() override;
    void closePort();
    void closeSource(const QString &source);
    void stopAllSerialTx();
    bool anyTxArmed() const;
    bool hasPendingSerialTx() const;
    bool isOpen() const {
        return !registry_.activeSources().isEmpty();
    }
    QStringList activeSources() const {
        return registry_.activeSources();
    }
    QString sourceKey() const {
        return activeSources().value(0);
    }
  signals:
    void stateChanged();

  private:
    struct Row {
        quint64 bytes = 0, generation = 0;
        QString status, settings;
        SerialTxStatus tx;
    };
    QPointer<rd::EventHub> hub_;
    SerialRegistry registry_;
    QSet<QString> registered_;
    QHash<QString, Row> rows_;
    QLineEdit *port_;
    QSpinBox *baud_;
    QComboBox *bits_, *parity_, *stop_;
    QPushButton *open_, *close_, *closeAll_, *armTx_, *stopTx_, *sendTx_;
    QCheckBox *allowTx_;
    QLineEdit *txInput_;
    QComboBox *txFormat_, *txSuffix_;
    QLabel *txStatus_;
    QLabel *status_;
    QTableWidget *table_;
    QPlainTextEdit *preview_;
    QString lastMessage_;
    void openPort();
    void armSelectedTx();
    void sendSelectedTx();
    void refreshTxControls();
    void refresh();
    QString selectedSource() const;
};
} // namespace drivers
} // namespace rd
