// SPDX-License-Identifier: MIT
#pragma once
#include <QWidget>
#include <QString>
#include <QVector>
#include "dbc/dbc.h"

class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;
class QTableView;
class QToolButton;
class QSortFilterProxyModel;

namespace rd {
class DictionaryModel;
class DbcBrowser : public QWidget {
    Q_OBJECT
  public:
    explicit DbcBrowser(QWidget *parent = nullptr);
    void refreshTheme();
    void setDatabase(const QString &channel, const DbcDatabase *db, const QString &label = QString());
    void setChannel(const QString &channel);
  signals:
    void watchRequested(const QString &channel, quint32 id, bool extended, const QString &signal);

  private:
    struct Mapping {
        DbcDatabase db;
        QString label;
        bool mapped = false;
    };
    Mapping mappings_[2];
    int currentChannel() const;
    const DbcMessage *selectedMessage() const;
    const DbcSignal *selectedSignal() const;
    void refreshMessages();
    void refreshSignals();
    void refreshDetails();
    void requestWatch();
    void setFullFields(bool full);
    QComboBox *channel_, *stateFilter_;
    QLineEdit *messageSearch_, *signalSearch_;
    QLabel *mappingInfo_, *messageInfo_, *signalInfo_, *details_;
    QPushButton *watch_;
    QToolButton *columns_;
    QLabel *contextTitle_;
    bool fullFields_ = false;
    QTableView *messages_, *signals_;
    DictionaryModel *messageModel_, *signalModel_;
    QSortFilterProxyModel *messageProxy_, *signalProxy_;
    QVector<int> visibleMessages_, visibleSignals_;
};
} // namespace rd
