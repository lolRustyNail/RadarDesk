// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "tests/archive_find_fixture.h"
#include "tests/bookmark_identity_fixture.h"
#include <QCoreApplication>
#include <QDebug>
#include <QTemporaryDir>

using namespace rd;
namespace fx = bookmark_identity_fixture;
namespace af = archive_find_fixture;
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    EventHub hub;
    QString error;
    int failed = 0;
    const auto check = [&](bool ok, const QString &label) {
        qInfo().noquote() << (ok ? "PASS" : "FAIL") << label << (ok ? QString() : error);
        if (!ok) ++failed;
        return ok;
    };
    if (!dir.isValid()) return 2;
    for (const QString name : {"legacy", "missing", "zero", "nonzero", "recovered", "old-slice", "partial"}) {
        const bool legacy = name == "legacy", lost = name == "recovered", old = name == "old-slice";
        const bool present = name == "zero" || name == "nonzero" || name == "partial";
        const bool indicated = name == "nonzero";
        const auto src = dir.filePath(name + ".jsonl");
        QJsonObject header{{"type","radardesk"},{"schema",2},{"source","mock"}};
        if (old) { header["metadataKind"]="fault-window"; header["config"]=QJsonObject{{"kind","fault-window"},{"sourceIngressDropped","0"}}; }
        QByteArray body;
        for (int i=0; i<12; ++i) {
            auto ev=af::event(i);
            ev["fd"]=true;
            if (!(i%2)) ev["esi"]=false; // explicit dominant vs. absent on the next FD event
            ev["vendorObservation"]="preserve exactly";
            body += " " + QJsonDocument(ev).toJson(QJsonDocument::Compact) + "\r\n";
        }
        QJsonObject footer{{"type","footer"},{"count","12"},{"dropped", indicated ? "7":"0"},
            {"sha256",QString::fromLatin1(QCryptographicHash::hash(body,QCryptographicHash::Sha256).toHex())}};
        if (present || old) {
            footer["ingressDropped"] = indicated ? "9" : "0";
            if (name != "partial") footer["displayDropped"] = indicated ? "13" : "0";
        }
        const auto open = fx::line(header) + body;
        const auto interrupted = dir.filePath("interrupted.jsonl");
        const bool ok = legacy ? af::writeLegacy(src,false)
                          : lost ? fx::put(interrupted,open) && EventHub::recoverPrefix(interrupted,src,nullptr,&error)
                                 : fx::put(src,open+fx::line(footer));
        if (!check(ok && hub.loadReplay(src,&error),name+": load source")) continue;
        auto immediate = src;
        const auto original = fx::sha(src);
        for (int pass=1; pass<=2; ++pass) {
            const QString tag = name + " generation " + QString::number(pass) + ": ";
            const auto clip = dir.filePath(name+QString::number(pass)+".jsonl");
            const auto sourceHash=fx::sha(immediate);
            if (!check(hub.exportWindow(clip, legacy ? 5 : af::stamp(0),0,10000,&error),tag+"export")) break;
            const auto bytes=fx::bytes(clip), from=fx::bytes(immediate);
            const auto lines = bytes.trimmed().split('\n');
            const auto cfg = QJsonDocument::fromJson(lines.first()).object()["config"].toObject();
            const auto foot = QJsonDocument::fromJson(lines.last()).object();
            const auto n=[&](const char *k, bool known, const char *v){return known ? cfg.value(k).toString()==QLatin1String(v) : !cfg.contains(k);};
            check(cfg["sourceSha256"].toString()==QString::fromLatin1(sourceHash.toHex()) &&
                  cfg["sourceSchema"].toInt()==(legacy&&pass==1?1:2) && !cfg.contains("sourceHistoryEvicted"),tag+"exact source identity/schema; no replay cache in source metrics");
            check(n("sourceIngressDropped",present,indicated?"9":"0") &&
                  n("sourceDisplayDropped",present && name!="partial",indicated?"13":"0") &&
                  n("sourceRecordDropped",!legacy&&!lost&&!old,indicated?"7":"0") &&
                  !cfg.contains("sourceExternalCanDropped"),tag+"optional original-session counters; missing and explicit zero remain distinct");
            check(foot["dropped"].toString()=="0" && foot.contains("ingressDropped")==present &&
                  foot.contains("displayDropped")==bool(present && name!="partial"),tag+"derived writer zero is not the source record-drop counter");
            if (!legacy || pass==2) {
                const auto rows=[](const QByteArray &b){int h=b.indexOf('\n')+1; int end=b.lastIndexOf('\n',b.size()-2)+1; return b.mid(h,end-h);};
                check(rows(bytes)==rows(from),tag+"all selected schema2 event bytes unchanged including CRLF/extensions/explicit false ESI");
            }
            check(fx::sha(immediate)==sourceHash && fx::sha(src)==original &&
                  (!lost || fx::bytes(interrupted)==open),tag+"untouched source and interrupted original");
            if (!check(hub.loadReplay(clip,&error),tag+"schema2 output accepted by normal validator")) break;
            if (!legacy) {
                RawEvent dominant,unreported;
                check(EventHub::inspectReplayEvent(hub.replayArchive(),af::seq(0),af::stamp(0),&dominant,&error) &&
                      EventHub::inspectReplayEvent(hub.replayArchive(),af::seq(1),af::stamp(1),&unreported,&error) &&
                      dominant.archivedEsiDeclared && !dominant.can.esi && !unreported.archivedEsiDeclared &&
                      dominant.data==QByteArray::fromBase64(af::event(0)["data64"].toString().toLatin1()) &&
                      dominant.sourceKey==af::event(0)["sourceKey"].toString() && dominant.can.id==0x321,
                      tag+"normal indexed reader preserves exact data/source/ID and ESI=false vs absent");
            }
            immediate=clip;
        }
    }
    // Cross a 512-row index block, including equal-time boundaries. Keep
    // exact selected lines; leave unrelated archive rows out of the clip.
    {
        const auto source = dir.filePath("indexed.jsonl");
        const auto output = dir.filePath("indexed-slice.jsonl");
        QByteArray all,selected;
        for (int i=0; i<1040; ++i) {
            auto ev=af::event(i);
            const auto ns=QString::number(i/2);
            ev["monoNs"]=ns; ev["captureMonoNs"]=ns;
            const bool fd=!ev["serial"].toBool();
            if (fd) { ev["fd"]=true; ev["esi"]=(i%2==1); }
            auto raw=QJsonDocument(ev).toJson(QJsonDocument::Compact);
            raw.prepend("  "); raw.append(i%2 ? "\r\n":"\n");
            if (i>=508 && i<=517) selected+=raw;
            all+=raw;
        }
        const auto bytes=fx::line({{"type","radardesk"},{"schema",2},{"source","mock"}})+all+
            fx::line({{"type","footer"},{"count","1040"},{"dropped","5"},{"sha256",QString::fromLatin1(
                QCryptographicHash::hash(all,QCryptographicHash::Sha256).toHex())}});
        if (check(fx::put(source,bytes) && hub.loadReplay(source,&error) &&
                  hub.exportWindow(output,256,2,2,&error),"valid multi-block slice incl. equal boundary times")) {
            const auto b=fx::bytes(output);
            const auto start=b.indexOf('\n')+1;
            const auto end=b.lastIndexOf('\n',b.size()-2)+1;
            check(b.mid(start,end-start)==selected && fx::bytes(source)==bytes,
                  "exactly ten selected rows; extensions, flags, CRLF/LF and source bytes unchanged");
            const auto originalCopy=b;
            check(!hub.exportWindow(output,256,2,2,&error) && fx::bytes(output)==originalCopy &&
                  !hub.exportWindow(source,256,2,2,&error) && fx::bytes(source)==bytes,
                  "existing destination and original recording are never overwritten");
        }
    }
    // Retained live data has *observed* zero counters, unlike missing archive metadata.
    {
        EventHub live;
        RawEvent e; e.channel="CAN0"; e.can.id=0x321; e.can.data=QByteArray::fromHex("AA");
        live.injectMock(e);
        const auto rows=live.snapshot();
        const auto out=dir.filePath("live.jsonl");
        if (check(!rows.isEmpty() && live.exportWindow(out,rows.last().monoNs,0,0,&error) &&
                  hub.loadReplay(out,&error),"export synthetic in-memory source using live writer")) {
            const auto cfg=hub.replayConfig();
            check(cfg["sourceLossOrigin"]=="live-session-observed" && cfg["sourceIngressDropped"]=="0" &&
                  cfg["sourceDisplayDropped"]=="0" && cfg["sourceRecordDropped"]=="0" &&
                  cfg["sourceHistoryEvicted"]=="0" && !cfg.contains("sourceSha256"),
                  "live observation remains explicit; no source file identity invented");
        }
    }
    return failed ? 1 : 0;
}
