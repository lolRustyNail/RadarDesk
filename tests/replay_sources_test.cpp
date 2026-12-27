// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "dbc/dbc_start_provenance.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <cstdio>
using namespace rd;
namespace {
int failures = 0;
void check(bool pass, const char *label) {
    std::fprintf(stderr, "%s %s\n", pass ? "PASS" : "FAIL", label);
    failures += !pass;
}
QByteArray line(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'; }
struct Row {
    QString channel;
    bool serial;
    QByteArray bytes = "x";
};
bool write(const QString &path, int n, const std::function<Row(int)> &row, QJsonObject profiles = {},
           int schema = 2, bool corruptFooter = false, QJsonObject metadata = {}) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly|QIODevice::Truncate)) return false;
    auto put = [&](const QByteArray &b) { return f.write(b) == b.size(); };
    metadata.insert("profiles", profiles);
    if (!put(line({{"type","radardesk"},{"source","mock"},{"schema",schema},
                   {"config",metadata}}))) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (int i=0;i<n;++i) {
        const auto r = row(i);
        auto s=QString::number(i+1);
        QJsonObject e{{"type","event"},{"channel",r.channel},{"seq",s},{"monoNs",s},{"note","fixture"},
                      {"data64",QString::fromLatin1(r.bytes.toBase64())},{"serial",r.serial},{"tx",false},
                      {"sourceKey","fixture"},{"sourceSeq",s},{"captureMonoNs",s},{"deviceTimestampNs","-1"},
                      {"epoch","1"},{"txOwner","0"}};
        if (!r.serial) {
            e["id"]=123; e["extended"]=false; e["fd"]=false; e["brs"]=false;
        }
        auto b=line(e);
        if (!put(b)) return false;
        hash.addData(b);
    }
    if (schema==2&&!put(line({{"type","footer"},{"count",QString::number(n)},{"dropped","0"},
                        {"sha256",corruptFooter?"bad":QString::fromLatin1(hash.result().toHex())}}))) return false;
    return f.flush();
}
QByteArray digest(const QString &p) {
    QFile f(p); QCryptographicHash h(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly)&&h.addData(&f)?h.result():QByteArray{};
}
}
int main(int argc, char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir dir;
    if (!dir.isValid()) return 2;
    const auto path=dir.filePath("long.jsonl"), second=dir.filePath("other.jsonl");
    EventHub h; h.setMockAllowed(false);
    QString error;
    const QJsonObject profiles{{"u",QJsonObject{{"channel","COM77"}}},
        {"z",QJsonObject{{"channel","COM7"}}},{"logDock",QJsonObject{{"channel","CAN1"}}},
        {"unknown",QJsonObject{{"channel","bogus-profile"}}},{"contradictory",QJsonObject{{"rx","0x123"},{"channel","COM66"}}}};
    auto row=[](int i)->Row {
        if(i==0)return {"COM7",true};
        if(i==1)return {"CAN0",true}; // spelling collides intentionally, media types must not
        if(i==25004)return {"SERIAL:COM9",true};
        return {"CAN0",false, {}}; // a zero-DLC CAN frame is still a frame
    };
    DbcDatabase recordedDb, changedDb;
    const QString definitionText = "BO_ 123 ArchiveFixture: 1 DBG\n SG_ Value : 0|8@1+ (1,0) [0|255] \"\" DBG\n";
    auto changedText = definitionText;
    changedText.replace("(1,0)", "(2,0)");
    if (!recordedDb.loadText(definitionText, &error) || !changedDb.loadText(changedText, &error)) return 2;
    const DbcStartMappings start{{dbcStartFingerprint(&recordedDb), dbcStartFingerprint(nullptr)}};
    const auto provenance = writeDbcStartMappings(start);
    if(!write(path,25005,row,profiles,2,false,{{"dbcProvenanceAtStart",provenance}})||
       !h.loadReplay(path,&error))return 2;
    const auto unchanged=digest(path);
    const QStringList uart{"CAN0","COM7","SERIAL:COM9"};
    auto correct=[&]{const auto s=h.replaySources();return s.can==QStringList{"CAN0"}&&s.uart==uart&&
        s.declaredUartOnly==QStringList{"COM77"}&&s.declaredCanOnly==QStringList{"CAN1"}&&!s.uartLimited;};
    const auto provenanceCorrect=[&]{
        const auto maps=readDbcStartMappings(h.replayConfig());
        return h.replayArchive() && maps==start &&
            h.replayConfig().value("dbcProvenanceAtStart")==QJsonValue(provenance) &&
            compareDbcStart(maps[0],dbcStartFingerprint(&recordedDb))==DbcStartComparison::SameDefinition &&
            compareDbcStart(maps[0],dbcStartFingerprint(&changedDb))==DbcStartComparison::Different &&
            compareDbcStart(maps[1],dbcStartFingerprint(nullptr))==DbcStartComparison::BothUnmapped;
    };
    check(provenanceCorrect(),"long validated archive retains exact typed DBC start metadata independently of the source manifest");
    check(!unchanged.isEmpty()&&correct()&&h.snapshot().size()==25000&&h.snapshot().front().seq==6,
          "EOF excludes first UART rows from history, not from typed, sorted whole-archive choices");
    for(qint64 pos:{0,12000,25004,0}){
        h.seekReplay(pos);check(correct(),"seek never changes source evidence");
        check(provenanceCorrect(),"seek keeps the same archive start fingerprints");
    }
    check(h.snapshot().size()==1&&h.snapshot().front().channel=="COM7"&&h.snapshot().front().data=="x",
          "early exact serial raw event remains reachable");
    const auto originalArchive=h.replayArchive();
    const auto oldSeek=EventHub::prepareReplaySeek(originalArchive,0,&error);
    check(!EventHub::prepareReplay(path,&error,[]{return true;})&&correct()&&provenanceCorrect(),
          "cancel does not publish partial source list or provenance");
    auto onlyCan=[](int)->Row{return {"CAN1",false};};
    check(write(second,1,onlyCan,{},2,true)&&!h.loadReplay(second,&error)&&correct()&&provenanceCorrect(),
          "incorrect strict footer leaves prior archive and sources intact");
    check(write(second,2,[](int i)->Row{return i?Row{"BAD",false}:Row{"COM8",true};})&&
          !h.loadReplay(second,&error)&&correct()&&provenanceCorrect(),
          "invalid final event cannot publish preceding provisional sources or replace provenance");
    check(write(second,1,onlyCan)&&h.loadReplay(second,&error)&&h.replaySources().can==QStringList{"CAN1"}&&
          h.replaySources().uart.isEmpty(),"pure CAN1 archive replaces old sources without phantom CAN0");
    check(readDbcStartMappings(h.replayConfig())==DbcStartMappings{},
          "schema-2 recording without start provenance does not inherit old fingerprints");
    check(!h.applyPreparedReplaySeek(oldSeek,&error),"stale prepared seek rejected");
    h.rejectPreparedReplayRead(originalArchive,"late failure");
    check(h.replaySources().can==QStringList{"CAN1"},"late read failure cannot clear replacement manifest");
    h.rejectPreparedReplayRead(h.replayArchive(),"synthetic invalidation");
    check(h.replayMode()&&!h.txArmed()&&h.replaySources().can.isEmpty(),"invalidated archive has no sources, TX stays locked");
    check(write(second,0,onlyCan,profiles)&&h.loadReplay(second,&error)&&h.replaySources().can.isEmpty()&&
          h.replaySources().uart.isEmpty()&&h.replaySources().declaredUartOnly==QStringList({"COM7","COM77"}),
          "empty validated file with configured hints has no observed source");
    auto onlyUart=[](int i)->Row{return i?Row{"COM2",true,{}}:Row{"COM1",true};};
    check(write(second,2,onlyUart,{},1)&&h.loadReplay(second,&error)&&
          h.replaySources().uart==QStringList{"COM1"}&&h.replaySources().can.isEmpty(),
          "legacy pure serial replay remains compatible; zero-byte placeholder is not traffic");
    check(readDbcStartMappings(h.replayConfig())==DbcStartMappings{},
          "legacy schema-1 recording without start provenance remains unknown");
    auto unsupported=provenance;
    unsupported["algorithm"]="unsupported-synthetic-v2";
    check(write(second,1,onlyCan,{},2,false,{{"dbcProvenanceAtStart",unsupported}})&&
          h.loadReplay(second,&error)&&h.replaySources().can==QStringList{"CAN1"}&&
          readDbcStartMappings(h.replayConfig())==DbcStartMappings{}&&!h.txArmed(),
          "unsupported provenance does not disable strict replay or infer a mapping");
    const int limit=ReplaySources::MaxUartAliases;
    auto many=[&](int i)->Row{ return i<=limit?Row{"COM"+QString::number(i),true}:Row{"bad\nalias",true}; };
    QJsonObject hints;
    hints["overflow"]=QJsonObject{{"channel","COM"+QString::number(limit)}};
    for(int i=0;i<80;++i)hints["z"+QString::number(i)]=QJsonObject{{"channel","COM"+QString::number(300+i)}};
    check(write(second,limit,many)&&h.loadReplay(second,&error)&&h.replaySources().uart.size()==limit&&
          !h.replaySources().uartLimited,"exact distinct-channel limit is not truncation");
    check(write(second,limit+2,many,hints)&&h.loadReplay(second,&error),"overflow does not invalidate a valid file");
    const auto limited=h.replaySources();
    check(limited.uart.size()==limit&&limited.uartLimited&&limited.uartUnselectable&&limited.uartHintsLimited&&
          !limited.declaredUartOnly.contains("COM"+QString::number(limit))&&
          limited.declaredUartOnly.size()<ReplaySources::MaxProfileHints,"bounded names and hints; overflow observation never called absent");
    h.leaveReplay();
    check(h.replaySources().uart.isEmpty()&&!h.txArmed()&&!h.externalCanActive()&&!h.isMockRunning()&&
          readDbcStartMappings(h.replayConfig())==DbcStartMappings{}&&
          unchanged==digest(path),"leaving replay clears manifest and provenance, preserves bytes and starts no device");
    return failures?1:0;
}
