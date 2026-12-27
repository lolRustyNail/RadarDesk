// SPDX-License-Identifier: MIT
#pragma once
#include <QWidget>
#include <QString>
#include <QVector>
#include <QByteArray>
#include <QJsonObject>
#include <QColor>
#include <deque>

class QComboBox;
class QCheckBox;
class QLabel;
class QTableWidget;
class QTimer;
class QPushButton;
class QShowEvent;
class QResizeEvent;

namespace rd {
struct ScopeSample {
    QString channel;
    quint32 id = 0;
    bool extended = false;
    QString signal, unit;
    quint64 seq = 0;
    qint64 monoNs = 0;
    double value = 0;
    qint64 raw = 0;
    bool rawKnown = false, valid = true;
    QString enumLabel;
    quint64 epoch = 0;
    QString gapReason;
    QString sourceKey;
    quint64 sourceSeq = 0;
    bool tx = false;
    // Optional stable DBC definition identity (hash/revision + channel mapping).
    QString definitionKey;
};
class ScopeCanvas;
class SignalScope final : public QWidget {
    Q_OBJECT
  public:
    explicit SignalScope(QWidget *parent = nullptr);
    void refreshTheme();
    // Descriptors identify series; ingestion supplies immutable event values.
    // Key: channel, CAN ID, standard/extended flag and signal name.
    void setSeries(const QVector<ScopeSample> &descriptors);
    void ingest(const QVector<ScopeSample> &samples);
    void clear();
    void setFollow(bool follow);
    bool following() const;
    void setWindowSeconds(int seconds);
    int windowSeconds() const;
    // 0: independent normalized overlay (visual comparison); 1: physical
    // engineering values in separate, independently scaled tracks.
    void setScaleMode(int mode);
    int scaleMode() const;
    // Cross-view cursor only. This never emits either selection signal.
    // Equality requires both original event sequence and host monotonic time.
    void syncExternalEvent(quint64 seq, qint64 monoNs);
    int retainedSampleCount() const;
    qsizetype retainedBytes() const;
    quint64 droppedCount() const {
        return dropped_;
    }
    int seriesCount() const;
    bool exportCsv(const QString &path, QString *error = nullptr) const;
    QJsonObject config() const;
    void applyConfig(const QJsonObject &);
    // Select the nearest real event to host arrival ns in optional series.
    // Emits eventSelected and returns sequence, 0 if no event.
    quint64 selectNearest(qint64 monoNs, const QString &channel = {}, const QString &signal = {});
  signals:
    void eventSelected(quint64 seq);
    void sampleSelected(quint64 seq, qint64 monoNs);

  protected:
    bool eventFilter(QObject *object, QEvent *event) override;
    void showEvent(QShowEvent *) override;
    void resizeEvent(QResizeEvent *) override;

  private:
    struct Series {
        ScopeSample desc;
        QColor color;
        std::deque<ScopeSample> samples;
        bool visible = true, pendingGap = false;
        QString pendingReason;
    };
    friend class ScopeCanvas;
    QVector<Series> series_;
    ScopeCanvas *canvas_ = nullptr;
    QComboBox *windowBox_ = nullptr;
    QComboBox *scaleBox_ = nullptr;
    QCheckBox *followBox_ = nullptr;
    QLabel *summary_ = nullptr;
    QLabel *heading_ = nullptr;
    QPushButton *exportButton_ = nullptr;
    QLabel *cursorSummary_ = nullptr;
    QTableWidget *legend_ = nullptr;
    QTimer *refreshTimer_ = nullptr;
    qint64 latestNs_ = 0, originNs_ = 0, pinnedEnd_ = 0;
    bool timeInitialized_ = false;
    int durationSeconds_ = 10, scaleMode_ = 1;
    bool hasCursor_ = false, cursorExternal_ = false;
    qint64 cursorNs_ = 0;
    quint64 cursorSeq_ = 0, dropped_ = 0;
    qsizetype bytes_ = 0;
    int count_ = 0;
    bool rebuildingLegend_ = false;
    bool compactLegend_ = false, shortPane_ = false, sizingLegend_ = false;
    QByteArray wideHeaderState_;
    void updatePaneLayout();
    void sizeLegend();
    void activateLegendObservation(int row);
    static QString key(const ScopeSample &);
    static qsizetype sampleCost(const ScopeSample &);
    void dropFront(Series &);
    void trim();
    void updateUi(bool rebuild = false);
    void buildLegend();
    void updateLegend();
    void setCursor(const ScopeSample &);
    void revealCursor();
    void updateCursorSummary();
    void updateCanvasGeometry();
    const ScopeSample *exactSample(const Series &) const;
    qint64 endNs() const;
    qint64 startNs() const;
    QVector<int> visibleIndices() const;
    const ScopeSample *nearest(const Series &, qint64 ns, bool displayedOnly) const;
};
} // namespace rd
