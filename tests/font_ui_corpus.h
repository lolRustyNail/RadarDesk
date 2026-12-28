// SPDX-License-Identifier: MIT
#pragma once
// Test-only inventory: production C++ UI and diagnostic literals, not comments,
// manuals, third-party sources, user-loaded content, or dedicated test sources.
#include <QChar>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace rd::audit {
struct UiCorpus {
    QMap<char32_t, QString> firstFile;
    QString error;
    int files = 0;

    QString text() const {
        QString result;
        for (const char32_t cp : firstFile.keys())
            result += QString::fromUcs4(&cp, 1);
        return result;
    }
};
inline const QRegularExpression &uiTokens() {
    // Consume comments and raw strings as whole tokens before ordinary strings.
    // A single-character alternative avoids mistaking digit separators for
    // character literals (e.g. 1'000 followed by a real caption).
    static const QRegularExpression pattern(QStringLiteral(
        R"LEX(//[^\r\n]*|/\*[\s\S]*?\*/|R"(?<tag>[^\s\\()"]{0,16})\((?<raw>[\s\S]*?)\)\k<tag>"|"(?<str>(?:\\[\s\S]|[^"\\\r\n])*)"|'(?<ch>\\(?:u[0-9a-fA-F]{4}|U[0-9a-fA-F]{8}|[^\r\n])|[^\\'\r\n])')LEX"));
    return pattern;
}
inline void addUiLiterals(UiCorpus &out, const QString &source, const QString &path) {
    const auto add = [&](char32_t cp) {
        if (cp > 0x7f && QChar::isPrint(cp) && !QChar::isSpace(cp) && !out.firstFile.contains(cp))
            out.firstFile.insert(cp, path);
    };
    // A backslash-newline continues a C++ token, including a // comment.
    static const QRegularExpression splice(QStringLiteral(R"(\\\r?\n)"));
    auto joined = source;
    joined.remove(splice);
    auto matches = uiTokens().globalMatch(joined);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const bool raw = match.capturedStart("raw") >= 0;
        const auto key = raw ? "raw" : match.capturedStart("str") >= 0 ? "str" : "ch";
        if (match.capturedStart(key) < 0)
            continue; // comment
        const auto literal = match.captured(key);
        for (qsizetype i = 0; i < literal.size(); ++i) {
            if (!raw && literal[i] == QLatin1Char('\\')) {
                if (++i >= literal.size())
                    break;
                const int digits = literal[i] == QLatin1Char('u') ? 4 : literal[i] == QLatin1Char('U') ? 8 : 0;
                if (digits && i + digits < literal.size()) {
                    bool valid = false;
                    const auto cp = QStringView(literal).mid(i + 1, digits).toUInt(&valid, 16);
                    if (valid && cp <= 0x10ffff && (cp < 0xd800 || cp > 0xdfff)) {
                        add(cp);
                        i += digits;
                    }
                }
                continue; // e.g. an escaped backslash before literal ASCII u4E00
            }
            char32_t cp = literal[i].unicode();
            if (QChar::isHighSurrogate(cp) && i + 1 < literal.size() && literal[i + 1].isLowSurrogate()) {
                cp = QChar::surrogateToUcs4(literal[i], literal[i + 1]);
                ++i;
            }
            add(cp);
        }
    }
}
inline UiCorpus productionUiCorpus(const QDir &root) {
    UiCorpus result;
    const QStringList folders = {"app", "ui", "core", "dbc", "drivers"};
    const QStringList suffixes = {"*.cpp", "*.h", "*.cc", "*.hpp"};
    for (const auto &folder : folders) {
        const auto directory = root.filePath(folder);
        if (!QDir(directory).exists()) {
            result.error = "Missing production directory: " + folder;
            return result;
        }
        QDirIterator it(directory, suffixes, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto path = it.next();
            const auto name = it.fileInfo().completeBaseName();
            if (name.contains("_audit") || name.contains("_regression") || name.contains("_test") ||
                name.contains("_smoke") || name == "font_render_probe")
                continue;
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) {
                result.error = "Unreadable production source: " + root.relativeFilePath(path);
                return result;
            }
            addUiLiterals(result, QString::fromUtf8(file.readAll()), root.relativeFilePath(path));
            ++result.files;
        }
    }
    return result;
}
} // namespace rd::audit
