// SPDX-License-Identifier: MIT
#include "ui/terminal_highlight.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QRegularExpression>
#include <cstdio>

using namespace rd;
namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", what); std::fflush(stderr); }
}
HighlightRule rule(const QString &pattern, bool regex = false, bool wholeWord = false, bool wholeLine = false) {
    HighlightRule r; r.pattern = pattern; r.regex = regex; r.wholeWord = wholeWord; r.wholeLine = wholeLine;
    r.foregroundLight = QColor("#245c8c"); r.foregroundDark = QColor("#a9d0ff"); return r;
}
bool span(const HighlightMatch &m, int i, int start, int length, int index) {
    return i >= 0 && i < m.spans.size() && m.spans.at(i).start == start &&
        m.spans.at(i).length == length && m.spans.at(i).ruleIndex == index;
}
bool validSpans(const HighlightMatch &match, const QString &text, int rules) {
    int prev = 0;
    for (const auto &s : match.spans) {
        if (s.start < prev || s.length <= 0 || s.start + s.length > text.size() ||
            s.ruleIndex < 0 || s.ruleIndex >= rules) return false;
        // No edge may bisect a valid UTF-16 surrogate pair.
        for (const auto p : {s.start, s.start + s.length})
            if (p > 0 && p < text.size() && text.at(p - 1).isHighSurrogate() &&
                text.at(p).isLowSurrogate()) return false;
        prev = s.start + s.length;
    }
    return match.spans.size() <= TerminalHighlightEngine::MaxSpans;
}
bool same(const HighlightRules &a, const HighlightRules &b) {
    return TerminalHighlightEngine::toJson(a) == TerminalHighlightEngine::toJson(b);
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    TerminalHighlightEngine engine;
    QString error;
    const auto defaults = TerminalHighlightEngine::defaults();
    check(defaults.size() == 6 && defaults.first().pattern == QStringLiteral("FATAL") &&
          defaults.last().pattern == QStringLiteral("TRACE"), "six ordered severity presets");
    bool presetFlags = true;
    for (const auto &r : defaults) {
        presetFlags &= r.enabled && !r.regex && !r.caseSensitive && r.wholeWord && !r.wholeLine &&
            r.foregroundLight.isValid() && r.foregroundDark.isValid() &&
            !r.backgroundLight.isValid() && !r.backgroundDark.isValid();
    }
    check(presetFlags && defaults.at(0).bold && defaults.at(1).bold && defaults.at(2).bold &&
          !defaults.at(5).bold, "case-insensitive whole-word presets, separate theme color, severe bold");
    check(engine.setRules(defaults, &error) && error.isEmpty(), "defaults compile using actual Qt PCRE2 bounded prefix");
    const QString severityText = QStringLiteral("fatal ERROR warn INFO DEBUG trace WARNING _WARN WARN_ xWARN WARN.");
    const auto severity = engine.match(severityText);
    check(severity.spans.size() == 7 && !severity.limited && severity.wholeLineRule == -1 &&
          span(severity, 0, 0, 5, 0) && span(severity, 1, 6, 5, 1) &&
          span(severity, 2, 12, 4, 2) && span(severity, 3, 17, 4, 3) &&
          span(severity, 4, 22, 5, 4) && span(severity, 5, 28, 5, 5) &&
          span(severity, 6, int(severityText.lastIndexOf("WARN")), 4, 2),
          "severity literal case/whole word excludes warning and identifier fragments");

    auto literal = rule(QStringLiteral("[a+b]")); literal.caseSensitive = true;
    check(engine.setRules({literal}), "literal regex metacharacters compile safely");
    auto m = engine.match(QStringLiteral("x [a+b] [A+B]"));
    check(m.spans.size() == 1 && span(m, 0, 2, 5, 0), "case-sensitive literal escapes regex metacharacters");
    literal.caseSensitive = false;
    check(engine.setRules({literal}), "case-insensitive literal compile");
    m = engine.match(QStringLiteral("x [a+b] [A+B]"));
    check(m.spans.size() == 2 && span(m, 1, 8, 5, 0), "case-insensitive literal matches both");

    const auto emoji = QString::fromUcs4(U"\U0001F600");
    const auto unicodeWords = QStringLiteral("éWARN WARNé WARN 中文WARN WARN中文 (WARN) ") + emoji + QStringLiteral("WARN");
    check(engine.setRules({rule("WARN", false, true)}), "Unicode whole-word rule");
    m = engine.match(unicodeWords);
    check(m.spans.size() == 3 && span(m, 0, 12, 4, 0) &&
          span(m, 1, int(unicodeWords.indexOf("(WARN)"))+1, 4, 0) &&
          span(m, 2, int(unicodeWords.lastIndexOf("WARN")), 4, 0),
          "whole-word rules use Unicode letters/numbers and astral separator");
    check(engine.setRules({rule(emoji)}), "literal astral scalar compiles");
    const QString astral = QStringLiteral("A") + emoji + QStringLiteral("B") + emoji;
    m = engine.match(astral);
    check(m.spans.size() == 2 && span(m, 0, 1, 2, 0) && span(m, 1, 4, 2, 0) &&
          validSpans(m, astral, 1), "UTF-16 offsets preserve surrogate pairs");

    check(engine.setRules({rule("BCD"), rule("ABCDEF")}), "overlap priority rules valid");
    m = engine.match("ABCDEF");
    check(m.spans.size() == 3 && span(m, 0, 0, 1, 1) && span(m, 1, 1, 3, 0) &&
          span(m, 2, 4, 2, 1), "higher-priority interval splits/clips lower-priority match");
    check(engine.setRules({rule("ABCDEF"), rule("BCD")}), "reordered overlap valid");
    m = engine.match("ABCDEF");
    check(m.spans.size() == 1 && span(m, 0, 0, 6, 0), "first available rule wins every payload unit");
    check(engine.setRules({rule("x")}), "adjacent rule valid");
    m = engine.match("xx");
    check(m.spans.size() == 1 && span(m, 0, 0, 2, 0), "coalesce adjacent same-rule spans");

    const QString row = QStringLiteral("before ERR later");
    check(engine.setRules({rule("ERR"), rule("later", false, false, true), rule("before")}),
          "whole-line and partial layered rules valid");
    m = engine.match(row);
    check(m.wholeLineRule == 1 && m.spans.size() == 3 && span(m, 0, 0, 7, 1) &&
          span(m, 1, 7, 3, 0) && span(m, 2, 10, int(row.size()) - 10, 1),
          "matching later whole-line fills entire row except higher-priority partial; prefix metadata index exact");
    check(engine.setRules({rule("later", false, false, true), rule("ERR"), rule("before", false, false, true)}),
          "whole-line priority order valid");
    m = engine.match(row);
    check(m.wholeLineRule == 0 && m.spans.size() == 1 && span(m, 0, 0, int(row.size()), 0),
          "highest-priority actual whole-line match wins row");
    auto disabled = rule("ERR", false, false, true); disabled.enabled = false;
    check(engine.setRules({disabled, rule("ERR")}), "disabled whole line remains valid config");
    m = engine.match("ERR");
    check(m.wholeLineRule == -1 && m.spans.size() == 1 && span(m, 0, 0, 3, 1), "disabled rule never participates");

    check(engine.setRules({rule(QStringLiteral("ERR(?:OR)?\\s+\\d+"), true)}), "common PCRE regex compiles");
    m = engine.match("error 42 next ERR 7");
    check(m.spans.size() == 2 && span(m, 0, 0, 8, 0) && span(m, 1, 14, 5, 0),
          "regex groups, alternation, whitespace and digits supported");
    check(engine.setRules({rule("foo|bar", true, true)}), "whole-word regex alternation compiles");
    m = engine.match("sfoo foo bars bar");
    check(m.spans.size() == 2 && span(m, 0, 5, 3, 0) && span(m, 1, 14, 3, 0),
          "whole-word grouping protects both alternation branches");
    check(engine.setRules({rule("(?=.)", true), rule("MARK")}), "zero-width regex is permitted and bounded");
    const QString zeroLine = QString(600, QLatin1Char('x')) + QStringLiteral("MARK");
    m = engine.match(zeroLine);
    check(m.limited && m.spans.size() == 1 && span(m, 0, 600, 4, 1),
          "zero-width partial advances scalars, cap does not starve following rule");
    check(engine.setRules({rule("^$", true, false, true)}), "whole-line zero-width anchor supported");
    m = engine.match(QString());
    check(m.wholeLineRule == 0 && m.spans.isEmpty() && !m.limited, "empty payload whole-line anchor exposes row match without bogus span");

    check(engine.setRules({rule("MARK")}), "stable config before invalid update");
    const auto stable = engine.rules();
    for (const auto &bad : {QStringLiteral("("), QStringLiteral("(*LIMIT_MATCH=99999999)a"),
                           QStringLiteral("(a)\\1"), QStringLiteral("(?R)"), QStringLiteral("(?1)"),
                           QStringLiteral("(?&name)"), QStringLiteral("(?P>name)"),
                           QStringLiteral("(?P=name)"), QStringLiteral("\\k<name>"),
                           QStringLiteral("\\g{1}"), QStringLiteral("\\C"), QStringLiteral("\\K"),
                           QStringLiteral("(?(1)a|b)"), QStringLiteral("\\Q[\\E(?R)"),
                           QStringLiteral("(?C1)")}) {
        error.clear();
        check(!engine.setRules({rule(bad, true)}, &error) && !error.isEmpty() && same(engine.rules(),stable),
              "invalid/unsupported regex rejected atomically");
    }
    check(!engine.setRules({rule("")}) && same(engine.rules(),stable), "empty pattern rejected atomically");
    check(!engine.setRules({rule(QString(TerminalHighlightEngine::MaxPattern + 1, QLatin1Char('a')))}) &&
          same(engine.rules(),stable), "oversize pattern rejected atomically");
    HighlightRules tooMany(TerminalHighlightEngine::MaxRules + 1, rule("x"));
    check(!engine.setRules(tooMany) && same(engine.rules(),stable), "too many rules rejected atomically");
    auto broken = rule("(" , true); broken.enabled = false;
    check(!engine.setRules({broken}) && same(engine.rules(),stable), "disabled invalid rule still validated");
    QString brokenPattern;brokenPattern.append(QChar(0xd800));
    check(!engine.setRules({rule(brokenPattern)}) && same(engine.rules(),stable), "malformed pattern UTF-16 rejected");
    check(span(engine.match("MARK"), 0, 0, 4, 0), "old matching rules remain usable after all invalid attempts");

    // Actual Qt PCRE2 limit prefix verified by valid compiled regex and a
    // backtracking-hostile bounded subject. Timing is a generous guard, not
    // a claim about the latency of arbitrary user expressions.
    check(engine.setRules({rule("^(a+)+$", true)}), "nested quantifier regex allowed under actual match/depth limits");
    const QString hostile = QString(8000, QLatin1Char('a')) + QLatin1Char('!');
    QElapsedTimer timer;timer.start(); bool noMatch = true, sawLimit = false;
    for (int i = 0; i < 32; ++i) {
        const auto result = engine.match(hostile);
        noMatch &= result.spans.isEmpty(); sawLimit |= result.limited;
    }
    const auto milliseconds = timer.elapsed();
    std::fprintf(stderr, "hostile 32 x %lld UTF-16 units: %lld ms, matching limit observed %d\n",
                 static_cast<long long>(hostile.size()), static_cast<long long>(milliseconds), int(sawLimit));
    check(noMatch && milliseconds < 3000, "hostile backtracking safely bounded and does not fabricate matches");
    check(sawLimit, "actual PCRE2 match limit reported as limited");

    // Four rules matching 128 single-character tokens consume exactly 512
    // successful calls with no failed match attempt at the end of each rule.
    check(engine.setRules({rule("A"), rule("A"), rule("A"), rule("A"), rule("A", false, false, true)}),
          "exact global call-budget fixture compiles");
    m = engine.match(QString(128, QLatin1Char('A')));
    check(m.limited && m.wholeLineRule == -1 && m.spans.size() == 1 && span(m, 0, 0, 128, 0),
          "exact global budget exhaustion reports skipped enabled later rule");
    check(engine.setRules({rule("A"), rule("B")}), "span stress rules compile");
    const auto spread = QStringLiteral("AB").repeated(100);
    m = engine.match(spread);
    check(m.limited && m.spans.size() == TerminalHighlightEngine::MaxSpans &&
          span(m, 0, 0, 1, 0) && span(m, 127, 127, 1, 1) && validSpans(m, spread, 2),
          "output cap yields deterministic sorted disjoint spans");
    check(engine.setRules({rule("x+", true), rule(emoji)}), "long UTF-16 cap rules valid");
    const QString longLine = QString(TerminalHighlightEngine::MaxSubject - 1, QLatin1Char('x')) + emoji + QStringLiteral("MARK");
    m = engine.match(longLine);
    check(m.limited && m.spans.size() == 1 &&
          span(m, 0, 0, TerminalHighlightEngine::MaxSubject - 1, 0) && validSpans(m, longLine, 2),
          "subject truncation never bisects astral scalar");
    check(engine.setRules({rule("ERR")}), "malformed payload safety rule");
    QString malformed;malformed.append(QChar(0xd83d));malformed += QStringLiteral("ERR");
    m = engine.match(malformed);
    check(m.limited && span(m, 0, 1, 3, 0), "malformed external UTF-16 repaired preserving code-unit offsets");

    auto custom = rule("custom");custom.bold = true;custom.wholeLine = true;
    custom.backgroundDark = QColor(11, 22, 33, 128);custom.foregroundLight = QColor();
    HighlightRules customRules{custom, defaults.last()};
    const auto json = TerminalHighlightEngine::toJson(customRules);
    HighlightRules restored;
    check(TerminalHighlightEngine::fromJson(json, &restored, &error) && same(customRules, restored) &&
          restored.at(0).backgroundDark.alpha() == 128 && !restored.at(0).foregroundLight.isValid(),
          "strict JSON round trip all flags/theme colors including alpha and empty");
    const auto oldRestored = restored;
    auto badObject = json.at(0).toObject();badObject.remove("bold");
    check(!TerminalHighlightEngine::fromJson(QJsonArray{badObject}, &restored, &error) && same(oldRestored, restored),
          "JSON missing required field rejected atomically");
    badObject = json.at(0).toObject();badObject["regex"] = 1;
    check(!TerminalHighlightEngine::fromJson(QJsonArray{badObject}, &restored) && same(oldRestored, restored),
          "JSON wrong field type rejected atomically");
    badObject = json.at(0).toObject();badObject["backgroundDark"] = "red";
    check(!TerminalHighlightEngine::fromJson(QJsonArray{badObject}, &restored) && same(oldRestored, restored),
          "JSON color must be exact hex or empty");
    badObject = json.at(0).toObject();badObject["pattern"] = "(";badObject["regex"] = true;
    check(!TerminalHighlightEngine::fromJson(QJsonArray{badObject}, &restored) && same(oldRestored, restored),
          "JSON invalid regex shares atomic rule validation");
    check(!TerminalHighlightEngine::fromJson(QJsonArray{true}, &restored) && same(oldRestored, restored),
          "JSON nonobject rejected atomically");
    check(!TerminalHighlightEngine::fromJson(TerminalHighlightEngine::toJson(tooMany), &restored) &&
          same(oldRestored, restored), "JSON rule count cap enforced");
    check(!TerminalHighlightEngine::fromJson(json, nullptr), "JSON null output rejected");
    check(TerminalHighlightEngine::fromJson(QJsonArray(), &restored) && restored.isEmpty(),
          "empty list is valid disabled highlight set");
    check(engine.setRules(restored) && engine.match(hostile).spans.isEmpty() && !engine.match(hostile).limited,
          "empty rule set performs no matching");

    std::fprintf(stderr, "terminal highlight engine: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
