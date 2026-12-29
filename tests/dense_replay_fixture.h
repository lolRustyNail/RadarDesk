// SPDX-License-Identifier: MIT
#pragma once
#include "tests/archive_find_fixture.h"
#include "core/engine.h"

namespace rd::dense_replay_fixture {
namespace af = archive_find_fixture;
inline constexpr int Dense=30000, Count=Dense+2;
inline constexpr qint64 FirstNs=1000000, ClusterNs=1001000, LastNs=2001000000;
enum class Timeline { TrailingTime, FinalCluster, Static };
inline quint64 seq(int i) { return af::seq(i); }
inline qint64 stamp(int i,Timeline mode) {
    if(mode==Timeline::Static)return ClusterNs;
    return i==0?FirstNs:i==Count-1&&mode==Timeline::TrailingTime?LastNs:ClusterNs;
}
inline quint32 id(int i) { return i==1?0x456:0x400+(i%4); }
inline QByteArray data(int i) { return QByteArray(1,char(i==1?0x5A:i%256)); }
inline bool write(const QString &path,Timeline mode=Timeline::TrailingTime) {
    QFile file(path);
    if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly))return false;
    const auto header=af::line({{"type","radardesk"},{"schema",2},{"source","mock"}});
    if(file.write(header)!=header.size())return false;
    QCryptographicHash checksum(QCryptographicHash::Sha256);
    for(int i=0;i<Count;++i){
        auto row=af::event(i);
        const auto ns=QString::number(stamp(i,mode));
        row["monoNs"]=ns;row["captureMonoNs"]=ns;
        row["serial"]=false;row["tx"]=false;row["fd"]=false;row["brs"]=false;row["extended"]=false;
        row["channel"]="CAN0";row["id"]=int(id(i));
        row["data64"]=QString::fromLatin1(data(i).toBase64());
        const auto bytes=af::line(row);
        if(file.write(bytes)!=bytes.size())return false;
        checksum.addData(bytes);
    }
    const auto footer=af::line({{"type","footer"},{"count",QString::number(Count)},{"dropped","0"},
                              {"sha256",QString::fromLatin1(checksum.result().toHex())}});
    return file.write(footer)==footer.size()&&file.flush();
}
inline bool matches(const RawEvent &event,int i,Timeline mode) {
    return event.seq==seq(i)&&event.monoNs==stamp(i,mode)&&event.channel=="CAN0"&&!event.tx&&
           !event.serial&&!event.can.fd&&!event.can.extended&&event.can.id==id(i)&&event.can.data==data(i);
}
} // namespace rd::dense_replay_fixture
