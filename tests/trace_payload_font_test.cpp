// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFile>
#include <QHeaderView>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QTableView>
#include <QDebug>
#include <QMap>
#include <QtMath>
#include <cmath>
using namespace rd;

namespace {
class ResolvedItem final : public QStyledItemDelegate {
  public:
    QStyleOptionViewItem forCell(QTableView *table,const QModelIndex &idx) const {
        // This is also the path used by TraceCellDelegate and its payload
        // renderer. Checking table->font alone misses a per-model FontRole.
        QStyleOptionViewItem option;
        option.initFrom(table);option.widget=table;option.font=table->font();
        option.rect=table->visualRect(idx);
        initStyleOption(&option,idx);
        return option;
    }
};
QByteArray dataDigest(QAbstractItemModel *m) {
    QByteArray bytes;
    for(int r=0;r<m->rowCount();++r)
        for(int c=0;c<m->columnCount();++c) {
            const auto idx=m->index(r,c);
            bytes+=idx.data().toString().toUtf8()+'|'+idx.data(Qt::UserRole+2).toString().toUtf8()+'\n';
        }
    return QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex();
}
} // namespace
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    const bool dark=app.arguments().contains("--dark");
    theme::apply(app,theme::Density::Compact,dark?theme::Appearance::Dark:theme::Appearance::Light);
    EventHub hub;TracePanel panel(&hub);
    panel.resize(dark?900:1366,dark?520:768);panel.show();panel.showAggregate(false);app.processEvents();
    int checks=0,fails=0;
    const auto check=[&](bool ok,const QString &what){++checks;if(!ok)++fails;qInfo().noquote()<<(ok?"PASS":"FAIL")<<checks<<what;return ok;};
    auto *table=panel.findChild<QTableView*>("traceTable");
    if(!check(table,"real Trace table"))return 1;
    auto *m=table->model();
    RawEvent first;first.seq=1;first.sourceKey="synthetic/font";first.sourceSeq=1;first.epoch=1;
    first.channel="CAN0";first.monoNs=1000000;first.captureMonoNs=1000000;
    first.can.id=0x12345678;first.can.extended=true;first.can.fd=true;first.can.brs=true;
    for(int i=0;i<64;++i)first.can.data.append(char(i));
    RawEvent last=first;last.seq=2;last.sourceSeq=2;last.monoNs=2000000;last.captureMonoNs=2000000;
    last.can.data[0]=char(0xF0);last.can.data[63]=char(0xFF);last.can.esi=true;
    hub.eventBatch({first,last});app.processEvents();
    if(!check(m->rowCount()==2&&m->index(1,8).data(Qt::UserRole+6).toString()==QString::fromLatin1(last.can.data.toHex().toUpper()),
              "real maximum payload and changed-byte endpoints"))return 1;
    auto *header=table->horizontalHeader();
    header->moveSection(header->visualIndex(3),header->visualIndex(1));
    table->setColumnWidth(3,153);table->setColumnWidth(8,437);
    table->setRowHeight(0,31);app.processEvents();
    const int customRowHeight=table->rowHeight(0);
    const auto custom=panel.config().value("columns");
    const auto rawHash=dataDigest(m);
    ResolvedItem probe;
    QMap<int,qreal> widthByPoints,heightByPoints;
    QStringList resolvedEvidence;
    const auto audit=[&](int pt,bool aggregate) {
        theme::setInterfacePointSize(app,pt);panel.refreshTheme();app.processEvents();
        const auto row=m->rowCount()-1;
        bool sizes=true,rowsFit=true,mono=true,headers=true;
        const QVector<int> columns={0,3,8,9,10,11,12,13,14,15,16,17,18,19,20};
        for(int c:columns){
            const auto opt=probe.forCell(table,m->index(row,c));
            const qreal chosen=opt.font.pointSizeF();
            sizes &= qAbs(chosen-pt)<0.11;
            const QFontMetricsF metrics(opt.font,table->viewport());
            rowsFit &= table->rowHeight(row)>=qCeil(metrics.height());
            if(c==0||c==3||c==8||c>=10){
                const qreal advance=metrics.horizontalAdvance(QLatin1Char('0'));
                mono &= advance>0;
                for(const QChar glyph:QStringLiteral("0123456789ABCDEFabcdefxX .+-"))
                    mono &= metrics.inFont(glyph) && qAbs(metrics.horizontalAdvance(glyph)-advance)<0.15;
            }
            const QFontInfo info(opt.font);
            const auto evidence=QStringList{QStringLiteral("RESOLVED"),aggregate?QStringLiteral("group"):QStringLiteral("raw"),
                QStringLiteral("target"),QString::number(pt),QStringLiteral("col"),QString::number(c),
                QStringLiteral("effective"),QString::number(chosen),QStringLiteral("face"),info.family(),
                QStringLiteral("actual pt"),QString::number(info.pointSizeF()),QStringLiteral("height"),
                QString::number(metrics.height()),QStringLiteral("row"),QString::number(table->rowHeight(row)),
                QStringLiteral("fixedPitch"),QString::number(int(info.fixedPitch())),QStringLiteral("advances 0/F/space"),
                QString::number(metrics.horizontalAdvance('0')),QString::number(metrics.horizontalAdvance('F')),
                QString::number(metrics.horizontalAdvance(' '))}.join(' ');
            resolvedEvidence.append(evidence);qInfo().noquote()<<evidence;
        }
        headers &= header->font().pointSize()==pt && header->height()>=header->fontMetrics().height();
        const auto controls=QStringList{QStringLiteral("TRACE CONTROL POINTS"),QString::number(pt),
            QStringLiteral("table"),QString::number(table->font().pointSizeF()),
            QStringLiteral("viewport"),QString::number(table->viewport()->font().pointSizeF()),
            QStringLiteral("header"),QString::number(header->font().pointSizeF())}.join(' ');
        resolvedEvidence.append(controls);qInfo().noquote()<<controls;
        check(table->font().pointSize()==pt&&table->viewport()->font().pointSize()==pt&&headers,
              QStringLiteral("real controls/header inherit %1pt").arg(pt));
        check(sizes,QStringLiteral("%1 cells' resolved time/ID/HEX/count fonts all inherit %2pt").arg(
            aggregate?QStringLiteral("fixed-ID"):QStringLiteral("raw")).arg(pt));
        check(rowsFit&&mono,QStringLiteral("monospace glyph metrics fit actual %1pt rows").arg(pt));
        auto payload=probe.forCell(table,m->index(row,8));
        const QFontMetricsF fm(payload.font,table->viewport());
        if(!aggregate){widthByPoints[pt]=fm.horizontalAdvance(QStringLiteral("F0 FF 00"));
                        heightByPoints[pt]=fm.height();}
        check(m->index(row,8).data(Qt::UserRole+6).toString()==QString::fromLatin1(last.can.data.toHex().toUpper()),
              "complete 64B remains in exact model role");
        auto args=app.arguments();const auto cap=args.indexOf("--capture");
        if(cap>=0&&cap+1<args.size()&&(pt==9||pt==11)){
            const auto folder=args.at(cap+1);
            table->scrollTo(m->index(row,8),QAbstractItemView::EnsureVisible);app.processEvents();
            check(QDir().mkpath(folder)&&panel.grab().save(QDir(folder).filePath(QStringLiteral("%1-%2pt.png").arg(
              aggregate?QStringLiteral("group"):QStringLiteral("raw")).arg(pt))),"save actual trace typography capture");
        }
    };
    for(int pt:{9,10,11,9})audit(pt,false);
    check(widthByPoints[11]>widthByPoints[9]+1.0&&heightByPoints[11]>heightByPoints[9],
          "actual fixed-font payload glyph width and height grow with selected typography");
    check(panel.config().value("columns")==custom&&dataDigest(m)==rawHash,
          "font changes preserve data, sort, custom column widths/order/visibility");
    check(customRowHeight==31&&table->rowHeight(0)==customRowHeight&&table->rowHeight(1)==23,
          "live typography preserves explicit custom row height and the original default row height");
    panel.showAggregate(true);app.processEvents();const auto groupHash=dataDigest(m);
    const auto groupedColumns=panel.config().value("columns");
    if(!check(m->rowCount()==1&&m->index(0,9).data().toInt()==2&&m->index(0,10).data().toULongLong()==2,
              "fixed-ID view still exact newest representative"))return 1;
    audit(11,true);audit(9,true);
    check(panel.config().value("columns")==groupedColumns&&dataDigest(m)==groupHash,
          "group typography does not modify representative or saved columns");
    panel.showAggregate(false);app.processEvents();
    check(dataDigest(m)==rawHash&&!hub.externalCanActive()&&!hub.txArmed(),
          "raw view exact after typography and grouping, no hardware permission");
    const auto args=app.arguments();const int capture=args.indexOf("--capture");
    if(capture>=0&&capture+1<args.size()){
        const auto folder=args.at(capture+1);
        QFile evidence(QDir(folder).filePath("resolved-font-metrics.txt"));
        const auto bytes=resolvedEvidence.join('\n').toUtf8();
        check(QDir().mkpath(folder)&&evidence.open(QIODevice::WriteOnly)&&evidence.write(bytes)==bytes.size(),
              "retain actual native font resolution and glyph widths with screenshots");
    }
    qInfo().noquote()<<"TRACE_FONT_INVARIANTS"<<rawHash<<groupHash;
    qInfo()<<"TRACE_PAYLOAD_FONT"<<checks<<"checks"<<fails<<"failures";
    return fails?1:0;
}
