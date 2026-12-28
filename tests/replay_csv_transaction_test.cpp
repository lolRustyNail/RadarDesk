// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "tests/archive_find_fixture.h"
#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QDebug>
#include <atomic>
#include <array>
#include <thread>
using namespace rd;
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    using namespace archive_find_fixture;
    QTemporaryDir dir;
    QString why;
    const auto source = dir.filePath("source.jsonl");
    if (!dir.isValid() || !writeMixed(source))
        return 1;
    const auto before = hashFile(source);
    const auto archive = EventHub::prepareReplay(source, &why);
    if (!archive)
        return 2;
    int failures = 0;
    const auto check = [&](bool ok, const char *m) {
        qInfo() << (ok ? "PASS" : "FAIL") << m;
        failures += !ok;
    };
    const auto target = dir.filePath("contended.csv");
    {
        QTemporaryFile stage;
        if (!EventHub::beginReplayCsv(target, stage, &why))
            return 3;
        bool request = false;
        const auto cancelled = EventHub::writeReplayCsv(
            archive, stage.handle(), &why, [&] { return request; },
            [&](qint64 done, qint64) {
                if (done >= 512)
                    request = true;
            });
        check(!cancelled && !why.isEmpty() && !QFileInfo::exists(target),
              "cancel after a verified block does not expose the partial file");
    }
    {
        QTemporaryFile stage;
        if (!EventHub::beginReplayCsv(target, stage, &why))
            return 3;
        bool request = false;
        const auto ok = EventHub::writeReplayCsv(
            archive, stage.handle(), &why, [&] { return request; },
            [&](qint64 done, qint64 total) {
                if (done == total)
                    request = true;
            });
        check(!ok && !why.isEmpty() && !QFileInfo::exists(target),
              "cancellation on final progress wins over publication");
    }
    struct Race {
        bool prepared = false, published = false, progress = true;
        int calls = 0;
        qint64 prior = -1;
    };
    std::array<Race, 2> results{};
    std::atomic<int> ready{0};
    auto run = [&](int i) {
        QTemporaryFile stage;
        QString error;
        auto &r = results[i];
        r.prepared =
            EventHub::beginReplayCsv(target, stage, &error) &&
            EventHub::writeReplayCsv(archive, stage.handle(), &error, {}, [&](qint64 done, qint64 total) {
                r.progress &= total == Count && done > r.prior && done <= total;
                ++r.calls;
                r.prior = done;
            });
        ready.fetch_add(1);
        while (ready.load() < 2)
            std::this_thread::yield();
        r.published = r.prepared && EventHub::publishReplayCsv(stage, target, &error);
    };
    std::thread a(run, 0), b(run, 1);
    a.join();
    b.join();
    check(results[0].prepared && results[1].prepared && results[0].published != results[1].published &&
              hashFile(target).toHex() ==
                  QByteArrayLiteral("a825e6226d809033ab365ef0282d0ad31138bb0791d7168ec6e332916a609409"),
          "two independently prepared writers race for a new path: exactly one complete legacy CSV wins");
    for (auto &r : results)
        check(r.progress && r.prior == Count && r.calls == 2 + Count / 512,
              "row progress monotonic, bounded and complete");
    QTemporaryFile existing, remote;
    check(!EventHub::beginReplayCsv(target, existing, &why) &&
              !EventHub::beginReplayCsv("//invalid/path.csv", remote, &why),
          "existing target and non-local target are refused");
#ifdef Q_OS_UNIX
    QFile full(QStringLiteral("/dev/full"));
    if (full.open(QIODevice::WriteOnly))
        check(!EventHub::writeReplayCsv(archive, full.handle(), &why) && !why.isEmpty(),
              "output I/O failure propagates");
#endif
    QDir files(dir.path());
    check(files.entryList({".radardesk-csv-*"}, QDir::Files | QDir::Hidden | QDir::System).isEmpty() &&
              hashFile(source) == before,
          "no private staging residue; source unchanged");
    // Independent tiny legacy input checks embedded punctuation and spreadsheet-safe notes, including CRLF.
    const auto csv = dir.filePath("formula.csv"), tiny = dir.filePath("formula.jsonl");
    QFile f(tiny);
    const auto note = QStringLiteral("\t=1+1,\"离线\"");
    const auto evt = line({{"type", "event"},
                           {"seq", "1"},
                           {"monoNs", "1"},
                           {"channel", "CAN0"},
                           {"serial", true},
                           {"tx", false},
                           {"data64", "QWI="},
                           {"note", note}});
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        f.write(line({{"type", "radardesk"}, {"schema", 1}, {"source", "mock"}})) < 0 ||
        f.write(evt) != evt.size())
        return 4;
    f.close();
    EventHub h;
    QFile output(csv);
    const bool exported =
        h.loadReplay(tiny, &why) && h.exportCsv(csv, &why) && output.open(QIODevice::ReadOnly);
    const auto bytes = output.readAll();
    check(exported && bytes.contains(QStringLiteral("\"'\t=1+1,\"\"离线\"\"\"").toUtf8()) &&
              bytes.endsWith("\r\n"),
          "formula-like note receives apostrophe, quotes escape exactly and CRLF remains");
    return failures ? 1 : 0;
}
