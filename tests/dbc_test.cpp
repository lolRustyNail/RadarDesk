// SPDX-License-Identifier: MIT
#include "dbc/dbc.h"
#include <QCoreApplication>
#include <QDebug>
#include <QTemporaryFile>
#include <cstdlib>
using namespace rd;
static void check(bool ok, const char *name) {
    if (!ok) {
        qCritical() << "FAIL" << name;
        std::exit(1);
    }
    qInfo() << "PASS" << name;
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    DbcDatabase db;
    QString err;
    const QString path =
        argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("examples/Demo_Radar.dbc");
    check(db.loadFile(path, &err), "load synthetic DBC");
    auto *msg = db.find(0x321);
    check(msg && msg->sendable && msg->length == 12, "find 12-byte FD message");
    QByteArray b;
    QMap<QString, double> vals = {{"DemoLevel", 25}, {"Mode", 1}, {"DemoValue", 1000}}, out;
    check(db.encode(*msg, vals, &b, &err), "encode physical values");
    check(b.toHex().toUpper() == "320103E80000000000000000", "golden Intel/Motorola payload");
    check(db.decode(*msg, b, &out, &err) && out == vals, "decode round trip");
    vals["DemoLevel"] = 25.2;
    check(!db.encode(*msg, vals, &b, &err), "quantization rejection");
    vals["DemoLevel"] = 100.5;
    check(!db.encode(*msg, vals, &b, &err), "physical range rejection");
    vals["DemoLevel"] = 25;
    vals["Mode"] = 7;
    check(!db.encode(*msg, vals, &b, &err), "enum rejection");
    vals.remove("Mode");
    check(!db.encode(*msg, vals, &b, &err), "missing signal rejection");
    msg = db.find(0x322);
    vals = {{"IntelSigned", -12.5}, {"MotorolaSigned", -3}};
    check(msg && msg->sendable && db.encode(*msg, vals, &b, &err), "signed negative offset encode");
    check(b.toHex().toUpper() == "60FFFFF600000000", "golden signed cross-byte layout");
    check(db.decode(*msg, b, &out, &err) && out == vals, "signed decode");
    check(!db.decode(*msg, b.left(7), &out, &err), "wrong length rejected");
    msg = db.find(0x323);
    check(msg && msg->sendable, "simple mux supported");
    vals = {{"Mux", 12}, {"Common", 7}, {"BranchA", 100}};
    QStringList active;
    check(db.activeFields(*msg, {{"Mux", 12}}, &active, &err) && active.contains("BranchA") &&
              !active.contains("BranchB"),
          "raw multiplexer chooses m1");
    check(db.encode(*msg, vals, &b, &err) && b.toHex() == "0164070000000000", "mux m1 exact payload");
    check(db.decode(*msg, b, &out, &err) && out == vals, "mux m1 decode only active fields");
    vals["BranchB"] = 200;
    check(!db.encode(*msg, vals, &b, &err), "inactive signal rejected");
    vals.remove("BranchA");
    vals["Mux"] = 14;
    check(db.encode(*msg, vals, &b, &err) && b.toHex() == "02c8070000000000", "mux m2 overlaps m1 by design");
    check(db.decode(*msg, b, &out, &err) && out == vals, "mux m2 decode only active fields");
    vals["Mux"] = 10;
    check(!db.encode(*msg, vals, &b, &err), "unknown mux branch rejected");
    b[0] = char(0);
    check(!db.decode(*msg, b, &out, &err), "unknown mux branch decode rejected");
    msg = db.find(0x324);
    check(msg && !msg->sendable, "extended mux blocked");
    check(!db.encode(*msg, {}, &b, &err), "extended mux encode rejected");
    const QString bad =
        QStringLiteral("BO_ 1 Overlap: 8 N\n SG_ A : 0|8@1+ (1,0) [0|255] \"\" N\n SG_ B : 4|8@1+ (1,0) "
                       "[0|255] \"\" N\nBO_ 2 BadLen: 10 N\n SG_ A : 0|8@1+ (1,0) [0|255] \"\" N\nBO_ 3 "
                       "BadPos: 1 N\n SG_ A : 7|9@0+ (1,0) [0|511] \"\" N\n");
    check(db.loadText(bad, &err), "load diagnostic invalid messages");
    check(!db.find(1)->sendable && !db.find(2)->sendable && !db.find(3)->sendable,
          "overlap/FD gap/position rejected");
    check(!db.warnings().isEmpty(), "warnings surfaced");
    check(db.loadText(QStringLiteral("BO_ 2147485696 Ext: 8 N\n SG_ CRC : 0|8@1+ (1,0) [0|255] \"\" N\n"),
                      &err),
          "extended ID");
    check(db.find(0x800, true) && !db.find(0x800, true)->sendable, "CRC requires verified plugin");
    QMap<QString, qint64> rawValues;
    const auto *crc = db.find(0x800, true);
    check(crc->decodable &&
              db.decode(*crc, QByteArray::fromHex("AB00000000000000"), &out, &err, &rawValues) &&
              out.value("CRC") == 171 && rawValues.value("CRC") == 171,
          "Protocol-owned field can be inspected read-only without algorithm inference");
    check(!db.encode(*crc, QMap<QString, double>{{"CRC", 171}}, &b, &err),
          "Protocol-owned field still blocks DBC TX");
    const QString aliased = QStringLiteral("BO_ 1 Alias: 1 N\n SG_ Mode : 0|1@1+ (1,1e18) [1e18|1e18] \"\" "
                                           "N\nVAL_ 1 Mode 0 \"Zero\" 1 \"One\";\n");
    check(db.loadText(aliased, &err), "Load extreme-offset enum");
    const auto *alias = db.find(1);
    check(alias && alias->decodable && !alias->sendable,
          "Aliased engineering enum values block ambiguous DBC TX");
    check(db.decode(*alias, QByteArray(1, char(1)), &out, &err, &rawValues) && rawValues.value("Mode") == 1,
          "RX enum label follows exact raw bits even if physical values alias");
    check(!db.loadText(QStringLiteral("BO_ 2048 InvalidStd: 8 N\n"), &err), "invalid standard ID rejected");
    const QString muxBad = QStringLiteral(R"(
BO_ 4 SameBranchOverlap: 8 N
 SG_ M M : 0|8@1+ (1,0) [0|2] "" N
 SG_ A m1 : 8|8@1+ (1,0) [0|255] "" N
 SG_ B m1 : 8|8@1+ (1,0) [0|255] "" N
BO_ 5 CommonOverlap: 8 N
 SG_ M M : 0|8@1+ (1,0) [0|2] "" N
 SG_ A m1 : 8|8@1+ (1,0) [0|255] "" N
 SG_ C : 8|8@1+ (1,0) [0|255] "" N
BO_ 6 OutOfRangeBranch: 8 N
 SG_ M M : 0|2@1+ (1,0) [0|3] "" N
 SG_ A m4 : 8|8@1+ (1,0) [0|255] "" N
BO_ 7 NoSelector: 8 N
 SG_ A m1 : 8|8@1+ (1,0) [0|255] "" N
BO_ 8 MultipleSelectors: 8 N
 SG_ M M : 0|2@1+ (1,0) [0|3] "" N
 SG_ K M : 8|2@1+ (1,0) [0|3] "" N
BO_ 9 Float: 8 N
 SG_ F : 0|32@1+ (1,0) [0|200] "" N
SIG_VALTYPE_ 9 F : 1;
BO_ 10 Malformed: 8 N
 SG_ A malformed text
)");
    check(db.loadText(muxBad, &err), "parse unsupported mux and malformed signal diagnostics");
    for (quint32 i = 4; i <= 10; ++i)
        check(db.find(i) && !db.find(i)->sendable, "unsafe message blocked");
    check(!db.loadText(QStringLiteral("BO_ 1 X: 8 N\nBO_ 1 Y: 8 N\n"), &err), "duplicate message ID blocked");
    check(db.find(4) != nullptr, "failed import preserves prior database");
    check(!db.loadText(QStringLiteral("BO_ 1 X: 8 N\nSIG_VALTYPE_ missing-id F : 1;\n"), &err),
          "malformed extension rejected");
    check(!db.loadText(QStringLiteral("CM_ \"unclosed\nBO_ 1 X: 8 N\n"), &err),
          "multiline quote rejected before hidden definition parsing");
    check(!db.loadText(QString(128 * 1024 + 1, 'X'), &err), "overlong line rejected");
    check(!db.loadFile(QStringLiteral("//nonlocal/example.dbc"), &err) &&
              err.contains(QStringLiteral("ordinary local file")),
          "UNC-like DBC path rejected before access");
    QTemporaryFile bom;
    check(bom.open(), "temporary DBC for encoding checks");
    bom.write(QByteArray::fromHex("EFBBBF") + "BO_ 1 Valid: 8 N\n SG_ A : 0|8@1+ (1,0) [0|255] \"\" N\n");
    bom.flush();
    check(db.loadFile(bom.fileName(), &err) && db.find(1)->sendable, "UTF-8 BOM accepted");
    const QByteArray prefix = "BO_ 123 Status: 1 ECU\n SG_ State : 0|8@1+ (1,0) [0|255] \"";
    const QByteArray middle = "\" ECU\nVAL_ 123 State 1 \"";
    const QByteArray suffix = "\";\n";
    const auto loadBytes = [&](const QByteArray &bytes) {
        QTemporaryFile file;
        return file.open() && file.write(bytes) == bytes.size() && file.flush() &&
               db.loadFile(file.fileName(), &err) && file.seek(0) && file.readAll() == bytes;
    };
    const auto utf8 = prefix + QStringLiteral("温度").toUtf8() + middle + QStringLiteral("开启").toUtf8() + suffix;
    const auto gbk = prefix + QByteArray::fromHex("cec2b6c8") + middle + QByteArray::fromHex("bfaac6f4") + suffix;
    check(loadBytes(utf8), "Chinese UTF-8 database");
    const auto expected = db.fingerprint();
    check(loadBytes(gbk) && db.fingerprint() == expected && db.find(123) &&
              db.find(123)->fields.first().unit == QStringLiteral("温度") &&
              db.find(123)->fields.first().choices.value(1) == QStringLiteral("开启") &&
              db.warnings().join(' ').contains("GB18030"), "GBK units, enum and fingerprint preserved");
    check(loadBytes(gbk + "CM_ \"" + QByteArray::fromHex("95328236") + "\";\n"),
          "GB18030 four-byte Chinese comment");
    for (bool little : {true, false}) {
        QByteArray encoded = QByteArray::fromHex(little ? "fffe" : "feff");
        for (QChar c : QString::fromUtf8(utf8)) {
            encoded += char(c.unicode() >> (little ? 0 : 8));
            encoded += char(c.unicode() >> (little ? 8 : 0));
        }
        check(loadBytes(encoded) && db.fingerprint() == expected, "UTF-16 BOM and normalized fingerprint");
    }
    check(!loadBytes(QByteArray::fromHex("efbbbf") + gbk) && db.fingerprint() == expected,
          "explicit UTF-8 BOM prevents silent fallback");
    check(!loadBytes(gbk + char(0x81)) && db.fingerprint() == expected,
          "truncated GBK rejected without replacing previous database");
    // A CANdb++ database may store free-standing signals in a virtual, zero-
    // length container. It has no bus ID and cannot be interpreted as CAN ID 0.
    const QByteArray independentInput =
        "BO_ 0 RealZero: 1 ECU\n SG_ Before : 0|8@1+ (1,0) [0|255] \"\" ECU\n"
        "BO_ 3221225472 VECTOR__INDEPENDENT_SIG_MSG: 0 Vector__XXX\n"
        " SG_ Unassigned : 63|32@1+ (1,0) [0|255] \"\" Vector__XXX\n"
        "BO_ 2147483648 RealExtendedZero: 1 ECU\n SG_ After : 0|8@1+ (1,0) [0|255] \"\" ECU\n"
        "VAL_ 3221225472 Unassigned 0 \"unused\";\n"
        "SIG_VALTYPE_ 3221225472 Unassigned : 1;\n"
        "VAL_ 2147483648 After 17 \"observed\";\n";
    QTemporaryFile vectorFile;
    check(vectorFile.open() && vectorFile.write(independentInput) == independentInput.size() &&
              vectorFile.flush(), "write original synthetic CANdb++ fixture");
    check(db.loadFile(vectorFile.fileName(), &err), "import ordinary DBC with CANdb++ independent signals");
    const auto *standardZero = db.find(0), *extendedZero = db.find(0, true);
    check(db.messages().size() == 2 && standardZero && extendedZero &&
              standardZero->name == "RealZero" && extendedZero->name == "RealExtendedZero" &&
              standardZero->fields.size() == 1 && extendedZero->fields.size() == 1 &&
              !db.warnings().isEmpty(), "virtual container has no standard/extended frame slot");
    check(db.decode(*extendedZero, QByteArray(1, char(17)), &out, &err) && out.size() == 1 &&
              out.value("After") == 17 && extendedZero->fields.first().choices.value(17) == "observed",
          "unbound signal metadata does not affect real-frame decode");
    const auto previousHash = db.fingerprint();
    auto checkRejected = [&](const QByteArray &text, const char *name) {
        check(!db.loadText(QString::fromUtf8(text), &err) && db.fingerprint() == previousHash, name);
    };
    checkRejected("BO_ 3221225472 RealFrame: 0 ECU\n", "reserved ID on real message still rejected");
    checkRejected("BO_ 3221225472 VECTOR__INDEPENDENT_SIG_MSG: 8 Vector__XXX\n",
                  "nonzero-size reserved container rejected");
    checkRejected("BO_ 1 RealFrame: 1 ECU\n VAL_ 3221225472 Missing 1 \"x\";\n",
                  "orphan metadata without reserved container rejected");
    checkRejected("BO_ 3221225472 VECTOR__INDEPENDENT_SIG_MSG: 0 Vector__XXX\n",
                  "independent signals alone are not an importable bus database");
    QTemporaryFile invalid;
    check(invalid.open(), "temporary invalid encoding DBC");
    invalid.write(QByteArray::fromHex("FFFE00"));
    invalid.flush();
    check(!db.loadFile(invalid.fileName(), &err) && db.fingerprint() == previousHash && db.find(0) != nullptr,
          "invalid encoding rejected transactionally");
    return 0;
}
