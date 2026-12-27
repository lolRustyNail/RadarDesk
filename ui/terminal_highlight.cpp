// SPDX-License-Identifier: MIT
#include "ui/terminal_highlight.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QChar>

namespace rd {
namespace {

// Fixed work limits per payload. Qt/PCRE2 also has an in-pattern match and
// recursion-depth limit. This is intentionally a bounded regex subset, not
// a promise to support arbitrary PCRE programs in a live terminal renderer.
constexpr int MaxCallsPerLine = 512;
constexpr int MaxCallsPerRule = 128;
const QString matchLimits = QStringLiteral("(*LIMIT_MATCH=10000)(*LIMIT_DEPTH=128)");

bool fail(QString *error, const QString &message) {
    if (error) *error = message;
    return false;
}
QString ruleError(int index, const QString &message) {
    return QStringLiteral("Rule %1: %2").arg(index + 1).arg(message);
}

bool validUtf16(const QString &s) {
    for (qsizetype i = 0; i < s.size(); ++i) {
        const auto c = s.at(i);
        if (c.isHighSurrogate()) {
            if (i + 1 >= s.size() || !s.at(i + 1).isLowSurrogate()) return false;
            ++i;
        } else if (c.isLowSurrogate()) {
            return false;
        }
    }
    return true;
}

// Preserve payload offsets even for a malformed UTF-16 QString. External
// logs normally arrive decoded from UTF-8; in the rare malformed case the
// replacement occupies exactly one code unit and the result says limited.
bool repairUtf16(QString &s) {
    bool changed = false;
    for (qsizetype i = 0; i < s.size(); ++i) {
        const auto c = s.at(i);
        if (c.isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate()) {
            ++i;
            continue;
        }
        if (c.isHighSurrogate() || c.isLowSurrogate()) {
            s[i] = QChar(0xfffd);
            changed = true;
        }
    }
    return changed;
}

qsizetype nextScalar(const QString &s, qsizetype offset) {
    if (offset >= s.size()) return s.size() + 1;
    return offset + (s.at(offset).isHighSurrogate() && offset + 1 < s.size() &&
                             s.at(offset + 1).isLowSurrogate() ? 2 : 1);
}

bool splitsScalar(const QString &s, qsizetype offset) {
    return offset > 0 && offset < s.size() && s.at(offset).isLowSurrogate() &&
           s.at(offset - 1).isHighSurrogate();
}

bool allowRegex(const QString &pattern, QString *error) {
    for (qsizetype i = 0; i < pattern.size(); ++i) {
        const auto c = pattern.at(i);
        if (c == QLatin1Char('\\')) {
            if (i + 1 >= pattern.size()) break; // compiler diagnoses trailing escape
            const auto e = pattern.at(++i);
            // No code-unit matching, match-start reset or numeric/named
            // references/subroutines. Literal search handles quoted text.
            if (e == QLatin1Char('C') || e == QLatin1Char('K') ||
                e == QLatin1Char('g') || e == QLatin1Char('k') ||
                e == QLatin1Char('Q') || e == QLatin1Char('E') ||
                (e >= QLatin1Char('1') && e <= QLatin1Char('9'))) {
                return fail(error, QStringLiteral("Unsupported regex escape (backreference, quoting, subroutine or code-unit operation)."));
            }
            continue;
        }
        // Conservative raw syntax checks even inside comments/classes prevent
        // lexical quoting from hiding a recursive construct.
        if (c != QLatin1Char('(') || i + 1 >= pattern.size()) continue;
        if (pattern.at(i + 1) == QLatin1Char('*'))
            return fail(error, QStringLiteral("PCRE control verbs are not supported."));
        if (pattern.at(i + 1) != QLatin1Char('?') || i + 2 >= pattern.size()) continue;
        const auto token = pattern.at(i + 2);
        const bool numbered = token >= QLatin1Char('0') && token <= QLatin1Char('9');
        const bool relative = (token == QLatin1Char('+') || token == QLatin1Char('-')) &&
            i + 3 < pattern.size() && pattern.at(i + 3) >= QLatin1Char('0') &&
            pattern.at(i + 3) <= QLatin1Char('9');
        const bool namedReference = token == QLatin1Char('P') && i + 3 < pattern.size() &&
            (pattern.at(i + 3) == QLatin1Char('>') || pattern.at(i + 3) == QLatin1Char('='));
        if (numbered || relative || namedReference || token == QLatin1Char('R') ||
            token == QLatin1Char('&') || token == QLatin1Char('(') || token == QLatin1Char('C'))
            return fail(error, QStringLiteral("Regex recursion, subroutines, conditional groups and callouts are not supported."));
    }
    // Conservative prevention even in regex comments/quoted constructs:
    // custom control verbs must never compete with the engine-owned limits.
    if (pattern.contains(QStringLiteral("(*")))
        return fail(error, QStringLiteral("PCRE control verbs are not supported."));
    return true;
}

QString colorText(const QColor &color) {
    if (!color.isValid()) return {};
    return color.name(color.alpha() == 255 ? QColor::HexRgb : QColor::HexArgb);
}
bool parseColor(const QJsonValue &value, QColor *out) {
    if (!value.isString() || !out) return false;
    const auto s = value.toString();
    if (s.isEmpty()) { *out = QColor(); return true; }
    if ((s.size() != 7 && s.size() != 9) || s.at(0) != QLatin1Char('#')) return false;
    for (qsizetype i = 1; i < s.size(); ++i) {
        const auto c = s.at(i);
        if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
              (c >= QLatin1Char('a') && c <= QLatin1Char('f')) ||
              (c >= QLatin1Char('A') && c <= QLatin1Char('F')))) return false;
    }
    const QColor color(s);
    if (!color.isValid()) return false;
    *out = color;
    return true;
}

HighlightRule severity(const char *pattern, const char *light, const char *dark, bool bold) {
    HighlightRule rule;
    rule.pattern = QString::fromLatin1(pattern);
    rule.wholeWord = true;
    rule.bold = bold;
    rule.foregroundLight = QColor(QString::fromLatin1(light));
    rule.foregroundDark = QColor(QString::fromLatin1(dark));
    return rule;
}

} // namespace

HighlightRules TerminalHighlightEngine::defaults() {
    // Literal, case insensitive, whole-word severity labels. Colors are
    // deliberately restrained on a light terminal and bright on a dark one.
    return {
        severity("FATAL", "#a31621", "#ff9c9c", true),
        severity("ERROR", "#ac302f", "#ffb0aa", true),
        severity("WARN",  "#85510f", "#ffd18a", true),
        severity("INFO",  "#245c8c", "#a9d0ff", false),
        severity("DEBUG", "#536373", "#aec2d6", false),
        severity("TRACE", "#626d7a", "#a4afbe", false)
    };
}

QJsonArray TerminalHighlightEngine::toJson(const HighlightRules &rules) {
    QJsonArray result;
    for (const auto &rule : rules) {
        result.append(QJsonObject{
            {"pattern", rule.pattern}, {"enabled", rule.enabled},
            {"regex", rule.regex}, {"caseSensitive", rule.caseSensitive},
            {"wholeWord", rule.wholeWord}, {"wholeLine", rule.wholeLine},
            {"bold", rule.bold},
            {"foregroundLight", colorText(rule.foregroundLight)},
            {"foregroundDark", colorText(rule.foregroundDark)},
            {"backgroundLight", colorText(rule.backgroundLight)},
            {"backgroundDark", colorText(rule.backgroundDark)}
        });
    }
    return result;
}

bool TerminalHighlightEngine::fromJson(const QJsonArray &array, HighlightRules *output, QString *error) {
    if (!output) return fail(error, QStringLiteral("No output rule list."));
    if (array.size() > MaxRules) return fail(error, QStringLiteral("Too many highlight rules."));
    HighlightRules candidate;
    candidate.reserve(array.size());
    for (qsizetype i = 0; i < array.size(); ++i) {
        if (!array.at(i).isObject())
            return fail(error, ruleError(int(i), QStringLiteral("Expected a rule object.")));
        const auto obj = array.at(i).toObject();
        if (obj.size() != 11 || !obj.value("pattern").isString())
            return fail(error, ruleError(int(i), QStringLiteral("Missing or invalid rule fields.")));
        HighlightRule r;
        r.pattern = obj.value("pattern").toString();
        const auto getBool = [&obj](const char *name, bool *target) {
            const auto item = obj.value(QLatin1String(name));
            if (!item.isBool()) return false;
            *target = item.toBool();
            return true;
        };
        if (!getBool("enabled", &r.enabled) || !getBool("regex", &r.regex) ||
            !getBool("caseSensitive", &r.caseSensitive) || !getBool("wholeWord", &r.wholeWord) ||
            !getBool("wholeLine", &r.wholeLine) || !getBool("bold", &r.bold) ||
            !parseColor(obj.value("foregroundLight"), &r.foregroundLight) ||
            !parseColor(obj.value("foregroundDark"), &r.foregroundDark) ||
            !parseColor(obj.value("backgroundLight"), &r.backgroundLight) ||
            !parseColor(obj.value("backgroundDark"), &r.backgroundDark))
            return fail(error, ruleError(int(i), QStringLiteral("Invalid field type or color (expected #RRGGBB, #AARRGGBB or empty).")));
        candidate.append(r);
    }
    // Rule and regex validation is deliberately shared with interactive edits.
    TerminalHighlightEngine validated;
    if (!validated.setRules(candidate, error)) return false;
    *output = candidate;
    if (error) error->clear();
    return true;
}

bool TerminalHighlightEngine::setRules(const HighlightRules &rules, QString *error) {
    if (rules.size() > MaxRules) return fail(error, QStringLiteral("Too many highlight rules."));
    QVector<QRegularExpression> compiled;
    compiled.reserve(rules.size());
    for (qsizetype i = 0; i < rules.size(); ++i) {
        const auto &rule = rules.at(i);
        if (rule.pattern.isEmpty() || rule.pattern.size() > MaxPattern || rule.pattern.contains(QChar(0)) ||
            !validUtf16(rule.pattern))
            return fail(error, ruleError(int(i), QStringLiteral("Pattern is empty, too long, or malformed UTF-16.")));
        QString detail;
        if (rule.regex && !allowRegex(rule.pattern, &detail))
            return fail(error, ruleError(int(i), detail));
        auto body = rule.regex ? rule.pattern : QRegularExpression::escape(rule.pattern);
        // Unicode properties make whole-word boundaries apply to non-ASCII
        // identifiers as well as ASCII. Group the pattern so alternation
        // never bypasses the boundary on one branch.
        if (rule.wholeWord)
            body = QStringLiteral("(?<!\\w)(?:") + body + QStringLiteral(")(?!\\w)");
        QRegularExpression::PatternOptions options = QRegularExpression::UseUnicodePropertiesOption;
        if (!rule.caseSensitive) options |= QRegularExpression::CaseInsensitiveOption;
        const QRegularExpression expression(matchLimits + body, options);
        if (!expression.isValid())
            return fail(error, ruleError(int(i), expression.errorString()));
        compiled.append(expression);
    }
    rules_ = rules;
    expressions_ = compiled;
    if (error) error->clear();
    return true;
}

HighlightMatch TerminalHighlightEngine::match(const QString &text) const {
    HighlightMatch result;
    bool anyEnabled = false;
    for (const auto &rule : rules_) if (rule.enabled) { anyEnabled = true; break; }
    if (!anyEnabled) return result;

    qsizetype n = qMin<qsizetype>(text.size(), MaxSubject);
    if (n < text.size()) {
        // Never cut an astral scalar between its UTF-16 surrogate units.
        if (splitsScalar(text, n)) --n;
        result.limited = true;
    }
    QString subject = text.left(n);
    if (repairUtf16(subject)) result.limited = true;
    QVector<int> owner(n, -1);
    int totalCalls = 0;
    for (qsizetype index = 0; index < rules_.size(); ++index) {
        const auto &rule = rules_.at(index);
        if (!rule.enabled) continue;
        const auto &regex = expressions_.at(index);
        int ruleCalls = 0;
        qsizetype offset = 0;
        while (offset <= n) {
            if (totalCalls >= MaxCallsPerLine || ruleCalls >= MaxCallsPerRule) {
                result.limited = true;
                break;
            }
            ++totalCalls;
            ++ruleCalls;
            // Qt performs bounded PCRE2 matching using the engine-controlled
            // prefix. No untrusted regex may override those controls.
            const auto m = regex.match(subject, offset);
            if (!m.isValid()) { result.limited = true; break; }
            if (!m.hasMatch()) break;
            const qsizetype start = m.capturedStart();
            const qsizetype stop = m.capturedEnd();
            if (start < offset || start > stop || stop > n ||
                splitsScalar(subject, start) || splitsScalar(subject, stop)) {
                result.limited = true;
                break;
            }

            if (rule.wholeLine) {
                // A legitimate zero-width anchor can select an entire line,
                // including an empty payload. Metadata color is delegated.
                if (result.wholeLineRule < 0) result.wholeLineRule = int(index);
                for (qsizetype i = 0; i < n; ++i)
                    if (owner[i] < 0) owner[i] = int(index);
                break;
            }
            // Ignore zero-width partial matches; advance one scalar, not one
            // UTF-16 unit. No loops on anchors or look-around-only rules.
            if (stop == start) {
                offset = nextScalar(subject, start);
                continue;
            }
            for (qsizetype i = start; i < stop; ++i)
                if (owner[i] < 0) owner[i] = int(index);
            offset = stop;
            if (offset == n) break;
        }
        // All payload units now have priority ownership, and the metadata
        // whole-line rule is known. Lower-priority matches cannot change it.
        if (result.wholeLineRule >= 0) break;
        if (totalCalls >= MaxCallsPerLine) {
            // Precisely exhausting the budget on a successful final match is
            // still limited if any later enabled rule was not examined.
            for (qsizetype later = index + 1; later < rules_.size(); ++later) {
                if (rules_.at(later).enabled) { result.limited = true; break; }
            }
            break;
        }
    }

    // First-rule-wins per unit clips/splits overlaps without extra range
    // sorting. Return coalesced, increasing, disjoint payload spans.
    for (qsizetype i = 0; i < n;) {
        const int rule = owner.at(i);
        qsizetype end = i + 1;
        while (end < n && owner.at(end) == rule) ++end;
        if (rule >= 0) {
            if (result.spans.size() >= MaxSpans) {
                result.limited = true;
                break;
            }
            result.spans.append({int(i), int(end - i), rule});
        }
        i = end;
    }
    return result;
}

} // namespace rd
