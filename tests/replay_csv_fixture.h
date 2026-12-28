// SPDX-License-Identifier: MIT
#pragma once
#include <QFile>
namespace rd::replay_csv_fixture {
constexpr int AscCount = 33017;
inline bool writeAsc(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly) || f.write("base hex timestamps absolute\n") != 29)
        return false;
    for (int i = 0; i < AscCount; ++i) {
        const auto row =
            QByteArray("0.") + QByteArray::number(i).rightJustified(6, '0') +
            ((i % 2) ? " CANFD 2 Tx 123 1 1 9 12 00 01 02 03 04 05 06 07 08 09 0A 0B 0 0 7000 0 0 0 0 0\n"
                     : " 1 123x Rx d 2 0A FF\n");
        if (f.write(row) != row.size())
            return false;
    }
    return f.flush();
}
inline const QByteArray AscCsvDigest("bfd35356b8183f746cc28d7f702e6ffb46c8cc39ddf9d7511889dfa4f5e6b625");
} // namespace rd::replay_csv_fixture
