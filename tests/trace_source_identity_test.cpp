// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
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
    e.seq=seq;e.sourceSeq=sourceSeq;e.sourceKey=source;e.epoch=1;e.channel=channel;
    e.monoNs=e.captureMonoNs=stamp;e.can.id=id;e.can.extended=ext;e.can.fd=fd;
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
    const QString a="synthetic/1:|A",b="synthetic/1:|B",c="synthetic/rolled";
    // Same visible time, CAN channel, ID, format, direction, data, count and
    // interval: source is the only identity difference between A and B.
    hub.eventBatch({frame(1,a,1,0),frame(2,b,1,0),frame(3,a,2,1000000),frame(4,b,2,1000000),
                    frame(5,{},0,1000000,0x322),
                    frame(6,"synthetic/historical",1,1000000,0x12345678,"CAN1",true,true,true)});
    app.processEvents();
    if(!check(m->rowCount()==6,"all six synthetic raw rows delivered"))return 1;
    const auto rowFor=[&](const QString &source){
        for(int i=0;i<m->rowCount();++i)
            if(m->index(i,11).data().toString()==source)return i;
        return -1;
    };
    const auto rawTooltip=m->index(rowFor(a),3).data(Qt::ToolTipRole).toString();
    const auto rawHash=modelDigest(m);
    const auto csv1=tmp.filePath("original.csv");
    QString error;
    check(panel.exportVisibleCsv(csv1,&error)&&fileBytes(csv1).startsWith("seq,pc_mono_ns,")&&
          fileBytes(csv1).count("\r\n")==7,"raw export still writes all six rows");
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
    const auto tip=[&](int row,const QString &source){
        const auto idx=m->index(row,3);
        const auto value=idx.data(Qt::ToolTipRole).toString();
        table->scrollTo(idx,QAbstractItemView::EnsureVisible);app.processEvents();
        const auto pos=table->visualRect(idx).center();
        if(!table->viewport()->rect().contains(pos))return false;
        QToolTip::hideText();
        QHelpEvent hover(QEvent::ToolTip,pos,table->viewport()->mapToGlobal(pos));
        QApplication::sendEvent(table->viewport(),&hover);app.processEvents();
        const auto shown=QToolTip::text();
        QToolTip::hideText();
        return value.contains(QStringLiteral("原始事件 #"))&&value.contains(source)&&
            value.contains(QStringLiteral("源序号"))&&value.contains(QStringLiteral("epoch"))&&
            value.contains(QStringLiteral("按来源"))&&shown==value;
    };
    check(tip(ra,a)&&tip(rb,b),"actual ID-cell hover retains original full source evidence and explains independent grouping");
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
