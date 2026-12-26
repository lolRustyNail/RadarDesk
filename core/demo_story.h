// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"

namespace rd {
// Synthetic acceptance fixture only; offsetMs is a requested host timer
// offset, never a supplied event timestamp or device timestamp.
struct DemoStoryStep {
    QString role;
    int offsetMs = 0;
    RawEvent event;
};
struct DemoStoryResult {
    bool valid = false;
    QString error;
    int matched = 0;
    quint64 can0Seq = 0, can1Seq = 0, warnFinalSeq = 0, logFinalSeq = 0, consoleFinalSeq = 0;
    qint64 warnToCan0Ns = -1;
    bool near100to200ms = false;
    quint64 observedTxInStoryWindow = 0;
    QHash<QString, quint64> roleSeq;
};
class DemoStory {
  public:
    static QString makeToken();
    static QString dbcText();
    static QVector<DemoStoryStep> create(const QString &runToken);
    static DemoStoryResult verify(const QVector<RawEvent> &, const QString &runToken);
};
} // namespace rd
