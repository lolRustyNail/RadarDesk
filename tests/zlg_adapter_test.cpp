// SPDX-License-Identifier: MIT
#include "drivers/zlg_rx_policy.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QQueue>
#include <QtEndian>
#include <limits>
#include <cstdio>
using namespace rd;
using namespace rd::drivers;
using namespace rd::drivers::zlg;
namespace {
int failures = 0;
void check(bool ok, const char *name) {
    std::fprintf(stderr, "%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++failures;
}
struct FakeCalls final : Calls {
    QStringList log;
    QString failAt;
    bool device = false, onlineValue = true, merged = false;
    bool invalidCapture = false, overReturn = false, mismatchCount = false;
    bool channels[2]{};
    quint64 transmitCount = 1;
    qint64 transmitTime = 987654321;
    QVector<CanPacket> transmitted;
    QQueue<ReceivedRecord> queue[2][2];
    bool step(QString stage, QString *error) {
        log.append(stage);
        if (stage == failAt) {
            if (error)
                *error = QStringLiteral("FAKE fault: ") + stage;
            return false;
        }
        return true;
    }
    bool load(const QString &, QString *description, QString *error) override {
        if (description)
            *description = "FAKE SDK — no vendor execution";
        return step("load", error);
    }
    bool openDevice(unsigned model, unsigned index, unsigned reserved, QString *error) override {
        if (!step(QString("open:%1:%2:%3").arg(model).arg(index).arg(reserved), error))
            return false;
        device = true;
        return true;
    }
    bool deviceInfo(unsigned *n, QString *description, QString *error) override {
        if (n)
            *n = 2;
        if (description)
            *description = "FAKE 200U";
        return step("info", error);
    }
    bool online(QString *error) override {
        if (!step("online", error))
            return false;
        if (!onlineValue && error)
            *error = "FAKE offline";
        return onlineValue;
    }
    bool setProperty(const QByteArray &path, const QByteArray &value, QString *error) override {
        return step("set:" + QString::fromLatin1(path) + "=" + QString::fromLatin1(value), error);
    }
    bool mergeDisabled(const QByteArray &path, QString *error) override {
        if (!step("merge:" + QString::fromLatin1(path), error))
            return false;
        if (merged && error)
            *error = "FAKE merge enabled";
        return !merged;
    }
    bool init(int i, unsigned type, unsigned mode, QString *error) override {
        if (!step(QString("init:%1:%2:%3").arg(i).arg(type).arg(mode), error))
            return false;
        channels[i] = true;
        return true;
    }
    bool start(int i, QString *error) override {
        return step(QString("start:%1").arg(i), error);
    }
    bool available(int i, bool fd, quint64 *n, QString *error) override {
        *n = quint64(queue[i][fd ? 1 : 0].size());
        return step(QString("count:%1:%2").arg(i).arg(fd), error);
    }
    bool receive(int i, bool fd, int max, int wait, ReceiveResult *out, QString *error) override {
        if (!step(QString("recv:%1:%2:%3:%4").arg(i).arg(fd).arg(max).arg(wait), error))
            return false;
        auto &q = queue[i][fd ? 1 : 0];
        while (!q.isEmpty() && out->records.size() < max)
            out->records.append(q.dequeue());
        out->captureSteadyNs = invalidCapture ? -1 : 123456789;
        out->returned = overReturn      ? quint64(max + 1)
                        : mismatchCount ? quint64(out->records.size() + 1)
                                        : quint64(out->records.size());
        return true;
    }
    bool transmitOne(int i, const CanPacket &packet, TransmitResult *out, QString *error) override {
        transmitted.append(packet);
        out->returned = transmitCount;
        out->captureSteadyNs = transmitTime;
        return step(QString("tx:%1").arg(i), error);
    }
    bool reset(int i, QString *error) override {
        channels[i] = false;
        return step(QString("reset:%1").arg(i), error);
    }
    bool closeDevice(QString *error) override {
        device = false;
        return step("close", error);
    }
};
struct Harness {
    FakeCalls *fake;
    std::unique_ptr<ICanRxBackend> backend;
    Harness() {
        auto p = std::make_unique<FakeCalls>();
        fake = p.get();
        backend = makeRxPolicy(std::move(p));
    }
};
CanRxConfig config() {
    CanRxConfig c;
    c.sdkLibraryPath = QDir::root().filePath("synthetic/zlgcan.dll");
    c.deviceIndex = 2;
    c.channels = {{0, 500000, 2000000, false, RxTermination::Preserve},
                  {1, 250000, 4000000, true, RxTermination::Disable}};
    return c;
}
ReceivedRecord raw(quint32 id, int size = 8, quint64 us = 123) {
    ReceivedRecord r;
    r.id = id;
    r.length = unsigned(size);
    r.bytes = QByteArray(size, char(id));
    r.timestampUs = us;
    return r;
}
QStringList setupExpected() {
    return {"load",
            "open:41:2:0",
            "info",
            "online",
            "set:0/canfd_standard=0",
            "set:0/canfd_abit_baud_rate=500000",
            "set:0/canfd_dbit_baud_rate=2000000",
            "init:0:1:1",
            "set:1/canfd_standard=1",
            "set:1/canfd_abit_baud_rate=250000",
            "set:1/canfd_dbit_baud_rate=4000000",
            "init:1:1:1",
            "set:1/initenal_resistance=0",
            "set:0/set_device_recv_merge=0",
            "merge:0/get_device_recv_merge/1",
            "start:0",
            "start:1"};
}
bool writeFakePe(const QString &path, quint16 machine) {
    QByteArray bytes(512, 0);
    bytes[0] = 'M';
    bytes[1] = 'Z';
    qToLittleEndian<quint32>(128, reinterpret_cast<uchar *>(bytes.data() + 60));
    bytes[128] = 'P';
    bytes[129] = 'E';
    qToLittleEndian(machine, reinterpret_cast<uchar *>(bytes.data() + 132));
    qToLittleEndian<quint16>(0x2000, reinterpret_cast<uchar *>(bytes.data() + 150));
    qToLittleEndian<quint16>(0x20b, reinterpret_cast<uchar *>(bytes.data() + 152));
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size();
}
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QString error, detail;
    CanRxOpenInfo info;
    const auto base = config();
    check(validateCanRxConfig(base, &error), "documented dual-channel configuration");
    auto bad = base;
    bad.channels.append(bad.channels[0]);
    check(!validateCanRxConfig(bad, &error), "too many channels");
    bad = base;
    bad.channels[1].index = 0;
    check(!validateCanRxConfig(bad, &error), "duplicate channel rejected");
    bad = base;
    bad.channels[0].arbitrationBps = 12345;
    check(!validateCanRxConfig(bad, &error), "unknown arbitration rate rejected");
    bad = base;
    bad.channels[0].dataBps = 8000000;
    check(!validateCanRxConfig(bad, &error), "undocumented data rate rejected");
    bad = base;
    bad.sdkLibraryPath = "zlgcan.dll";
    check(!validateCanRxConfig(bad, &error), "relative SDK path rejected");
    bad = base;
    bad.channels[0].termination = static_cast<RxTermination>(90);
    check(!validateCanRxConfig(bad, &error), "invalid resistance selection rejected");
    {
        auto factory = createZlgRxBackend(); // construction is file/device inert
        check(bool(factory) == zlgBackendBuilt(),
              "factory capability matches build, absent backend never substitutes fake");
    }
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    const QString bogus = temp.filePath("zlgcan.dll");
    check(writeFakePe(bogus, 0x14c) && !inspectZlgSdk(bogus, &detail, &error) && error.contains("x64"),
          "file-only PE machine check rejects x86");
    check(writeFakePe(bogus, 0x8664) && !inspectZlgSdk(bogus, &detail, &error) &&
              error.contains("fingerprint"),
          "valid-looking untrusted x64 DLL rejected by exact hash");
    const QString privateSdk = qEnvironmentVariable("RD_TEST_ZLG_SDK");
    if (!privateSdk.isEmpty()) {
        const bool verified =
            inspectZlgSdk(privateSdk, &detail, &error) && detail.contains("inspection only");
        if (!verified)
            std::fprintf(stderr, "probe: %s\n", error.toUtf8().constData());
        check(verified, "privately supplied exact official SDK fingerprint and sibling checks, no execution");
        const QString deployed = temp.filePath("isolated/zlgcan.dll");
        const QDir source(QFileInfo(privateSdk).absolutePath()), dest(QFileInfo(deployed).absolutePath());
        bool copiedAll=true;
        const QStringList files{
            QStringLiteral("zlgcan.dll"),
            QStringLiteral("kerneldlls/USBCANFD.dll"),
            QStringLiteral("kerneldlls/dll_cfg.ini"),
            QStringLiteral("kerneldlls/devices_property/can.xml"),
            QStringLiteral("kerneldlls/devices_property/default/can.xml"),
            QStringLiteral("kerneldlls/devices_property/usbcanfd-200u.xml"),
            QStringLiteral("kerneldlls/devices_property/default/usbcanfd-200u.xml"),
            QStringLiteral("kerneldlls/devices_property/device_locale_strings.xml"),
            QStringLiteral("kerneldlls/devices_property/default/device_locale_strings.xml")
        };
        for(const auto &name:files){
            const QString target=dest.filePath(name);
            copiedAll = QDir().mkpath(QFileInfo(target).absolutePath()) &&
                        QFile::copy(source.filePath(name),target) && copiedAll;
        }
        check(copiedAll && inspectZlgDeployment(deployed,&detail,&error),
              "exact 200U app-local tree passes inspection without loading");
        if (!copiedAll) return 1;
        const QString statePath = dest.filePath("kerneldlls/devices_property/candtu.ini");
        const auto writeState = [](const QString &path, const QByteArray &data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                   file.write(data) == data.size() && file.flush();
        };
        for (const auto &name : {QStringLiteral("kerneldlls/devices_property/can.xml"),
                                 QStringLiteral("kerneldlls/devices_property/default/can.xml")}) {
            const auto path = dest.filePath(name);
            check(QFile::remove(path) && !inspectZlgDeployment(deployed, &detail, &error) &&
                      error.contains("can.xml"), "missing device property index blocks connection");
            check(writeState(path, "<info/>") && !inspectZlgDeployment(deployed, &detail, &error) &&
                      error.contains("fingerprint"), "untrusted device property index rejected");
            if (!QFile::remove(path) || !QFile::copy(source.filePath(name), path)) return 1;
        }
        const QString model = dest.filePath("kerneldlls/devices_property/usbcanfd-200u.xml");
        const QString original = dest.filePath("kerneldlls/devices_property/default/usbcanfd-200u.xml");
        QFile xml(original);
        if (!xml.open(QIODevice::ReadOnly)) return 1;
        const QByteArray bytes = xml.readAll();
        xml.close();
        const auto rewritten = QByteArray(bytes).replace("\r\n", "\n");
        check(bytes != rewritten && writeState(model, rewritten) &&
                  inspectZlgDeployment(deployed, &detail, &error), "exact SDK LF rewrite allows reconnect");
        auto timing = rewritten;
        timing.replace("<value>500000</value>", "<value>250000</value>");
        timing.replace("<value>2000000</value>", "<value>1000000</value>");
        check(timing != rewritten && writeState(model, timing) &&
                  inspectZlgDeployment(deployed, &detail, &error) && !inspectZlgSdk(deployed, &detail, &error),
              "SDK timing changes accepted only for the working copy of an installed device");
        for (const auto &badRate : {QByteArray("0"), QByteArray("123456"), QByteArray("+250000"),
                                    QByteArray("0250000"), QByteArray("250000</value><value>500000")}) {
            auto changed = timing;
            changed.replace("<value>250000</value>", "<value>" + badRate + "</value>");
            check(writeState(model, changed) && !inspectZlgDeployment(deployed, &detail, &error),
                  "invalid rate or injected markup rejected");
        }
        auto other = timing;
        other.replace("flag=\"0x0046\"", "flag=\"0x0047\"");
        check(writeState(model, other) && !inspectZlgDeployment(deployed, &detail, &error),
              "model attributes cannot be changed alongside allowed timing values");
        if (!writeState(model, rewritten)) return 1;
        check(writeState(original, rewritten) && !inspectZlgDeployment(deployed, &detail, &error),
              "default model XML remains byte-pinned");
        check(writeState(original, bytes) && writeState(model, rewritten + " ") &&
                  !inspectZlgDeployment(deployed, &detail, &error), "other model XML changes rejected");
        if (!writeState(model, bytes)) return 1;
        const QByteArray ini("[CAN0]\r\nFltCNT=0\r\n[CAN1]\r\nFltCNT=0\r\n");
        check(writeState(statePath, {}) && inspectZlgDeployment(deployed,&detail,&error),
              "empty optional candtu.ini allows a second connection attempt");
        if (!error.isEmpty()) std::fprintf(stderr, "reconnect: %s\n", error.toUtf8().constData());
        check(writeState(statePath, ini) && inspectZlgDeployment(deployed,&detail,&error) &&
              inspectZlgDeployment(deployed,&detail,&error) && error.isEmpty(),
              "the shared deployment check accepts the exact runtime INI on repeated attempts");
        {
            QFile state(statePath);
            check(state.open(QIODevice::ReadOnly) && state.readAll() == ini,
                  "runtime INI is preserved byte for byte");
        }
        for (const auto &relative : {QStringLiteral("kerneldlls/candtu.ini"),
                                     QStringLiteral("kerneldlls/devices_property/default/candtu.ini"),
                                     QStringLiteral("kerneldlls/devices_property/other.ini"),
                                     QStringLiteral("kerneldlls/devices_property/candtu.ini.dll")}) {
            const auto name = dest.filePath(relative);
            const bool refused = writeState(name, ini) && !inspectZlgDeployment(deployed,&detail,&error) &&
                                 error.contains(relative);
            check(QFile::remove(name) && refused,
                  "other paths and extensions are still rejected alongside candtu.ini");
        }
        check(writeState(statePath, QByteArray::fromHex("fffe5b00430041004e0030005d000d000a00")) &&
              inspectZlgDeployment(deployed,&detail,&error), "Windows UTF-16LE runtime INI is recognized");
        check(writeState(statePath, QByteArray::fromHex("feff005b00430041004e0030005d000d000a")) &&
              inspectZlgDeployment(deployed,&detail,&error), "UTF-16BE BOM remains supported");
        check(writeState(statePath, QByteArray::fromHex("fffe5b")) &&
              !inspectZlgDeployment(deployed,&detail,&error), "truncated UTF-16 state fails closed");
        check(writeState(statePath, QByteArray(65537, 'x')) && !inspectZlgDeployment(deployed,&detail,&error),
              "oversized runtime data fails closed");
        check(writeState(statePath, QByteArray("a\0b",3)) && !inspectZlgDeployment(deployed,&detail,&error),
              "binary runtime data fails closed");
        check(writeState(statePath, QByteArray::fromHex("01027f")) && !inspectZlgDeployment(deployed,&detail,&error),
              "NUL-free binary control bytes also fail closed");
        check(writeState(statePath, QByteArray::fromHex("fffe0100")) && !inspectZlgDeployment(deployed,&detail,&error),
              "UTF-16 binary control data fails closed");
        const auto ansi = QByteArray("[CAN0]\r\nNote=") + QByteArray::fromHex("d6d0cec4") + "\r\n";
        check(writeState(statePath, ansi) && inspectZlgDeployment(deployed,&detail,&error),
              "local ANSI/GBK text remains eligible without enforcing UTF-8 or known section names");
        check(writeFakePe(statePath, 0x8664) && !inspectZlgDeployment(deployed,&detail,&error) &&
              error.contains("candtu.ini"), "a DLL renamed candtu.ini cannot use the runtime exception");
        check(QFile::remove(statePath) && QDir().mkdir(statePath) &&
              !inspectZlgDeployment(deployed,&detail,&error) && QDir().rmdir(statePath),
              "a directory named candtu.ini fails closed");
#ifndef Q_OS_WIN
        const QString externalIni = temp.filePath("external.ini");
        check(writeState(externalIni, ini) && QFile::link(externalIni, statePath) &&
              !inspectZlgDeployment(deployed,&detail,&error) && QFile::remove(statePath),
              "a symlink to otherwise valid runtime data fails closed");
#endif
        check(writeState(statePath, ini) && inspectZlgDeployment(deployed,&detail,&error),
              "restoring the ordinary runtime INI restores eligibility");
        QFile extra(dest.filePath("kerneldlls/unreviewed.dll"));
        const bool planted=extra.open(QIODevice::WriteOnly)&&extra.write("synthetic")==9;
        extra.close();
        check(planted && !inspectZlgDeployment(deployed,&detail,&error) && error.contains("Unexpected"),
              "unexpected plugin in a separately copied temp tree fails closed");
        check(extra.remove() && writeState(dest.filePath("kerneldlls/dll_cfg.ini"), ini) &&
              !inspectZlgDeployment(deployed,&detail,&error) && error.contains("fingerprint"),
              "runtime INI never exempts a modified plugin selector from fingerprint verification");
        const QString copied = temp.filePath("official-copy/zlgcan.dll");
        QDir().mkpath(QFileInfo(copied).absolutePath());
        check(QFile::copy(privateSdk, copied) && !inspectZlgSdk(copied, &detail, &error),
              "trusted primary alone rejected without matched sibling files");
    } else
        std::fprintf(stderr, "SKIP optional private SDK probe (no RD_TEST_ZLG_SDK)\n");
    {
        Harness h;
        check(h.backend->open(base, &info, &error) && info.sdkDescription.contains("FAKE"),
              "fake opens explicitly as fake");
        check(h.fake->log == setupExpected(),
              "exact model 41/index/reserved, pre-init properties, listen-only both channels, post-init "
              "explicit resistance, merge disabled before start");
        check(!h.backend->open(base, &info, &error), "double open rejected without reconnect");
        for (int ch = 0; ch < 2; ++ch)
            for (int fd = 0; fd < 2; ++fd)
                for (int i = 0; i < 8; ++i)
                    h.fake->queue[ch][fd].enqueue(raw(0x100 + ch * 2 + fd, fd ? 12 : 8));
        QVector<QString> observed;
        for (int i = 0; i < 8; ++i) {
            auto r = h.backend->readBatch(1);
            if (r.frames.size() == 1)
                observed.append(
                    QString("%1/%2").arg(r.frames.first().channel).arg(r.frames.first().packet.fd));
        }
        check(observed == QVector<QString>{"0/0", "0/1", "1/0", "1/1", "0/0", "0/1", "1/0", "1/1"},
              "round-robin fair across CAN/FD and channels at budget 1");
        auto batch = h.backend->readBatch(5);
        check(batch.frames.size() == 5 && !batch.fatal, "bounded batch exactly respects requested budget");
        bool nonblocking = true;
        for (const auto &call : h.fake->log)
            if (call.startsWith("recv:"))
                nonblocking &= call.endsWith(":0");
        check(nonblocking, "all fake receive requests use wait=0");
        check(h.backend->close(&error) &&
                  h.fake->log.mid(h.fake->log.size() - 3) == QStringList{"reset:1", "reset:0", "close"},
              "reverse reset then close");
        const int count = h.fake->log.size();
        check(h.backend->close(&error) && h.fake->log.size() == count, "close idempotent");
    }
    {
        Harness h;
        h.backend->open(base, &info, &error);
        for (int n = 0; n < 600; n++)
            h.fake->queue[0][0].enqueue(raw(0x321));
        const int before = h.fake->log.size();
        const auto out = h.backend->readBatch(5000);
        int visits = 0, reads = 0;
        for (const auto &op : h.fake->log.mid(before)) {
            visits += op.startsWith("count:");
            reads += op.startsWith("recv:");
        }
        check(!out.fatal && out.frames.size() <= 256 && out.frames.size() > 0 && visits <= 16 && reads <= 16,
              "hot sparse queue bounded by both total records and max SDK visits");
    }
    for (const auto &failure : QStringList{"open:41:2:0", "init:1:1:1", "set:1/initenal_resistance=0",
                                           "merge:0/get_device_recv_merge/1", "start:1"}) {
        Harness h;
        h.fake->failAt = failure;
        check(!h.backend->open(base, &info, &error) && !error.isEmpty() && !h.fake->device &&
                  !h.fake->channels[0] && !h.fake->channels[1],
              "failed open/config/init/start fully rolls back fake resources");
        const int before = h.fake->log.size();
        check(h.backend->close(&error) && h.fake->log.size() == before,
              "rolled-back close remains idempotent");
    }
    {
        Harness h;
        h.fake->merged = true;
        check(!h.backend->open(base, &info, &error) && !h.fake->log.contains("start:0"),
              "merge still enabled fails closed before any StartCAN");
    }
    {
        Harness h;
        h.backend->open(base, &info, &error);
        auto fd = raw(0x1abcdef, 12, 123456);
        fd.extended = true;
        fd.brs = true;
        fd.esi = true;
        h.fake->queue[1][1].enqueue(fd);
        auto classic = raw(0x321, 8, 7);
        h.fake->queue[0][0].enqueue(classic);
        auto rtr = raw(0x123);
        rtr.rtr = true;
        h.fake->queue[0][0].enqueue(rtr);
        auto err = raw(0x123);
        err.error = true;
        h.fake->queue[0][0].enqueue(err);
        auto echo = raw(0x123);
        echo.echo = true;
        h.fake->queue[1][1].enqueue(echo);
        auto unknown = raw(0x123);
        unknown.unknown = true;
        h.fake->queue[1][1].enqueue(unknown);
        h.fake->queue[0][0].enqueue(raw(0x800));     // invalid unextended ID
        h.fake->queue[0][0].enqueue(raw(0x123, 12)); // classic length
        h.fake->queue[1][1].enqueue(raw(0x123, 10)); // invalid FD length
        h.fake->queue[1][1].enqueue(
            raw(0x123, 12, std::numeric_limits<quint64>::max())); // timestamp overflow
        auto mismatch = raw(0x123, 12);
        mismatch.bytes.clear();
        h.fake->queue[1][1].enqueue(mismatch);
        auto out = h.backend->readBatch(32);
        check(out.frames.size() == 2 && out.unsupportedFrames == 4 && out.invalidFrames == 5 && !out.fatal,
              "count unsupported RTR/error/echo/unknown separately from invalid ID/length/timestamp/bytes");
        check(out.frames.size() == 2 && out.frames[0].channel == 0 && !out.frames[0].packet.fd &&
                  out.frames[0].packet.id == 0x321 && out.frames[0].deviceTimestampNs == 7000,
              "classic payload and timestamp conversion");
        check(out.frames.size() == 2 && out.frames[1].channel == 1 && out.frames[1].packet.fd &&
                  out.frames[1].packet.extended && out.frames[1].packet.brs && out.frames[1].packet.esi &&
                  out.frames[1].packet.id == 0x1abcdef && out.frames[1].packet.data == fd.bytes &&
                  out.frames[1].deviceTimestampNs == 123456000 && out.frames[1].captureSteadyNs == 123456789,
              "FD extended/BRS/ESI exact bytes and microseconds-to-ns");
        h.fake->onlineValue = false;
        out = h.backend->readBatch(5);
        check(out.fatal && !out.error.isEmpty() && !h.fake->device &&
                  h.fake->log.mid(h.fake->log.size() - 3) == QStringList{"reset:1", "reset:0", "close"},
              "fatal offline stops and closes without reconnect");
        const int before = h.fake->log.size();
        h.backend->readBatch(5);
        h.backend->close(nullptr);
        check(h.fake->log.size() == before, "no SDK calls after fatal stop");
    }
    for (int variant = 0; variant < 3; ++variant) {
        Harness h;
        h.backend->open(base, &info, &error);
        h.fake->queue[0][0].enqueue(raw(0x123));
        h.fake->overReturn = variant == 0;
        h.fake->mismatchCount = variant == 1;
        h.fake->invalidCapture = variant == 2;
        auto out = h.backend->readBatch(1);
        check(out.fatal && out.invalidFrames == 1 && out.frames.isEmpty() && !h.fake->device,
              "malformed vendor count/capture fatal without accepting frames");
    }
    {
        Harness h;
        h.backend->open(base, &info, &error);
        h.fake->failAt = "reset:1";
        check(!h.backend->close(&error) && !error.isEmpty() && !h.fake->device &&
                  h.fake->log.last() == "close",
              "reset error still releases remaining channel and device");
    }
    {
        Harness h;
        h.backend->open(base, &info, &error);
        h.fake->failAt = "close";
        h.fake->onlineValue = false;
        const auto fatal = h.backend->readBatch(8);
        const int calls = h.fake->log.size();
        check(fatal.fatal && !fatal.error.isEmpty() && !h.backend->close(&error) && !error.isEmpty() &&
                  h.fake->log.size() == calls,
              "fatal internal close failure remains quarantined on idempotent controller close");
        check(!h.backend->open(base, &info, &error) && h.fake->log.size() == calls,
              "quarantined fake policy cannot reopen after uncertain release");
    }
    // All active-mode requests below are directed exclusively to FakeCalls.
    auto active = base;
    active.mode = CanBusMode::ActiveBench;
    CanPacket testPacket;
    testPacket.id = 0x321;
    testPacket.fd = false;
    testPacket.data = QByteArray::fromHex("0123456789abcdef");
    {
        Harness h;
        check(!h.backend->setTransmitAuthorized(true, &error) &&
                  !h.backend->transmit(0, testPacket).accepted && h.fake->transmitted.isEmpty(),
              "closed backend cannot arm or transmit");
        check(h.backend->open(base, &info, &error) && !h.backend->setTransmitAuthorized(true, &error) &&
                  !h.backend->transmit(0, testPacket).accepted && h.fake->transmitted.isEmpty(),
              "listen-only cannot arm or transmit");
        h.backend->close(nullptr);
        check(h.backend->open(active, &info, &error) && h.fake->log.contains("init:0:1:0") &&
                  h.fake->log.contains("init:1:1:0"),
              "explicit ActiveBench selects official normal channel mode");
        check(!h.backend->transmit(0, testPacket).accepted && h.fake->transmitted.isEmpty(),
              "active open cannot implicitly arm");
        check(h.backend->setTransmitAuthorized(true, &error), "explicit active authorizes");
        auto tx = h.backend->transmit(0, testPacket);
        check(tx.accepted && !tx.fatal && tx.captureSteadyNs == h.fake->transmitTime &&
                  h.fake->transmitted.size() == 1 && h.fake->transmitted.first().data == testPacket.data &&
                  !h.fake->transmitted.first().fd && h.fake->log.last() == "tx:0",
              "one exact classic request accepted, host time only");
        auto fd = testPacket;
        fd.id = 0x1abcdef;
        fd.extended = fd.fd = fd.brs = true;
        fd.data = QByteArray::fromHex("0102030405060708090a0b0c");
        tx = h.backend->transmit(1, fd);
        check(tx.accepted && h.fake->transmitted.size() == 2 && h.fake->transmitted.last().id == fd.id &&
                  h.fake->transmitted.last().extended && h.fake->transmitted.last().brs &&
                  h.fake->transmitted.last().data == fd.data && h.fake->log.last() == "tx:1",
              "exact extended FD 12-byte BRS request accepted");
        check(!h.backend->transmit(2, fd).accepted && h.fake->transmitted.size() == 2,
              "unknown physical channel rejected without call");
        auto invalid = fd;
        invalid.esi = true;
        check(!h.backend->transmit(1, invalid).accepted && h.fake->transmitted.size() == 2,
              "TX ESI metadata rejected without call");
        invalid = fd;
        invalid.data.resize(10);
        check(!h.backend->transmit(1, invalid).accepted && h.fake->transmitted.size() == 2,
              "non-DLC FD byte length rejected without pad or call");
        invalid = fd;
        invalid.extended = false;
        check(!h.backend->transmit(1, invalid).accepted && h.fake->transmitted.size() == 2,
              "invalid standard ID rejected");
        invalid = testPacket;
        invalid.brs = true;
        check(!h.backend->transmit(0, invalid).accepted && h.fake->transmitted.size() == 2,
              "classic BRS rejected");
        check(h.backend->setTransmitAuthorized(false, &error) &&
                  !h.backend->transmit(0, testPacket).accepted && h.fake->transmitted.size() == 2,
              "disarm blocks subsequent request immediately");
        h.fake->queue[0][0].enqueue(raw(0x321));
        check(h.backend->readBatch(1).frames.size() == 1,
              "disarmed ActiveBench still receives independently");
        h.backend->setTransmitAuthorized(true, &error);
        h.backend->close(nullptr);
        check(h.backend->open(active, &info, &error) && !h.backend->transmit(0, testPacket).accepted &&
                  h.fake->transmitted.size() == 2,
              "open/reopen never carries session authorization");
    }
    {
        Harness h;
        auto one = active;
        one.channels.removeLast();
        check(h.backend->open(one, &info, &error) && h.backend->setTransmitAuthorized(true, &error) &&
                  !h.backend->transmit(1, testPacket).accepted && h.fake->transmitted.isEmpty(),
              "unconfigured physical channel rejected");
        h.fake->onlineValue = false;
        auto tx = h.backend->transmit(0, testPacket);
        check(!tx.accepted && tx.fatal && h.fake->transmitted.isEmpty() && !h.fake->device,
              "offline precheck revokes and releases without SDK TX");
    }
    for (int variant = 0; variant < 4; ++variant) {
        Harness h;
        h.backend->open(active, &info, &error);
        h.backend->setTransmitAuthorized(true, &error);
        if (variant == 0)
            h.fake->transmitCount = 0;
        if (variant == 1)
            h.fake->transmitCount = 2;
        if (variant == 2)
            h.fake->transmitTime = -1;
        if (variant == 3)
            h.fake->failAt = "tx:0";
        const auto tx = h.backend->transmit(0, testPacket);
        const auto calls = h.fake->log.size();
        check(!tx.accepted && tx.fatal && !tx.error.isEmpty() && h.fake->transmitted.size() == 1 &&
                  !h.fake->device && !h.backend->transmit(0, testPacket).accepted &&
                  h.fake->log.size() == calls,
              "ambiguous/failed single SDK request fatal, no retry or additional SDK call");
    }
    {
        Harness h;
        h.backend->open(active, &info, &error);
        h.backend->setTransmitAuthorized(true, &error);
        h.fake->transmitCount = 0;
        h.fake->failAt = "close";
        const auto tx = h.backend->transmit(0, testPacket);
        const auto count = h.fake->log.size();
        check(tx.fatal && !h.backend->close(&error) && !h.backend->open(active, &info, &error) &&
                  h.fake->log.size() == count,
              "TX failure with uncertain cleanup remains quarantined");
    }
    bad = base;
    bad.mode = static_cast<CanBusMode>(99);
    check(!validateCanRxConfig(bad, &error), "unknown operating mode rejected");
    return failures ? 1 : 0;
}
