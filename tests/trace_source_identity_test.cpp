// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include "tests/bookmark_identity_fixture.h"
#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QHelpEvent>
#include <QKeySequence>
#include <QMap>
#include <QTableView>
#include <QTemporaryDir>
#include <QToolTip>
#include <QDebug>

using namespace rd;

namespace {
QByteArray digest(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();
}
QByteArray fileBytes(const QString &path) {
    QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray{};
}
RawEvent frame(quint64 seq, const QString &source, quint64 sourceSeq, qint64 stamp,
               quint32 id=0x321, const QString &channel=QStringLiteral("CAN0"),
               bool ext=false, bool fd=false, bool historicalTx=false) {
    RawEvent e;
    e.seq=seq;e.sourceSeq=sourceSeq;e.sourceKey=source;e.epoch=7;e.channel=channel;
    e.monoNs=e.captureMonoNs=stamp;e.deviceTimestampNs=3456789+stamp;e.can.id=id;e.can.extended=ext;e.can.fd=fd;
    e.can.data=QByteArray(fd?12:2,char(0x7e));e.tx=historicalTx;
    return e;
}
QByteArray modelDigest(QAbstractItemModel *m) {
    QByteArray out;
    for(int c=0;c<m->columnCount();++c)out+=m->headerData(c,Qt::Horizontal).toString().toUtf8()+'\t';
    for(int r=0;r<m->rowCount();++r){
        out+='\n';
        for(int c=0;c<m->columnCount();++c){
            const auto i=m->index(r,c);
            out+=i.data(Qt::DisplayRole).toString().toUtf8()+'|'+i.data(Qt::UserRole+2).toString().toUtf8()+'\t';
        }
    }
    return digest(out);
}
QVector<int> nonPeriodOrder(QHeaderView *header) {
    QVector<int> order;
    for(int v=0;v<header->count();++v){
        const int c=header->logicalIndex(v);
        if(c!=9&&(c<15||c>20))order.append(c);
    }
    return order;
}
} // namespace

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    const bool dark=app.arguments().contains("--dark");
    theme::apply(app,theme::Density::Compact,dark?theme::Appearance::Dark:theme::Appearance::Light);
    if(dark){auto font=app.font();font.setPointSize(11);app.setFont(font);}
    QTemporaryDir tmp;
    int checks=0,failed=0;
    const auto check=[&](bool ok,const char *what){
        ++checks;if(!ok)++failed;qInfo().noquote()<<(ok?"PASS":"FAIL")<<checks<<what;return ok;
    };
    EventHub hub;TracePanel panel(&hub);
    panel.resize(dark?900:1366,dark?520:768);panel.show();panel.showAggregate(false);app.processEvents();
    auto *table=panel.findChild<QTableView *>("traceTable");
    if(!check(table&&tmp.isValid(),"actual Trace widget and test-owned folder"))return 1;
    auto *header=table->horizontalHeader();auto *m=table->model();
    const QString a="synthetic/1:|A%1",b="synthetic/1:|B%3",c="synthetic/rolled";
    // Same visible time, CAN channel, ID, format, direction, data, count and
    // interval: source is the only identity difference between A and B.
    const QVector<RawEvent> original{frame(1,a,21,0),frame(2,b,41,0),frame(3,a,22,1234567),frame(4,b,42,1234567)};
    // Source keys containing literal percent placeholders are permitted in
    // native schema2; prove that with the real strict decoder before the UI.
    namespace fx=rd::bookmark_identity_fixture;
    QByteArray body;
    for(const auto &e:original)body+=fx::line({{"type","event"},{"seq",QString::number(e.seq)},
        {"monoNs",QString::number(e.monoNs)},{"captureMonoNs",QString::number(e.captureMonoNs)},
        {"deviceTimestampNs",QString::number(e.deviceTimestampNs)},{"sourceKey",e.sourceKey},
        {"sourceSeq",QString::number(e.sourceSeq)},{"epoch",QString::number(e.epoch)},{"txOwner","0"},
        {"channel",e.channel},{"serial",false},{"tx",false},{"note","literal-source fixture"},
        {"data64",QString::fromLatin1(e.can.data.toBase64())},{"id",int(e.can.id)},
        {"fd",false},{"extended",false},{"brs",false}});
    const auto path=tmp.filePath("literal-source.jsonl");
    QString strictError;
    if(!fx::put(path,fx::line({{"type","radardesk"},{"schema",2},{"source","mock"}})+body+
        fx::line({{"type","footer"},{"count",QString::number(original.size())},{"dropped","0"},
                  {"sha256",QString::fromLatin1(QCryptographicHash::hash(body,QCryptographicHash::Sha256).toHex())}})))return 1;
    const auto archive=EventHub::prepareReplay(path,&strictError);
    if(!archive){qWarning().noquote()<<strictError;return 1;}
    QVector<RawEvent> parsed;
    bool exact=true;
    for(const auto &e:original){
        RawEvent decoded;
        exact &= EventHub::inspectReplayEvent(archive,e.seq,e.monoNs,&decoded,&strictError)&&
            decoded.sourceKey==e.sourceKey&&decoded.sourceSeq==e.sourceSeq&&decoded.epoch==e.epoch&&
            decoded.monoNs==e.monoNs&&decoded.deviceTimestampNs==e.deviceTimestampNs&&decoded.can.data==e.can.data;
        parsed.append(decoded);
    }
    if(!check(exact,"strict native decoder accepts and preserves literal %1/%3 source identities"))return 1;
    parsed.append(frame(5,{},0,1234567,0x322));
    parsed.append(frame(6,"synthetic/historical",1,1234567,0x12345678,"CAN1",true,true,true));
    hub.eventBatch(parsed);
    app.processEvents();
    if(!check(m->rowCount()==6,"all six synthetic raw rows delivered"))return 1;
    const auto rowFor=[&](const QString &source){
        for(int i=0;i<m->rowCount();++i)
            if(m->index(i,11).data().toString()==source)return i;
        return -1;
    };
    const auto tooltipPrefix=[](const RawEvent &e){
        // Do not use placeholder substitution in the expected text.
        return QStringLiteral("原始事件 #")+QString::number(e.seq)+QStringLiteral(" / 来源 ")+e.sourceKey+
            QStringLiteral(" / 源序号 ")+QString::number(e.sourceSeq)+QStringLiteral(" / epoch ")+QString::number(e.epoch)+
            QStringLiteral("\n本机单调时标：")+QString::number(e.monoNs)+QStringLiteral(" ns\n设备时间：")+
            QString::number(e.deviceTimestampNs)+QStringLiteral("\n")+rd::hexBytes(e.can.data);
    };
    const auto actualHover=[&](int row,const RawEvent &e,bool aggregated){
        const auto idx=m->index(row,3); const auto value=idx.data(Qt::ToolTipRole).toString();
        const auto prefix=tooltipPrefix(e);
        table->scrollTo(idx,QAbstractItemView::EnsureVisible);app.processEvents();
        const auto pos=table->visualRect(idx).center();
        if(!table->viewport()->rect().contains(pos))return false;
        QToolTip::hideText();
        QHelpEvent hover(QEvent::ToolTip,pos,table->viewport()->mapToGlobal(pos));
        QApplication::sendEvent(table->viewport(),&hover);app.processEvents();
        const auto shown=QToolTip::text(); QToolTip::hideText();
        const bool ok=value.startsWith(prefix)&&shown==value&&(!aggregated||value.contains(QStringLiteral("按来源")));
        if(!ok)qWarning().noquote()<<"EXPECTED LITERAL"<<prefix<<"OBSERVED"<<value.left(prefix.size()+80);
        return ok;
    };
    bool rawLiteral=true;
    for(const auto &e:original){
        int row=-1;
        for(int r=0;r<m->rowCount();++r)if(m->index(r,10).data().toULongLong()==e.seq){row=r;break;}
        rawLiteral &= row>=0 && actualHover(row,e,false);
    }
    check(rawLiteral,"actual raw ID hover displays each literal source, exact sequence/epoch/timestamps and payload");
    const auto rawTooltip=m->index(rowFor(a),3).data(Qt::ToolTipRole).toString();
    const auto rawHash=modelDigest(m);
    const auto csv1=tmp.filePath("original.csv");
    QString error;
    check(panel.exportVisibleCsv(csv1,&error)&&fileBytes(csv1).startsWith("seq,pc_mono_ns,")&&
          fileBytes(csv1).count("\r\n")==7&&fileBytes(csv1).contains(a.toUtf8())&&fileBytes(csv1).contains(b.toUtf8()),"raw export still writes all six exact literal-source rows");
    const auto csvHash=digest(fileBytes(csv1));
    check(!m->headerData(3,Qt::Horizontal,Qt::ToolTipRole).isValid()&&
          !m->index(rowFor(a),3).data(Qt::AccessibleTextRole).isValid(),
          "raw CAN-ID header and accessibility behavior unchanged");
    // Simulate a user's customized column placement, width and visibility,
    // intentionally hiding source to reproduce first-screen ambiguity.
    header->moveSection(header->visualIndex(3),header->visualIndex(1));
    table->setColumnWidth(3,133);table->setColumnHidden(11,true);app.processEvents();
    const auto customOrder=nonPeriodOrder(header);
    const int customWidth=table->columnWidth(3);
    const auto custom=[&]{return table->columnWidth(3)==customWidth&&table->isColumnHidden(11)&&
                                 nonPeriodOrder(header)==customOrder;};
    panel.showAggregate(true);app.processEvents();
    const int ra=rowFor(a),rb=rowFor(b),ru=rowFor(QStringLiteral("—")),rt=rowFor("synthetic/historical");
    if(!check(m->rowCount()==4&&ra>=0&&rb>=0&&ru>=0&&rt>=0&&ra!=rb,
              "same numeric ID from separate sources remains separate representatives"))return 1;
    bool twins=true;
    for(int col:{0,1,2,3,4,5,6,7,8,9,15,16,17,18,19,20,21})
        twins &= m->index(ra,col).data()==m->index(rb,col).data();
    check(twins&&m->index(ra,9).data().toInt()==2&&m->index(rb,9).data().toInt()==2&&
          m->index(ra,10).data().toULongLong()==3&&m->index(rb,10).data().toULongLong()==4,
          "without the source column both rows look identical yet representative identities are correct");
    check(custom(),"mode switch preserves customized nonperiod ordering, ID width and hidden source");
    const auto groupHash=modelDigest(m);
    const auto headerHelp=m->headerData(3,Qt::Horizontal,Qt::ToolTipRole).toString();
    check(headerHelp.contains(QStringLiteral("按来源"))&&headerHelp.contains(QStringLiteral("不代表重复"))&&
          m->headerData(3,Qt::Horizontal,Qt::AccessibleDescriptionRole).toString()==headerHelp,
          "only aggregate CAN-ID header explains independent sources and matching IDs");
    const auto accessible=[&](int r,const QString &source,const QString &channel,const QString &fmt,
                              const QString &fd,const QString &dir){
        const auto idx=m->index(r,3);
        const auto name=idx.data(Qt::AccessibleTextRole).toString();
        const auto detail=idx.data(Qt::AccessibleDescriptionRole).toString();
        const auto matches=[&](const QString &s){
            return s.contains(idx.data().toString())&&s.contains(source)&&s.contains(channel)&&
                   s.contains(fmt)&&s.contains(fd)&&s.contains(dir);
        };
        return matches(name)&&matches(detail)&&detail.contains(QStringLiteral("代表帧"));
    };
    check(accessible(ra,a,"CAN0","STD","Classic CAN","RX")&&accessible(rb,b,"CAN0","STD","Classic CAN","RX")&&
          m->index(ra,3).data(Qt::AccessibleTextRole)!=m->index(rb,3).data(Qt::AccessibleTextRole),
          "accessible ID names distinguish otherwise identical sources and preserve wire format");
    check(accessible(ru,QStringLiteral("未知"),"CAN0","STD","Classic CAN","RX")&&
          accessible(rt,"synthetic/historical","CAN1","EXT","FD","TX"),
          "accessible identity does not invent unknown source and identifies historical FD/EXT/TX");
    auto *iface=QAccessible::queryAccessibleInterface(table);
    auto *accessibleTable=iface?iface->tableInterface():nullptr;
    const auto realCell=[&](int row,const QString &source){
        if(!accessibleTable)return false;
        for(int col=0;col<accessibleTable->columnCount();++col){
            auto *cell=accessibleTable->cellAt(row,col);
            if(cell&&cell->text(QAccessible::Name).contains(source)&&
                cell->text(QAccessible::Name).contains(m->index(row,3).data().toString())&&
                cell->text(QAccessible::Description).contains(source))return true;
        }
        return false;
    };
    check(realCell(ra,a)&&realCell(rb,b),"actual Qt accessibility table exposes distinguishable ID-cell names and descriptions");
    const bool literalA=actualHover(ra,original[2],true),literalB=actualHover(rb,original[3],true);
    check(literalA&&literalB,
          "actual fixed-ID hover preserves literal source and exact representative sequence/epoch/timestamps and payload");
    table->selectRow(ra);
    for(auto *action:table->actions())if(action->shortcut().matches(QKeySequence(QKeySequence::Copy))==QKeySequence::ExactMatch)action->trigger();
    const auto copyText=QApplication::clipboard()->text();
    check(copyText.contains("0x321")&&!copyText.contains(QStringLiteral("按来源"))&&!copyText.contains(a),
          "copy uses unchanged visible DisplayRole, never accessibility prose or hidden source");
    check(!panel.exportVisibleCsv(tmp.filePath("not-a-raw.csv"),&error)&&!QFile::exists(tmp.filePath("not-a-raw.csv")),
          "aggregate export remains prohibited as non-raw evidence");
    const auto copies=digest(copyText.toUtf8());
    const auto shotIndex=app.arguments().indexOf("--capture");
    if(shotIndex>=0&&shotIndex+1<app.arguments().size()){
        const auto folder=app.arguments().at(shotIndex+1);
        check(QDir().mkpath(folder)&&panel.grab().save(QDir(folder).filePath("same-id-two-sources.png")),
              "actual same-ID multi-source Trace widget capture");
    }
    panel.showAggregate(false);app.processEvents();
    const auto csv2=tmp.filePath("again.csv");
    check(modelDigest(m)==rawHash&&m->index(rowFor(a),3).data(Qt::ToolTipRole).toString()==rawTooltip&&
          !m->index(rowFor(a),3).data(Qt::AccessibleTextRole).isValid()&&
          !m->headerData(3,Qt::Horizontal,Qt::ToolTipRole).isValid()&&custom()&&
          panel.exportVisibleCsv(csv2,&error)&&digest(fileBytes(csv2))==csvHash,
          "raw switch restores exact display/sort/tooltips/export and all customized nonperiod columns");
    panel.showAggregate(true);app.processEvents();
    check(modelDigest(m)==groupHash&&custom(),"aggregate switch restores exact representation and custom layout");
    QVector<RawEvent> rolled;rolled.reserve(10000);
    for(int i=0;i<10000;++i)rolled.append(frame(quint64(7+i),c,quint64(i+1),2000000+i*1000000LL));
    hub.eventBatch(rolled);app.processEvents();
    check(m->rowCount()==1&&rowFor(c)==0&&m->index(0,9).data().toInt()==10000&&
          accessible(0,c,"CAN0","STD","Classic CAN","RX")&&
          !m->index(0,3).data(Qt::AccessibleDescriptionRole).toString().contains(a)&&custom(),
          "bounded retention evicts both old sources; surviving representative has only its own fresh source identity");
    panel.showAggregate(false);app.processEvents();
    check(m->rowCount()==10000&&m->index(0,10).data().toULongLong()==7&&
          !m->index(0,3).data(Qt::AccessibleTextRole).isValid()&&custom()&&
          !hub.externalCanActive()&&!hub.txArmed(),
          "raw retained window and layout after roll, no connection or transmit permission");
    qInfo().noquote()<<"TRACE_SOURCE_INVARIANTS"<<rawHash<<groupHash<<csvHash<<copies;
    qInfo()<<"TRACE_SOURCE_IDENTITY"<<checks<<"checks"<<failed<<"failures";
    return failed?1:0;
}
