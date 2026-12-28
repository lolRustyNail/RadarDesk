// SPDX-License-Identifier: MIT
#pragma once
#include "core/engine.h"
#include "tests/bookmark_identity_fixture.h"

namespace rd::rx_flag_fixture {
struct Frame {
    bool fd, extended, brs;
    int esi, length, first;
};
inline constexpr Frame Frames[] = {
    {false, false, false, -1, 2, 1}, {false, true, false, 0, 2, 3}, // Classic explicitly false is still not
                                                                    // an applicable FD flag.
    {true, false, true, -1, 12, 0},  {true, false, false, 0, 64, 0}, {true, false, true, 1, 12, 17},
    {true, true, false, 1, 0, 0},    {true, false, false, -1, 8, 33}};
inline constexpr int Count = sizeof(Frames) / sizeof(Frames[0]);
inline QByteArray payload(const Frame &f) {
    QByteArray out;
    for (int i = 0; i < f.length; ++i)
        out += char(f.first + i);
    return out;
}
inline QByteArray native(bool legacy) {
    QJsonObject head{{"type", "radardesk"}, {"schema", legacy ? 1 : 2}, {"source", "mock"}};
    QByteArray body;
    for (int i = 0; i < Count; ++i) {
        const auto &f = Frames[i];
        const auto s = QString::number(i + 1), t = QString::number((i + 1) * 1000000LL);
        QJsonObject e{{"type", "event"},
                      {"seq", s},
                      {"monoNs", t},
                      {"channel", "CAN0"},
                      {"serial", false},
                      {"tx", false},
                      {"id", 0x321},
                      {"fd", f.fd},
                      {"extended", f.extended},
                      {"brs", f.brs},
                      {"data64", QString::fromLatin1(payload(f).toBase64())},
                      {"note", "OFFLINE SYNTHETIC FLAG FIELD"}};
        if (!legacy) {
            e["captureMonoNs"] = t;
            e["deviceTimestampNs"] = "-1";
            e["sourceKey"] = "synthetic/flag/rx";
            e["sourceSeq"] = s;
            e["epoch"] = "1";
            e["txOwner"] = "0";
        }
        if (f.esi >= 0)
            e["esi"] = bool(f.esi);
        body += bookmark_identity_fixture::line(e);
    }
    auto result = bookmark_identity_fixture::line(head) + body;
    if (!legacy)
        result += bookmark_identity_fixture::line(
            {{"type", "footer"},
             {"count", QString::number(Count)},
             {"dropped", "0"},
             {"sha256",
              QString::fromLatin1(QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex())}});
    return result;
}
inline QByteArray asc() {
    QByteArray out = "base hex timestamps absolute\n";
    for (int i = 0; i < Count; ++i) {
        const auto &f = Frames[i];
        const QByteArray t = "0.00" + QByteArray::number(i + 1) + "000000 ", id = f.extended ? "321x" : "321",
                         hex = payload(f).toHex(' ').toUpper();
        const auto code = QByteArray::number(dlcForLen(f.length), 16);
        if (!f.fd) {
            out += t + "1 " + id + " Rx d " + code + (hex.isEmpty() ? "" : " ") + hex + "\n";
            continue;
        }
        const int esi = f.esi > 0; // ASC requires explicit 0/1, unlike native historical JSONL.
        const auto flags = QByteArray::number(0x1000 + (f.brs ? 0x2000 : 0) + (esi ? 0x4000 : 0), 16);
        out += t + "CANFD 1 Rx " + id + " " + QByteArray::number(f.brs) + " " + QByteArray::number(esi) +
               " " + code + " " + QByteArray::number(f.length) + (hex.isEmpty() ? "" : " ") + hex + " 0 0 " +
               flags + " 0 0 0 0 0\n";
    }
    return out;
}
inline QByteArray dbc() {
    return "BO_ 801 NormalFrame: 2 Bench\n SG_ Reading : 0|8@1+ (1,0) [0|255] \"unit\" Bench\n"
           "BO_ 2147484449 ExtendedFrame: 2 Bench\n SG_ Reading : 0|8@1+ (10,0) [0|2550] \"unit\" Bench\n";
}
} // namespace rd::rx_flag_fixture
