// SPDX-License-Identifier: MIT
#pragma once
#include <QHashFunctions>
#include <QString>
#include <QtGlobal>
#include <bitset>
#include <cstddef>

namespace rd::replay_search_acceleration {
// Fixed, preregistered eligibility for the experimental route. Never use
// these performance heuristics as evidence of original archive integrity.
inline constexpr qint64 MinNativeBytes = 64LL * 1024 * 1024;
inline constexpr quint64 MinRangeRows = 65536;
inline constexpr quint64 MinNegativeRows = 32768;

inline constexpr bool eligibleNative(int schema, qint64 bytes) {
    return (schema == 1 || schema == 2) && bytes >= MinNativeBytes;
}
inline constexpr bool eligibleRange(quint64 rows) {
    return rows >= MinRangeRows;
}
inline constexpr bool worthwhileCoverage(quint64 rangeRows, quint64 certainlyNegativeRows) {
    return eligibleRange(rangeRows) && certainlyNegativeRows <= rangeRows &&
           certainlyNegativeRows >= MinNegativeRows &&
           certainlyNegativeRows >= rangeRows - certainlyNegativeRows; // at least half
}

// A fixed-size conservative summary, not a postings list. Only set bits
// from a fully validated native CAN row. A missing bit implies no matching
// exact channel/ID/IDE; a present bit can collide, never proves a match.
// Payload and all metadata still require the original exact predicate.
class CanFingerprint {
  public:
    static std::size_t keyHash(const QString &channel, quint32 id, bool extended) {
        // Valid native/queried CAN IDs occupy bits 0..28. The caller has
        // already validated CAN0/CAN1 and the standard/extended ID range.
        const quint32 key = id | (quint32(extended) << 29) |
                            (quint32(channel == QStringLiteral("CAN1")) << 30);
        return qHash(key, 0);
    }
    void observe(const QString &channel, quint32 id, bool extended) {
        const auto hash = keyHash(channel, id, extended);
        keys_.set(hash % Bits);
        keys_.set((hash / Bits) % Bits);
    }
    bool mayContain(std::size_t hash) const {
        return keys_.test(hash % Bits) && keys_.test((hash / Bits) % Bits);
    }

  private:
    static constexpr std::size_t Bits = 512;
    std::bitset<Bits> keys_;
};
} // namespace rd::replay_search_acceleration
