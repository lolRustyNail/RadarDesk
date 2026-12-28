// SPDX-License-Identifier: MIT
#pragma once
#include <QWidget>
#include <QString>
#include <QVector>
#include "dbc/dbc.h"
#include "dbc/dbc_start_provenance.h"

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
    void setImportAllowed(bool allowed);
    void setDatabase(const QString &channel, const DbcDatabase *db, const QString &label = QString(),
                     const QString &problem = QString());
    void setChannel(const QString &channel);
    // Read-only recording-start metadata; never loads a path or changes mappings.
    void setReplayProvenance(bool replay, const DbcStartMappings &mappings = {});
  signals:
    void importRequested(const QString &channel);
    void watchRequested(const QString &channel, quint32 id, bool extended, const QString &signal);

  private:
    struct Mapping {
        DbcDatabase db;
        QString label, problem;
        bool mapped = false;
    };
    Mapping mappings_[2];
    int currentChannel() const;
    const DbcMessage *selectedMessage() const;
    const DbcSignal *selectedSignal() const;
    void refreshMessages();
    void refreshProvenance();
    void refreshSignals();
    void refreshDetails();
    void requestWatch();
    void setFullFields(bool full);
    QComboBox *channel_, *stateFilter_;
    QLineEdit *messageSearch_, *signalSearch_;
    QLabel *mappingInfo_, *messageInfo_, *signalInfo_, *details_, *provenanceInfo_;
    bool replayProvenance_ = false;
    DbcStartMappings startMappings_{};
    QPushButton *watch_, *import_;
    QToolButton *columns_;
    QLabel *contextTitle_;
    bool fullFields_ = false;
    QTableView *messages_, *signals_;
    DictionaryModel *messageModel_, *signalModel_;
    QSortFilterProxyModel *messageProxy_, *signalProxy_;
    QVector<int> visibleMessages_, visibleSignals_;
};
} // namespace rd
