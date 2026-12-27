// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QJsonArray>
#include <QRegularExpression>
#include <QString>
#include <QVector>

namespace rd {

struct HighlightRule {
    QString pattern;
    bool enabled = true;
    bool regex = false;
    bool caseSensitive = false;
    bool wholeWord = false;
    bool wholeLine = false;
    bool bold = false;
    QColor foregroundLight;
    QColor foregroundDark;
    QColor backgroundLight;
    QColor backgroundDark;
};
using HighlightRules = QVector<HighlightRule>;

struct HighlightSpan {
    int start = 0;
    int length = 0;
    int ruleIndex = -1;
};

struct HighlightMatch {
    QVector<HighlightSpan> spans;
    bool limited = false;
    // Highest-priority matching whole-line rule; -1 if no whole-line match.
    // Its payload spans still use first-rule-wins priority. Consumers may
    // style row metadata using this index, but never match that metadata.
    int wholeLineRule = -1;
};

class TerminalHighlightEngine {
public:
    static constexpr int MaxRules = 24;
    static constexpr int MaxPattern = 128;
    static constexpr int MaxSpans = 128;
    static constexpr int MaxSubject = 8192;

    static HighlightRules defaults();
    static QJsonArray toJson(const HighlightRules &);
    static bool fromJson(const QJsonArray &, HighlightRules *, QString *error = nullptr);

    // Atomic: invalid input leaves the last successful configuration intact.
    // Rules are ordered by priority, first wins each UTF-16 payload range.
    bool setRules(const HighlightRules &, QString *error = nullptr);
    const HighlightRules &rules() const { return rules_; }
    HighlightMatch match(const QString &) const;

private:
    HighlightRules rules_;
    QVector<QRegularExpression> expressions_;
};

} // namespace rd
