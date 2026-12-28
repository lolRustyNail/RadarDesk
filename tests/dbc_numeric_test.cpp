// SPDX-License-Identifier: MIT
// Pure synthetic DBC data. No EventHub, driver, hardware or transmission.
#include "dbc/dbc.h"
#include <QCoreApplication>
#include <QDebug>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <random>

using namespace rd;
namespace {
void check(bool pass, const char *label) {
    if (!pass) { qCritical() << "FAIL" << label; std::exit(1); }
    qInfo() << "PASS" << label;
}
QString definition(int bits, bool intel, bool sign, const char *factor, const char *offset) {
    return QStringLiteral("BO_ 29 Synthetic: 8 Test\n SG_ Value : %1|%2@%3%4 (%5,%6) [-1e308|1e308] \"\" Test\n")
        .arg(intel ? 0 : 7).arg(bits).arg(intel ? 1 : 0).arg(sign ? "-" : "+")
        .arg(QString::fromLatin1(factor), QString::fromLatin1(offset));
}
// Independent byte-wise reference: Intel starts at bit 0; Motorola starts at
// the high bit of byte zero, so these fixtures can be packed without walking
// the parser's sawtooth bit positions.
QByteArray wire(qint64 raw, int bits, bool intel) {
    quint64 u = quint64(raw) & ((quint64(1) << bits) - 1);
    if (!intel) u <<= 64 - bits;
    QByteArray b(8, '\0');
    for (int i = 0; i < 8; ++i) { b[intel ? i : 7 - i] = char(u & 0xff); u >>= 8; }
    return b;
}
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QString why;
    DbcDatabase db;
    auto text = definition(32, true, false, "0.01", "0");
    check(db.loadText(text, &why), "load synthetic 32-bit decimal scaling fixture");
    auto encode = [&](double value, QByteArray *bytes) {
        return db.encode(*db.find(29), {{"Value", value}}, bytes, &why);
    };
    QByteArray bytes;
    check(encode(20000000.01, &bytes) && bytes == wire(2000000001, 32, true),
          "exact 0.01-scaled engineering value returns original 32-bit payload");
    const auto exact = bytes;
    check(!encode(std::nextafter(20000000.01, 0.0), &bytes) && bytes == exact &&
          !encode(std::nextafter(20000000.01, 3e7), &bytes) && bytes == exact,
          "neither adjacent off-grid double is silently rounded by the new exact path");
    check(!encode(std::numeric_limits<double>::infinity(), &bytes) &&
          !encode(-std::numeric_limits<double>::infinity(), &bytes) &&
          !encode(std::numeric_limits<double>::quiet_NaN(), &bytes) &&
          !encode(-1, &bytes) && !encode(5e10, &bytes) && bytes == exact,
          "nonfinite inputs and values outside raw width rejected without output change");
    check(db.loadText(text + QStringLiteral("VAL_ 29 Value 2000000001 \"reference\";\n"), &why) &&
          db.find(29)->sendable && encode(20000000.01, &bytes) && bytes == exact &&
          !encode(20000000.0, &bytes),
          "exact large enum accepted, unlisted code still rejected");
    check(db.loadText(definition(8, true, false, "0.1", "0"), &why) &&
          encode(0.3, &bytes) && bytes == wire(3, 8, true) && !encode(0.30001, &bytes),
          "human-entered ordinary decimal keeps existing grid compatibility; off-grid input rejected");

    // At this magnitude naive inverse/round selects the next integer even
    // though the decoded physical value uniquely identifies the original.
    QMap<QString, double> val;
    QMap<QString, qint64> rawValue;
    constexpr qint64 wideCode = 3975583000960973LL;
    const auto wideWire = wire(wideCode, 53, false);
    check(db.loadText(definition(53, false, false, "0.01", "0"), &why) &&
          db.decode(*db.find(29), wideWire, &val, &why, &rawValue) &&
          rawValue.value("Value") == wideCode &&
          encode(val.value("Value"), &bytes) && bytes == wideWire,
          "53-bit Motorola payload survives an inverse estimate that would round to the wrong raw integer");
    const QString mux = QStringLiteral(
        "BO_ 29 Synthetic: 8 Test\n SG_ Value M : 0|32@1+ (0.01,0) [0|42949672.95] \"\" Test\n"
        " SG_ Branch m2000000001 : 32|8@1+ (1,0) [0|255] \"\" Test\n");
    QStringList activeNames;
    check(db.loadText(mux, &why) && db.find(29)->sendable && db.find(29)->decodable &&
          db.activeFields(*db.find(29), {{"Value", 20000000.01}}, &activeNames, &why) &&
          activeNames.contains("Branch") &&
          db.encode(*db.find(29), {{"Value", 20000000.01}, {"Branch", 28}}, &bytes, &why) &&
          db.decode(*db.find(29), bytes, &val, &why, &rawValue) && rawValue["Value"] == 2000000001 &&
          rawValue["Branch"] == 28,
          "large scaled multiplexer activates only its exact defined branch");
    auto bounded = definition(16, true, true, "-0.5", "2");
    bounded.replace("[-1e308|1e308]", "[-1|1]");
    check(db.loadText(bounded, &why) && encode(-1.0, &bytes) && bytes == wire(6, 16, true) &&
          encode(1.0, &bytes) && bytes == wire(2, 16, true) &&
          !encode(-1.5, &bytes) && !encode(1.5, &bytes),
          "declared physical bounds hold even for exactly representable signed negative-slope signals");

    // Big offsets can collapse several distinct codes to the same double;
    // RX still knows exact raw bits, TX must not guess even with only one
    // listed enum, or when naive inverse division appears integral.
    const auto flat = definition(8, true, false, "1", "1e18");

    check(db.loadText(flat, &why) && db.decode(*db.find(29), wire(1, 8, true), &val, &why, &rawValue) &&
          rawValue.value("Value") == 1 && !encode(val.value("Value"), &bytes),
          "physically indistinguishable non-enum codes are read-only for that value");
    check(db.loadText(flat + QStringLiteral("VAL_ 29 Value 0 \"ambiguous\";\n"), &why) &&
          !db.find(29)->sendable,
          "one enum entry cannot make an ambiguous physical code unique");

    std::mt19937_64 gen(0x725f69d1b9ULL); // reproducible across platforms
    struct Scale { const char *factor, *offset; };
    const Scale cases[] = {{"1", "0"}, {"-1", "10"}, {"0.01", "0"}, {"-0.125", "15.5"},
                           {"0.02", "-100"}, {"1e-9", "1"}, {"1", "1e18"},
                           {"-1e-7", "-1e10"}, {"1e150", "-1e153"}};
    quint64 total = 0, unique = 0, aliased = 0;
    for (int width : {1, 8, 16, 24, 32, 40, 52, 53}) for (bool intel : {false, true})
        for (bool sign : {false, true}) for (const auto &sc : cases) {
            if (!db.loadText(definition(width, intel, sign, sc.factor, sc.offset), &why)) return 2;
            const auto *msg = db.find(29);
            if (!msg || !msg->decodable || !msg->sendable) return 3;
            const quint64 span = quint64(1) << width;
            const qint64 lo = sign ? -qint64(span / 2) : 0;
            const qint64 hi = lo + qint64(span - 1);
            for (int i = 0; i < 96; ++i) {
                const qint64 v = i == 0 ? lo : i == 1 ? hi : i == 2 ? 0
                    : i == 3 ? lo + 1 : i == 4 ? hi - 1 : lo + qint64(gen() & (span - 1));
                const auto in = wire(v, width, intel);
                if (!db.decode(*msg, in, &val, &why, &rawValue) || rawValue["Value"] != v) return 4;
                const double physical = val["Value"];
                auto neighbourEquals = [&](qint64 n) {
                    QMap<QString, double> neighbour;
                    return db.decode(*msg, wire(n, width, intel), &neighbour, &why) &&
                           neighbour["Value"] == physical;
                };
                const bool same = (v > lo && neighbourEquals(v - 1)) || (v < hi && neighbourEquals(v + 1));
                bytes = "untouched";
                const bool ok = encode(physical, &bytes);
                if ((same && (ok || bytes != "untouched")) || (!same && (!ok || in != bytes))) {
                    qCritical() << "FAIL numeric round trip" << width << intel << sign << sc.factor << sc.offset
                                << v << physical << same << why;
                    return 5;
                }
                ++total;
                same ? ++aliased : ++unique;
            }
        }
    qInfo() << "DBC numeric synthetic cases" << total << "unique exact byte round trips" << unique
            << "ambiguous values rejected" << aliased;
    return unique && aliased && total == 27648 ? 0 : 6;
}
