// SPDX-License-Identifier: MIT
#include "core/engine.h"
#include "ui/theme.h"
#include "ui/trace_terminal.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QListWidget>
#include <QLabel>
#include <QMenu>
#include <QTemporaryDir>
#include <QTimer>
#include <QDebug>

using namespace rd;
namespace {
constexpr qsizetype Limit=65536, DisplayLimit=8192;
const QString Channel=QStringLiteral("COM7"), Source=QStringLiteral("mock/serial/long-text");
struct Expected {
    QByteArray bytes;
    QVector<quint64> refs; // Every original event contributing a byte, including a consumed delimiter.
    bool complete;
};
struct Case {
    QString name;
    bool crlf;
    QVector<QByteArray> raw;
    QVector<Expected> rows;
    bool exerciseCopy=false;
};
int checks=0,failures=0;
bool check(bool ok,const QString &what) {
    ++checks; if (!ok) ++failures;
    qInfo().noquote()<<(ok?"PASS":"FAIL")<<checks<<what;
    return ok;
}
qint64 timeOf(quint64 seq) { return qint64(seq)*1000000; }
QByteArray line(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact)+'\n'; }
QByteArray fileHash(const QString &path) {
    QFile f(path); QCryptographicHash h(QCryptographicHash::Sha256);
    return f.open(QIODevice::ReadOnly)&&h.addData(&f)?h.result():QByteArray{};
}
bool writeTrace(const QString &path,const QVector<QByteArray> &raw) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly|QIODevice::NewOnly)) return false;
    const auto put=[&](const QByteArray &b){return f.write(b)==b.size();};
    if (!put(line({{"type","radardesk"},{"schema",2},{"source","mock"}}))) return false;
    QCryptographicHash rows(QCryptographicHash::Sha256);
    for (qsizetype i=0;i<raw.size();++i) {
        if (raw[i].size()>Limit) return false; // Only legal native UART chunks.
        const auto seq=QString::number(i+1);
        const auto ns=QString::number(timeOf(quint64(i+1)));
        const auto b=line({{"type","event"},{"seq",seq},{"monoNs",ns},{"captureMonoNs",ns},
            {"sourceKey",Source},{"sourceSeq",seq},{"epoch","1"},{"txOwner","0"},{"deviceTimestampNs","-1"},
            {"channel",Channel},{"serial",true},{"tx",false},{"note","synthetic offline UART"},
            {"data64",QString::fromLatin1(raw[i].toBase64())}});
        if(!put(b))return false;
        rows.addData(b);
    }
    return put(line({{"type","footer"},{"count",QString::number(raw.size())},{"dropped","0"},
                     {"sha256",QString::fromLatin1(rows.result().toHex())}}))&&f.flush();
}
bool waitUntil(const std::function<bool()> &done,int timeoutMs=2000) {
    QElapsedTimer elapsed;elapsed.start();
    while (!done()&&elapsed.elapsed()<timeoutMs) {
        QEventLoop loop; QTimer::singleShot(12,&loop,&QEventLoop::quit);loop.exec();
    }
    return done();
}
// Activate the real item's context-menu command, not a recreation of its copy formatting.
bool chooseCopy(QListWidget *list,int row,const QString &label,const QString &expected) {
    if (!list||row<0||row>=list->count())return false;
    auto *item=list->item(row);
    list->scrollToItem(item,QAbstractItemView::PositionAtTop);
    QApplication::processEvents();
    const auto visible=list->visualItemRect(item).intersected(list->viewport()->rect());
    if (visible.isEmpty())return false;
    const auto point=visible.center();
    QApplication::clipboard()->setText(QStringLiteral("not copied"));
    QTimer poll,watchdog;
    poll.setInterval(15); watchdog.setSingleShot(true);
    bool seen=false,triggered=false;
    QObject::connect(&watchdog,&QTimer::timeout,&watchdog,[]{
        if (auto *m=qobject_cast<QMenu *>(QApplication::activePopupWidget())) m->hide();
    });
    QObject::connect(&poll,&QTimer::timeout,&poll,[&]{
        auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu||!menu->isVisible()) return;
        for (auto *a:menu->actions()) if (a->text().startsWith(label)&&a->isEnabled()) {
            seen=true; poll.stop();
            QObject::connect(a,&QAction::triggered,&watchdog,[&]{triggered=true;});
            menu->setActiveAction(a);
            QKeyEvent press(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(menu,&press);
            return;
        }
    });
    poll.start(); watchdog.start(1800);
    QContextMenuEvent event(QContextMenuEvent::Mouse,point,list->viewport()->mapToGlobal(point));
    QApplication::sendEvent(list->viewport(),&event);
    poll.stop(); watchdog.stop();
    return seen&&triggered&&QApplication::clipboard()->text()==expected&&!QApplication::activePopupWidget();
}
void checkBatchRetention(const QString &path) {
    EventHub hub;
    hub.setMockAllowed(false);
    TerminalPanel panel(&hub, TerminalPanel::Kind::Uart);
    panel.setWorkspaceBinding(Channel, false, 0, true);
    auto cfg = panel.config();
    cfg["framing"] = 1;
    cfg["hex"] = false;
    cfg["timeoutMs"] = 0;
    cfg["filter"] = "row-4999";
    panel.applyConfig(cfg);
    auto *list = panel.findChild<QListWidget *>("terminalLines");
    auto *status = panel.findChild<QLabel *>("terminalPending");
    QByteArray data;
    for (int i = 0; i < 5000; ++i)
        data += "row-" + QByteArray::number(i) + "\n";
    QString error;
    if (!check(list && status && writeTrace(path, {data}) && hub.loadReplay(path, &error),
               "load 5000 lines from one UART event")) return;
    int inserted = 0, triggered = 0;
    QObject::connect(list->model(), &QAbstractItemModel::rowsInserted, &panel,
                     [&](const QModelIndex &, int first, int last) { inserted += last - first + 1; });
    QObject::connect(&panel, &TerminalPanel::textLineReady, &panel, [&](const TerminalLine &) { ++triggered; });
    panel.applyConfig(cfg);
    check(inserted == 2000 && list->count() == 2000 && triggered == 0 &&
          status->toolTip().contains(QStringLiteral("裁剪 3000")) &&
          list->item(0)->text().endsWith("row-3000") && list->item(0)->isHidden() &&
          list->item(1999)->text().endsWith("row-4999") && !list->item(1999)->isHidden() &&
          list->item(1999)->data(Qt::UserRole).toULongLong() == 1,
          "rebuild materializes only retained rows with filters, refs and rollover counts intact");

    const QByteArray large = (QByteArray(1024, 'Z') + "\n").repeated(60);
    const auto largePath = path + ".large";
    if (!check(writeTrace(largePath, QVector<QByteArray>(10, large)) && hub.loadReplay(largePath, &error),
               "load 600 long rows for byte-budget eviction")) return;
    // Loading replay delivers eventBatch; only the following configuration
    // rebuild must be silent, even for rows outside the display budget.
    check(triggered == 600, "replay delivery reports all completed lines before display eviction");
    inserted = triggered = 0;
    panel.applyConfig(cfg);
    qint64 used = 0;
    for (int i = 0; i < list->count(); ++i)
        used += list->item(i)->data(Qt::UserRole + 2).toLongLong();
    constexpr qint64 budget = 4 * 1024 * 1024;
    check(inserted == list->count() && inserted > 0 && inserted < 600 &&
          used <= budget && used + list->item(0)->data(Qt::UserRole + 2).toLongLong() > budget &&
          list->item(inserted - 1)->data(Qt::UserRole).toULongLong() == 10 && triggered == 0,
          "byte limit retains the newest fitting suffix without materializing discarded rows");
}
void runCase(const Case &c,const QString &path) {
    const auto say=[&](const QString &p){return c.name+QStringLiteral(": ")+p;};
    if (!check(writeTrace(path,c.raw),say("write legal native schema2 UART fixture")))return;
    const auto original=fileHash(path);
    EventHub hub; hub.setMockAllowed(false);
    int physicalTx=0;
    QObject::connect(&hub,&EventHub::physicalCanTxRequested,&hub,[&](quint64,const QString &,const CanPacket &){++physicalTx;});
    QString error;
    const auto archive=EventHub::prepareReplay(path,&error);
    bool verified=bool(archive)&&!original.isEmpty()&&EventHub::replayFileSha256(archive)==original;
    for (qsizetype i=0;verified&&i<c.raw.size();++i) {
        RawEvent raw;
        verified=EventHub::inspectReplayEvent(archive,quint64(i+1),timeOf(quint64(i+1)),&raw,&error)&&
            raw.serial&&!raw.tx&&raw.channel==Channel&&raw.sourceKey==Source&&raw.sourceSeq==quint64(i+1)&&raw.data==c.raw[i];
    }
    if (!check(verified,say("strict reader independently verifies every original raw identity and payload"))) return;
    TerminalPanel panel(&hub,TerminalPanel::Kind::Uart);
    panel.resize(920,520); panel.show();
    panel.setWorkspaceBinding(Channel,false,0,true);
    auto cfg=panel.config();
    cfg.insert("framing",c.crlf?0:1); cfg.insert("hex",false); cfg.insert("timeoutMs",0);
    cfg.insert("codec",0);cfg.insert("filter","");cfg.insert("follow",false);
    panel.applyConfig(cfg);
    auto *list=panel.findChild<QListWidget *>("terminalLines");
    auto *nearAction=panel.findChild<QAction *>("terminalRevealAction");
    if(!check(list&&nearAction&&hub.installPreparedReplay(archive,&error),say("actual bound offline TerminalPanel loads validated file")))return;
    quint64 nearby=0;
    QObject::connect(&panel,&TerminalPanel::nearbyCanRequested,&panel,[&](quint64 seq){nearby=seq;});
    const auto inspectRows=[&](const QString &phase){
        QApplication::processEvents();
        if (!check(list->count()==c.rows.size(),say(phase+": existing frame/line split count unchanged")))return;
        for (qsizetype i=0;i<c.rows.size();++i) {
            const auto &want=c.rows[i];
            auto *item=list->item(int(i));
            const auto got=item->data(Qt::UserRole+3).value<TerminalLine>();
            const QString context=phase+QStringLiteral(" row %1").arg(i+1);
            QVector<quint64> refs;
            for (const auto &v:item->data(Qt::UserRole+1).toList()) refs.append(v.toULongLong());
            const auto first=want.refs.first(),last=want.refs.last();
            const auto desc=QStringLiteral("first #%1 / %2 ns; last #%3 / %4 ns")
                .arg(got.firstSeq).arg(got.firstMonoNs).arg(got.lastSeq).arg(got.lastMonoNs);
            qInfo().noquote()<<c.name<<context<<desc<<"refs"<<got.fragmentSeqs;
            check(got.replay&&got.serial&&!got.tx&&!got.rawFragment&&got.channel==Channel&&got.sourceKey==Source&&got.epoch==1&&
                    got.complete==want.complete&&got.text==QString::fromLatin1(want.bytes.left(DisplayLimit)),
                    say(context+": existing visible text, mode, boundary and raw source unchanged"));
            check(got.fragmentRefsComplete&&refs==want.refs&&got.fragmentSeqs==want.refs&&
                    item->data(Qt::UserRole).toULongLong()==first&&got.firstSeq==first&&got.lastSeq==last&&
                    got.firstMonoNs==timeOf(first)&&got.lastMonoNs==timeOf(last),
                    say(context+": refs and first/last source times cover actual bytes/delimiter only"));
            // Current item's actual Return/nearby action pins an original
            // raw ordinal; no physical bus or nearby-search side effects.
            list->setCurrentItem(nullptr);
            list->setCurrentRow(int(i));nearby=0;
            nearAction->trigger();
            check(nearby==last,say(context+": selected row's real default raw-fragment location is its own last contributor"));
        }
    };
    inspectRows("initial verified EOF history");
    hub.seekReplay(0);
    const bool started=hub.replayArchive()==archive&&hub.replayCursorIndex()==1&&!hub.replayPlaying()&&list->count()==0;
    hub.setReplaySpeed(16);
    hub.playReplay();
    if (check(started&&waitUntil([&]{return !hub.replayPlaying()&&hub.replayCursorIndex()==quint64(c.raw.size());}),
              say("seek initial incomplete UART fragment, ordinary play delivers remaining original bytes exactly once")))
        inspectRows("normal incremental replay");
    if (c.exerciseCopy&&list->count()==c.rows.size()) {
        for (int i=0;i<list->count();++i) {
            const auto &want=c.rows[i];
            QStringList expectedRefs;
            for(auto seq:want.refs)expectedRefs<<QString::number(seq);
            check(chooseCopy(list,i,QStringLiteral("复制已知原始分片序号"),expectedRefs.join(", ")),
                  say(QStringLiteral("row %1 actual context menu copies exact contributing original sequences").arg(i+1)));
            const auto last=want.refs.last();
            if(i==0)
                check(chooseCopy(list,i,QStringLiteral("复制末原始事件 #"),hexBytes(c.raw[qsizetype(last-1)])),
                      say("first partial row copies full raw bytes of ITS last fragment, not the next fragment"));
        }
    }
    check(hub.replayArchive()==archive&&hub.replayMode()&&hub.replayCursorIndexConfirmed()&&
          hub.replayCursorIndex()==quint64(c.raw.size())&&fileHash(path)==original&&
          !hub.externalCanActive()&&!hub.txArmed()&&!hub.recording()&&!hub.isMockRunning()&&!physicalTx,
          say("original SHA, exact archive state and offline no-device/no-send gates unchanged"));
}
} // namespace
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    theme::apply(app,theme::Density::Compact,theme::Appearance::Light);
    QTemporaryDir dir;
    if (!dir.isValid())return 1;
    checkBatchRetention(dir.filePath("batch.jsonl"));
    const QByteArray a(Limit/2,'A'),b(Limit/2,'B'),shortB(Limit/2-1,'B');
    const QVector<Case> cases{
        {"CRLF across small fragments and multiple rows",true,{"x","y","\r","\na\r\nb\r","\n"},
         {{"xy",{1,2,3,4},true},{"a",{4},true},{"b",{4,5},true}}},
        {"LF exact cap then overflow",false,{a,b,"tail","\nnext\n"},
         {{a+b,{1,2},false},{"tail",{3,4},true},{"next",{4},true}},true},
        {"CRLF exact cap then overflow",true,{a,b,"tail\r","\nnext\r\n"},
         {{a+b,{1,2},false},{"tail",{3,4},true},{"next",{4},true}},true},
        {"LF near cap with shared contributor",false,{a,shortB,"XYZ","\n"},
         {{a+shortB+"X",{1,2,3},false},{"YZ",{3,4},true}}},
        {"CRLF near cap with shared contributor",true,{a,shortB,"XYZ\r","\n"},
         {{a+shortB+"X",{1,2,3},false},{"YZ",{3,4},true}}},
        {"LF exactly capped payload then delimiter",false,{a,b,"\n"},
         {{a+b,{1,2,3},true}}},
        {"CRLF split across exact cap",true,{a,shortB+"\r","\n"},
         {{a+shortB,{1,2,3},true}}},
        {"LF delimiter beats forced split",false,{a,b,"tail\n"},
         {{a+b+"tail",{1,2,3},true}}},
        {"CRLF delimiter beats forced split",true,{a,b,"tail\r\n"},
         {{a+b+"tail",{1,2,3},true}}},
        {"single legal 64KiB fragment",false,{a+b,"tail","\n"},
         {{a+b,{1},false},{"tail",{2,3},true}}}
    };
    for (qsizetype i=0;i<cases.size();++i)runCase(cases[i],dir.filePath(QStringLiteral("native-%1.jsonl").arg(i)));
    qInfo()<<"TERMINAL OVERFLOW PROVENANCE"<<checks<<"checks"<<failures<<"failures";
    return failures?1:0;
}
