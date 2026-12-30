// SPDX-License-Identifier: MIT
#include "app/cross_format_audit.h"
#include "app/bookmark_identity_audit.h"
#include "app/mainwindow.h"
#include "app/fault_window_async_audit.h"
#include "drivers/can_device_panel.h"
#include "tests/bookmark_identity_fixture.h"
#include "ui/session_manager.h"
#include "ui/trace_terminal.h"
#include "ui/theme.h"
#include <QAction>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QMenu>
#include <QStyledItemDelegate>
#include <QMouseEvent>
#include <QHelpEvent>
#include <QToolTip>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QMap>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QStatusBar>
#include <QTableView>
#include <QTextBrowser>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QDebug>
#include <QUuid>
#include <atomic>
#include <memory>

namespace rd {
namespace fx = bookmark_identity_fixture;

int runCrossFormatAudit(MainWindow &w, const QString &captures) {
    QTemporaryDir dir;
    auto *hub = w.hub();
    QString error;
    int checks = 0, failures = 0;
    const auto ck = [&](bool ok, const char *name) {
        ++checks;
        if (!ok) ++failures;
        qInfo().noquote() << (ok ? "PASS" : "FAIL") << checks << name << (ok ? QString{} : error);
        return ok;
    };
    const auto wait = [](const auto &pred) {
        QElapsedTimer clock; clock.start();
        do {
            qApp->processEvents();
            if (pred()) return true;
            QThread::msleep(1);
        } while (clock.elapsed() < 3000);
        return pred();
    };
    const auto path = [&](const QString &name) { return dir.filePath(name); };
    const auto untouched = [&] { return !hub->txArmed() && !hub->externalCanActive() && !hub->recording(); };
    const auto screenshot = [&](QWidget &widget, const QString &name) {
        return captures.isEmpty() || (QDir().mkpath(captures) && widget.grab().save(QDir(captures).filePath(name)));
    };
    const auto privateStages = [&] {
        return QDir(dir.path()).entryList({".radardesk-*.part"}, QDir::Files | QDir::Hidden);
    };
    const bool joinedFault=qEnvironmentVariableIntValue("RADARDESK_AUDIT_TRACE_MODE_FAULT_WINDOW")==1;
    // Only the combined scenario uses literal placeholders; retain every
    // original golden fixture, snapshot and CSV expectation when not opted in.
    const QString sourceA=joinedFault?QStringLiteral("synthetic/1:%1|A"):QStringLiteral("synthetic/1:|A");
    const QString sourceB=joinedFault?QStringLiteral("synthetic/1:%12|B"):QStringLiteral("synthetic/1:|B");
    constexpr int Frames = 640, Groups = 16;
    constexpr qint64 Last = (Frames - 1) / 2 * 1000000LL;
    const auto native = path("complete-native.jsonl"), parked = path("parked-original.jsonl");
    const auto firstSlice = path("first-derived.jsonl"), secondSlice = path("second-derived.jsonl");
    const auto interrupted = path("interrupted-native.jsonl"), recovered = path("recovered-native.jsonl");
    const auto recoveredSlice = path("recovered-derived.jsonl"), asc = path("external-static.asc");
    const auto header = fx::line({{"type","radardesk"},{"schema",2},{"source","mock"}});
    QByteArray events;
    QByteArray exactCsv="seq,mono_ns,capture_ns,device_ns,source,source_seq,epoch,channel,direction,id,fd,extended,"
                       "brs,len,hex,note,tx_owner,esi\r\n";
    QMap<quint64, QJsonObject> expected;
    QSet<quint64> latest;
    for (int i = 0; i < Frames; ++i) {
        const auto group = i % Groups;
        const bool fd = group & 4, ext = group & 8;
        const auto seq = quint64(3*i+7);
        const auto stamp = QString::number(i/2*1000000LL);
        const QByteArray bytes(fd ? 12 : 2, char(i/Groups+group));
        QJsonObject row{
            {"type","event"},{"seq",QString::number(seq)},{"monoNs",stamp},{"captureMonoNs",stamp},
            {"deviceTimestampNs","-1"},{"sourceKey",group&1?sourceA:sourceB},
            {"sourceSeq",QString::number(i+1)},{"epoch","1"},{"txOwner","0"},
            {"channel",group&2?"CAN1":"CAN0"},{"serial",false},{"tx",false},
            {"data64",QString::fromLatin1(bytes.toBase64())},{"id",801},{"fd",fd},{"extended",ext},
            {"brs",fd && (i/Groups)%2!=0},{"esi",fd && (i/Groups)%3==1},
            {"note",QStringLiteral("组合验收 RX")}};
        events += fx::line(row);
        // Every expected field comes from the fixture, not the CSV exporter.
        // No commas or quotes inside these fields; the quoted syntax is fixed.
        const auto quote=[](const QByteArray &b){return QByteArray("\"")+b+"\"";};
        const QList<QByteArray> fields{
            QByteArray::number(seq),stamp.toLatin1(),stamp.toLatin1(),"-1",
            quote(row["sourceKey"].toString().toUtf8()),QByteArray::number(i+1),"1",
            quote(row["channel"].toString().toUtf8()),"\"RX\"","\"0x321\"",
            QByteArray::number(fd),QByteArray::number(ext),QByteArray::number(row["brs"].toBool()),
            QByteArray::number(bytes.size()),quote(bytes.toHex(' ').toUpper()),
            quote(QStringLiteral("组合验收 RX").toUtf8()),"0",QByteArray::number(row["esi"].toBool())};
        exactCsv += fields.join(',')+"\r\n";
        expected.insert(seq,row);
        if (i >= Frames-Groups) latest.insert(seq);
    }
    const auto footer = fx::line({{"type","footer"},{"count",QString::number(Frames)},
        {"dropped","7"},{"ingressDropped","11"},{"displayDropped","13"},
        {"sha256",QString::fromLatin1(QCryptographicHash::hash(events,QCryptographicHash::Sha256).toHex())}});
    const auto original = header+events+footer;
    if (!ck(dir.isValid() && fx::put(native,original) && fx::put(interrupted,header+events) &&
            fx::put(asc,"base hex timestamps absolute\r\n0.000000000 1 321 Rx d 1 11\r\n"
                        "0.000000000 1 322 Rx d 1 22\r\n"),"local test-owned fixtures, no device")) return 1;
    auto *session = w.findChild<QAction *>("sessionExportCsvAction");
    auto *compact = w.findChild<QAction *>("replayExportCsvMenu");
    auto *playAction = w.findChild<QAction *>("playPauseReplayAction");
    auto *play = w.findChild<QPushButton *>("replayPlayPause");
    auto *wide = w.findChild<QPushButton *>("exportCsv");
    if (!ck(session && compact && playAction && play && wide && session->isEnabled() && untouched(),
            "actual workbench menu and replay controls")) return 1;
    const auto saveFromMenu = [&](const QString &target) {
        bool accepted = false, refused = false;
        QTimer poll; poll.setInterval(10);
        QObject::connect(&poll,&QTimer::timeout,&w,[&] {
            auto *modal = QApplication::activeModalWidget();
            if (auto *picker = qobject_cast<QFileDialog *>(modal); picker && !accepted) {
                picker->setDirectory(QFileInfo(target).absolutePath());
                auto *edit = picker->findChild<QLineEdit *>("fileNameEdit");
                if (!edit) { refused=true; picker->reject(); return; }
                edit->setText(QFileInfo(target).fileName());
                accepted = picker->selectedFiles().size()==1 &&
                    QFileInfo(picker->selectedFiles().first()).absoluteFilePath()==QFileInfo(target).absoluteFilePath();
                if (accepted) QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
                else { refused=true; picker->reject(); }
            } else if (auto *box = qobject_cast<QMessageBox *>(modal)) {
                refused=true; box->accept();
            }
        });
        poll.start(); session->trigger(); poll.stop();
        return accepted && !refused && QFileInfo(target).isFile();
    };
    // A newly created workspace UUID owns its local draft. Exercise the real
    // keyboard selection, never Connect, and remove only that unique test key.
    QString profile;
    if (!ck(w.addWorkspaceDevice(DeviceKind::Zlg200U,QStringLiteral("组合验证离线 CAN"),{},0,&profile,&error) &&
            !profile.isEmpty(),"create one unique offline device profile; never connect")) return 1;
    const auto preferenceKey=QStringLiteral("devices/zlg200u/mode/%1/0").arg(profile);
    struct PreferenceCleanup {
        QString key;
        ~PreferenceCleanup() { QSettings settings; settings.remove(key); settings.sync(); }
    } cleanup{preferenceKey};
    w.showCanDevice(); qApp->processEvents();
    auto *can=w.findChild<drivers::CanDevicePanel*>();
    auto *mode=can?can->findChild<QComboBox*>("canBusMode"):nullptr;
    const int passive=int(drivers::CanBusMode::ListenOnly),active=int(drivers::CanBusMode::ActiveBench);
    if (!ck(can && mode && can->workspaceDeviceIndex()==0 && mode->isEnabled() && mode->isVisible() &&
            mode->currentData().toInt()==passive && !QSettings().contains(preferenceKey) && untouched(),
            "new UUID starts listen-only, no other device preference inherited")) return 1;
    QKeyEvent chooseNormal(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);
    QApplication::sendEvent(mode,&chooseNormal);qApp->processEvents();
    const auto persisted=[&]{return QSettings().value(preferenceKey).toString()=="activeBench";};
    const auto offlineNormal=[&]{return mode->currentData().toInt()==active && mode->isEnabled() &&
        persisted() && !can->isBusy() && !can->physicalTxReady() && untouched();};
    const auto replayLocked=[&]{return mode->currentData().toInt()==passive && !mode->isEnabled() &&
        persisted() && !can->isBusy() && !can->physicalTxReady() && untouched() && !w.updateInstallIdle();};
    const auto project=path("mode-owned.rdp");
    if (!ck(offlineNormal() && w.saveProject(project,&error),"real Normal keyboard choice saved as local draft only"))return 1;
    const auto settings=QJsonDocument::fromJson(fx::bytes(project)).object()["deviceSettings"].toObject().value(profile).toObject();
    if (!ck(settings.value("schema").toInt()==1 && settings.value("channels").isArray() &&
            !settings.contains("mode") && !settings.contains("armed") && w.openProject(project,&error) &&
            w.workspaceRegistry().device(profile).has_value() &&
            offlineNormal() && w.updateInstallIdle(),"same UUID project reopens local Normal draft, no permission serialized"))return 1;
    TracePanel trace(hub);
    trace.resize(w.size()); trace.show(); trace.showAggregate(false);
    auto *table = trace.findChild<QTableView *>("traceTable");
    if (!ck(table && w.openReplayAt(native,&error) && wait([&]{return table->model()->rowCount()==Frames;}),
            "strictly open native archive into actual Trace table")) return 1;
    const auto traceMatches = [&](bool grouped) {
        auto *model = table->model();
        if (model->rowCount() != (grouped ? Groups : Frames)) return false;
        QSet<quint64> got;
        for (int r=0;r<model->rowCount();++r) {
            const auto seq = model->index(r,10).data().toULongLong();
            if (got.contains(seq) || !expected.contains(seq) || (grouped && !latest.contains(seq))) return false;
            got.insert(seq);
            const auto e = expected.value(seq);
            const bool fd=e["fd"].toBool(), ext=e["extended"].toBool();
            if (model->index(r,3).data().toString()!=rd::formatId(e["id"].toInt()) ||
                model->index(r,4).data().toString()!=QStringLiteral("%1 / %2").arg(fd?"FD":"CAN",ext?"EXT":"STD") ||
                model->index(r,2).data().toString()!="RX" ||
                model->index(r,5).data().toString()!=(fd ? (e["brs"].toBool()?QStringLiteral("ON"):QStringLiteral("OFF")) :QStringLiteral("—")) ||
                (fd && !model->index(r,5).data(Qt::ToolTipRole).toString().contains(QStringLiteral("ESI=%1").arg(int(e["esi"].toBool())))))
                return false;
            if (grouped && joinedFault) {
                const auto identity = model->index(r,3);
                const auto full = e["sourceKey"].toString();
                const auto other = full==sourceA ? sourceB : sourceA;
                for (int role : {int(Qt::ToolTipRole), int(Qt::AccessibleTextRole), int(Qt::AccessibleDescriptionRole)}) {
                    const auto shown=identity.data(role).toString();
                    if (!shown.contains(full) || shown.contains(other)) return false;
                }
            }
            if (model->index(r,9).data().toInt() != (grouped ? Frames/Groups : 1) ||
                model->index(r,11).data().toString()!=e["sourceKey"].toString() ||
                model->index(r,1).data().toString()!=e["channel"].toString() ||
                model->index(r,8).data(Qt::UserRole+6).toString().toLatin1() !=
                    QByteArray::fromBase64(e["data64"].toString().toLatin1()).toHex().toUpper())
                return false;
        }
        return true;
    };
    ck(traceMatches(false) && session->isEnabled() && compact->isEnabled() && wide->isEnabled() &&
        play->isEnabled() && playAction->isEnabled() && replayLocked(),"native original raw sequence/payloads, playable/exportable, passive and update handoff locked");
    trace.showAggregate(true);
    ck(traceMatches(true) && screenshot(trace,"native-grouped.png"),"actual 16 grouped representative rows, 40 each across source and format");
    if (joinedFault) {
        // This is an actual workspace-owned Trace pane (the existing independent
        // 16-group control above is retained). The file menu, Normal draft,
        // mode lock, source roles, and early cursor all use the very same Hub.
        const QString viewKey=QStringLiteral("faulttrace0");
        if (!ck(w.addWorkspaceView(ViewKind::Trace,viewKey,QStringLiteral("组合验收来源"),nullptr,&error) &&
                w.bindWorkspaceView(viewKey,QStringLiteral("replay:CAN0"),&error),
                "create disposable CAN0 Trace in this real workbench")) return 1;
        w.showWorkspaceView(viewKey); qApp->processEvents();
        auto *pane=w.findChild<QWidget *>(QStringLiteral("workspacePane_")+viewKey);
        auto *attached=pane?pane->findChild<TracePanel *>():nullptr;
        auto *grid=attached?attached->findChild<QTableView *>("traceTable"):nullptr;
        if (!ck(attached&&grid&&grid->isVisible(),"same-window historical Trace table is visible")) return 1;
        attached->showAggregate(true);
        const auto embeddedSources=[&] {
            auto *m=grid->model();
            if(!m||m->rowCount()!=8)return false;
            QSet<quint64> seen;
            for(int r=0;r<m->rowCount();++r){
                const auto seq=m->index(r,10).data().toULongLong();
                if(seen.contains(seq)||!latest.contains(seq)||!expected.contains(seq))return false;
                seen.insert(seq);
                const auto e=expected.value(seq);const auto src=e["sourceKey"].toString();
                const auto other=src==sourceA?sourceB:sourceA;
                if(e["channel"]!="CAN0"||m->index(r,11).data().toString()!=src)return false;
                const auto id=m->index(r,3);
                for(int role:{int(Qt::ToolTipRole),int(Qt::AccessibleTextRole),int(Qt::AccessibleDescriptionRole)}){
                    const auto label=id.data(role).toString();
                    if(!label.contains(src)||label.contains(other))return false;
                }
            }
            return true;
        };
        if(!ck(wait(embeddedSources),"current main-window Trace exposes both full identities in its 8 independent CAN0 rows"))return 1;
        // Check the rendered delegate font in this very workbench, not just
        // the application's nominal size. Only change the isolated audit UI.
        class FontProbe final : public QStyledItemDelegate {
          public:
            QFont resolved(QTableView &v,const QModelIndex &idx) const {
                QStyleOptionViewItem opt; opt.initFrom(&v);opt.widget=&v;opt.font=v.font();
                opt.rect=v.visualRect(idx);initStyleOption(&opt,idx);return opt.font;
            }
        } font;
        auto cellsFollow=[&](int pt) {
            theme::setInterfacePointSize(*qApp,pt);trace.refreshTheme();attached->refreshTheme();qApp->processEvents();
            for(int c:{0,3,8,10})if(!qFuzzyCompare(font.resolved(*grid,grid->model()->index(0,c)).pointSizeF(),qreal(pt)))return false;
            return embeddedSources()&&replayLocked();
        };
        if(!ck(cellsFollow(9)&&cellsFollow(11),"in the same read-only scene, representative time/ID/HEX/sequence follow 9 and 11 point settings without altering literal percent source")) return 1;
        const auto cell=grid->model()->index(0,3);
        const auto chosen=grid->model()->index(0,10).data().toULongLong();
        grid->scrollTo(cell);qApp->processEvents();
        const auto rect=grid->visualRect(cell), viewport=grid->viewport()->rect();
        if(!ck(rect.isValid() && viewport.contains(rect.center()),"actual representative cell is clickable"))return 1;
        const QPoint point=rect.center();
        for(auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}){
            QMouseEvent mouse(type,QPointF(point),QPointF(grid->viewport()->mapToGlobal(point)),Qt::LeftButton,
                type==QEvent::MouseButtonPress?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(grid->viewport(),&mouse);
        }
        if(!ck(wait([&]{return w.selectedSeq()==chosen;}),"actual representative click pins its own sparse sequence"))return 1;
        // A keyboard row context must still refer to the selected
        // representative when the pointer coordinates are on a different one.
        const auto otherCell=grid->model()->index(1,3);
        const QPoint otherPoint=grid->visualRect(otherCell).intersected(grid->viewport()->rect()).center();
        const auto otherSeq=otherCell.data(Qt::UserRole+1).toULongLong();
        const auto originalHex=[&](quint64 seq){return hexBytes(QByteArray::fromBase64(expected.value(seq)["data64"].toString().toLatin1()));};
        if(!ck(otherSeq!=chosen && expected.contains(otherSeq) && originalHex(chosen)!=originalHex(otherSeq) &&
              grid->indexAt(otherPoint).row()==1 && grid->currentIndex().row()==0,
              "distinct pointer and selected representatives before keyboard copy"))return 1;
        QApplication::clipboard()->setText(QStringLiteral("synthetic audit sentinel"));
        bool copied=false;
        QTimer choose,closePopup;choose.setInterval(10);closePopup.setSingleShot(true);
        QObject::connect(&closePopup,&QTimer::timeout,&closePopup,[]{
            if(auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget()))menu->close();
        });
        QObject::connect(&choose,&QTimer::timeout,&choose,[&]{
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());if(!menu)return;
            for(auto *action:menu->actions())if(action->text()==QStringLiteral("复制完整 HEX")){
                copied=true;choose.stop();menu->setActiveAction(action);
                for(auto t:{QEvent::KeyPress,QEvent::KeyRelease}){QKeyEvent e(t,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(menu,&e);}
                return;
            }
        });
        choose.start();closePopup.start(1500);
        QContextMenuEvent kb(QContextMenuEvent::Keyboard,otherPoint,grid->viewport()->mapToGlobal(otherPoint));
        QApplication::sendEvent(grid->viewport(),&kb);choose.stop();closePopup.stop();
        if(!ck(copied && QApplication::clipboard()->text()==originalHex(chosen) && w.selectedSeq()==chosen &&
              embeddedSources() && replayLocked(), "real keyboard HEX copies chosen row with literal source / 11pt glyphs / Normal draft locked despite pointer on distinct bytes"))return 1;
        const qint64 anchor=expected.value(chosen)["monoNs"].toString().toLongLong();
        const auto sourceBefore=fx::sha(native);
        const auto sharedHold=[&]{return replayLocked()&&traceMatches(true)&&embeddedSources()&&!w.updateInstallIdle();};
        if(!ck(auditFaultSliceOnCurrentCursor(w,native,path("actual-shared-mode-identity-window.jsonl"),anchor,
                 sharedHold,&error) && fx::sha(native)==sourceBefore && sharedHold(),
               "actual fault menu preserves same hub Normal draft/read-only mode, representative source roles, selected frame, cursor and raw bytes"))
            return 1;
        QToolTip::hideText();
        QHelpEvent hover(QEvent::ToolTip,point,grid->viewport()->mapToGlobal(point));
        QApplication::sendEvent(grid->viewport(),&hover);qApp->processEvents();
        const auto actualTip=QToolTip::text();
        QToolTip::hideText();
        if(!ck(actualTip==cell.data(Qt::ToolTipRole).toString()&&actualTip.contains(expected.value(chosen)["sourceKey"].toString())&&
               screenshot(w,"actual-mode-trace-fault.png"),"actual post-export ID cell hover exposes its original full source"))return 1;
        if(!ck(w.removeWorkspaceView(viewKey),"remove only the temporary audit Trace"))return 1;
        qInfo()<<"COMBINED MODE TRACE FAULT"<<(checks-failures)<<"/"<<checks;
        if(failures)return 1;
        // The original cross-workbench proof is now complete. Run the
        // additional bookmark/draft interaction in *another* ordinary device-
        // first workbench. Never repurpose the previous Hub, profile or file.
        trace.hide();w.hide();qApp->processEvents();
        constexpr char revealOpt[]="RADARDESK_AUDIT_BOOKMARK_MODE_REVEAL";
        const auto oldOption=qgetenv(revealOpt);
        struct RestoreOpt { const char *key; QByteArray old; ~RestoreOpt(){if(old.isNull())qunsetenv(key);else qputenv(key,old);} } restore{revealOpt,oldOption};
        qputenv(revealOpt,"1");
        MainWindow bookmarkWindow(nullptr,false,false);
        bookmarkWindow.resize(w.size());bookmarkWindow.show();qApp->processEvents();
        const auto bookmarkShots=captures.isEmpty()?QString{}:QDir(captures).filePath("bookmark-normal");
        if(!bookmarkShots.isEmpty()&&!QDir().mkpath(bookmarkShots))return 1;
        return runBookmarkIdentityAudit(bookmarkWindow,bookmarkShots); // standard standalone audits keep their original paths
    }
    const auto nativeCsv = path("complete-native.csv");
    if (!ck(saveFromMenu(nativeCsv) && fx::bytes(nativeCsv)==exactCsv && fx::bytes(nativeCsv).count("\r\n")==Frames+1,
            "actual menu publishes byte-exact fixture CSV, not only aggregate rows")) return 1;
    const auto expectedCsv = fx::bytes(nativeCsv);
    auto cancelled = false, hiddenAtProgress = true;
    const auto cancelledPath=path("cancelled.jsonl"), racedPath=path("raced.jsonl");
    ck(!hub->exportWindowCancellable(cancelledPath,0,0,Last,&error,[&]{return cancelled;},
            [&](qint64 done,qint64){hiddenAtProgress &= !QFileInfo::exists(cancelledPath); if(done>=512)cancelled=true;}) &&
        cancelled && hiddenAtProgress && !QFileInfo::exists(cancelledPath) && privateStages().isEmpty(),
        "actual cancellable export after staged block never publishes partial target");
    bool competing=false; hiddenAtProgress=true;
    ck(!hub->exportWindowCancellable(racedPath,0,0,Last,&error,{},[&](qint64 done,qint64 total){
            hiddenAtProgress &= !QFileInfo::exists(racedPath);
            if(done==total)competing=fx::put(racedPath,"independent-winner");
        }) && competing && hiddenAtProgress && fx::bytes(racedPath)=="independent-winner" && privateStages().isEmpty(),
        "late competing final name wins unchanged, no private stage leaks");
    if(!ck(hub->exportWindow(firstSlice,0,0,Last,&error),"publish first complete native slice"))return 1;
    const auto firstDigest=fx::sha(firstSlice);
    if(!ck(w.openReplayAt(firstSlice,&error) && wait([&]{return traceMatches(true);}) &&
           hub->exportWindow(secondSlice,0,0,Last,&error),
           "first slice strictly reopens and produces nested copy of identical raw evidence")) return 1;
    const auto secondDigest=fx::sha(secondSlice);
    if(!ck(w.openReplayAt(secondSlice,&error) && wait([&]{return traceMatches(true);}) &&
           fx::sha(firstSlice)==firstDigest && fx::sha(secondSlice)==secondDigest,
           "nested slice strictly reopens with identical group identities, no ancestor edits")) return 1;
    const auto loss=hub->replaySourceSessionLosses(), writer=hub->replayDeclaredLosses();
    ck(loss.faultWindow && loss.ingress==11 && loss.display==13 && loss.record==7 && writer.record==0,
       "two-generation runtime distinguishes original 11/13/7 from new writer 0");
    const auto nestedCsv=path("second-derived.csv");
    ck(saveFromMenu(nestedCsv)&&fx::bytes(nestedCsv)==expectedCsv,
       "nested exported CSV byte-for-byte equals full native export");
    trace.showAggregate(false);
    ck(traceMatches(false),"switch to raw after replayed grouped slice; every original row retained exactly");
    if(!ck(EventHub::recoverPrefix(interrupted,recovered,nullptr,&error),"publish recovered contiguous prefix"))return 1;
    const auto recoveredDigest=fx::sha(recovered),ascDigest=fx::sha(asc);
    if(!ck(w.openReplayAt(recovered,&error) && hub->replayDeclaredLosses().recoveredPrefix &&
           hub->exportWindow(recoveredSlice,0,0,Last,&error),
           "interrupted input recovers and reexports to new fault-window")) return 1;
    const auto recoveredSliceDigest=fx::sha(recoveredSlice);
    if(!ck(w.openReplayAt(recoveredSlice,&error) && wait([&]{return traceMatches(false);}) &&
           fx::sha(recovered)==recoveredDigest,"strictly reopen recovered derivative with identical raw rows and unedited prefix"))return 1;
    const auto unknown=hub->replaySourceSessionLosses();
    ck(unknown.faultWindow && !unknown.record && !unknown.ingress && !unknown.display &&
        hub->replayDeclaredLosses().record==0,"unknown original loss never promoted from recovered/derived writer zero");
    const auto recCsv=path("recovered-derived.csv");
    ck(saveFromMenu(recCsv)&&fx::bytes(recCsv)==expectedCsv,"recovered/derived CSV row parity across all 640 frames");
    SessionManager manager;
    manager.resize(w.size()); manager.show();
    if(!ck(manager.setDirectory(dir.path()),"real Session Center discovers both generations and recovered derivative"))return 1;
    auto *search=manager.findChild<QLineEdit*>("sessionSearch");
    auto *sessions=manager.findChild<QTableView*>("sessionTable");
    auto *detail=manager.findChild<QLabel*>("sessionDetail");
    if(!ck(search&&sessions&&detail,"actual session table and details"))return 1;
    const auto scope = [&](const QString &name,const QString &sourceText) {
        search->setText(name);qApp->processEvents();
        auto *model=sessions->model();
        if(model->rowCount()!=1)return false;
        int sourceCol=-1,writerCol=-1;
        for(int c=0;c<model->columnCount();++c){
            const auto header=model->headerData(c,Qt::Horizontal).toString();
            if(header.contains(QStringLiteral("入/显/录")))sourceCol=c;
            if(header.contains(QStringLiteral("片段写入")))writerCol=c;
        }
        sessions->selectRow(0);qApp->processEvents();
        return sourceCol>=0&&writerCol>=0&&!sessions->isColumnHidden(writerCol)&&
            model->index(0,sourceCol).data().toString()==QStringLiteral("来源 ")+sourceText&&
            model->index(0,writerCol).data().toString()=="0"&&
            detail->text().contains(QStringLiteral("来源会话声明"))&&
            detail->text().contains(QStringLiteral("片段写入丢弃：0"));
    };
    ck(scope("second-derived.jsonl","11/13/7") && screenshot(manager,"source-loss-known.png"),
       "actual selected session row reports original loss separately from writer");
    ck(scope("recovered-derived.jsonl",QStringLiteral("—/—/—")) && screenshot(manager,"source-loss-unknown.png"),
       "actual recovered-derived session row keeps source unknown and writer zero");
    manager.hide(); trace.hide(); w.raise(); w.activateWindow();
    if(!ck(w.openReplayAt(asc,&error) && hub->replayDurationNs()==0 && !play->isEnabled() &&
           !playAction->isEnabled() && session->isEnabled() && compact->isEnabled() && wide->isEnabled() && replayLocked(),
           "external static ASC allows complete CSV but not playback"))return 1;
    const auto ascCsv=path("external-static.csv"),invalidSlice=path("invalid-native-from-asc.jsonl");
    ck(saveFromMenu(ascCsv) && fx::bytes(ascCsv).startsWith("seq,asc_time_ns,") &&
       fx::bytes(ascCsv).count("\r\n")==3 && !hub->exportWindow(invalidSlice,0,0,Last,&error) &&
       !QFileInfo::exists(invalidSlice),"ASC time labeled distinctly, cannot masquerade as native fault window");
    if(!ck(w.openReplayAt(native,&error)&&QFile::rename(native,parked),"move only test-owned reopened source"))return 1;
    play->click();
    if(!ck(wait([&]{return hub->replayMode()&&!hub->replayArchive();}) && !playAction->isEnabled() &&
            !session->isEnabled()&&!compact->isEnabled()&&!wide->isEnabled()&&replayLocked(),
            "actual playback detects missing source; all CSV and playback controls disabled together"))return 1;
    ck(screenshot(w,"unavailable-source.png"),"capture actual invalid source workbench");
    const auto invalidCsv=path("invalid.csv");
    ck(!hub->exportCsv(invalidCsv,&error)&&!QFileInfo::exists(invalidCsv)&&QFile::rename(parked,native)&&
       !session->isEnabled()&&!compact->isEnabled()&&!wide->isEnabled()&&!play->isEnabled()&&replayLocked(),
       "invalid source cannot publish; restoring path alone is not revalidation");
    if(!ck(w.openReplayAt(native,&error)&&session->isEnabled()&&play->isEnabled()&&replayLocked(),"explicit strict reopen restores valid controls, still passive and update handoff locked"))return 1;
    hub->leaveReplay();qApp->processEvents();
    ck(offlineNormal() && w.updateInstallIdle(),"leave replay restores same UUID local Normal draft and idle gate, no connection or send");
    hub->setMockAllowed(true);hub->stopMock();
    RawEvent live;live.channel="CAN0";live.can.id=0x255;live.can.data=QByteArray::fromHex("C0FFEE");
    live.note=QStringLiteral("仅新实时 RX");hub->injectMock(live);
    const auto liveCsv=path("live-rx.csv");
    ck(!hub->replayMode()&&!compact->isEnabled()&&session->isEnabled()&&untouched()&&saveFromMenu(liveCsv)&&
       fx::bytes(liveCsv).count("\r\n")==2&&fx::bytes(liveCsv).startsWith("seq,mono_ns,")&&
       hub->snapshot().size()==1 && offlineNormal() && fx::bytes(liveCsv).contains(rd::hexBytes(live.can.data).toUtf8())&&
       fx::bytes(liveCsv).contains(QStringLiteral("仅新实时 RX").toUtf8())&&fx::bytes(liveCsv).contains("0x255")&&
       !fx::bytes(liveCsv).contains("synthetic/1:|A"),
       "return to live: atomic new RX-only CSV, no stale archive rows or physical permissions");
    ck(fx::bytes(native)==original&&fx::bytes(interrupted)==header+events&&fx::sha(firstSlice)==firstDigest&&
       fx::sha(secondSlice)==secondDigest&&fx::sha(recovered)==recoveredDigest&&
       fx::sha(recoveredSlice)==recoveredSliceDigest&&fx::sha(asc)==ascDigest&&privateStages().isEmpty()&&offlineNormal(),"all source bytes unchanged, no partial artifacts or TX");
    // The preceding cross-format audit proved ordinary replay/device draft
    // isolation. Finish with a deliberately retained *synthetic* physical
    // reservation on the real MainWindow hub. This separate probe has only
    // an injected in-memory backend; never click the actual vendor panel.
    hub->setMockAllowed(false);
    hub->stopMock();
    if(!ck(wait([&]{return w.updateInstallIdle();}) && offlineNormal(),
           "actual workbench update handoff is idle before the isolated device probe"))return 1;
    struct CleanupProbe final : drivers::ICanRxBackend {
        CleanupProbe(std::atomic<int> &o,std::atomic<int> &t):opens(o),sends(t){}
        bool open(const drivers::CanRxConfig &,drivers::CanRxOpenInfo *info,QString *) override {
            ++opens;info->deviceDescription=QStringLiteral("synthetic shared-hub cleanup probe");return true;
        }
        drivers::CanRxReadBatch readBatch(int) override{return {};}
        drivers::CanTxResult transmit(int,const CanPacket &) override{++sends;return {};}
        bool close(QString *error) override{
            *error=QStringLiteral("synthetic shared-hub close failure");return false;
        }
        std::atomic<int> &opens,&sends;
    };
    std::atomic<int> probeOpens{0},probeSends{0};
    int physicalRequests=0;
    QObject probeLifetime;
    QObject::connect(hub,&EventHub::physicalCanTxRequested,&probeLifetime,
                     [&](quint64,const QString &,const CanPacket &){++physicalRequests;});
    auto *realConnect=can->findChild<QPushButton *>("canStart");
    const auto projectBefore=fx::bytes(project);
    // Keep the real workbench presenter on its production owner. A second
    // panel uses a strictly in-memory backend with the *same* hub, so a
    // reservation is observable even when the actual owner is not receiving.
    // Deliberately hold the worker inside open/close; do not rely on catching
    // a transient during scheduling or fake any labels/states.
    auto *healthAction=w.findChild<QAction *>("workspaceViewAction_healthDock");
    auto *healthView=w.findChild<QTextBrowser *>("pipelineHealth");
    auto *modeChip=w.findChild<QLabel *>("modeChip");
    auto *modeStatus=w.findChild<QLabel *>("simulationStatus");
    auto *modeBanner=w.findChild<QLabel *>("simulationBanner");
    if(!ck(healthAction&&healthView&&modeChip&&modeStatus&&modeBanner&&realConnect,
           "actual live health, main banner, mode chip, status and Connect controls"))return 1;
    healthAction->trigger();
    const auto offlineDisplay=[&]{return modeChip->text()==QStringLiteral("OFFLINE") &&
        modeStatus->text()==QStringLiteral("未连接") && healthView->isVisible() &&
        healthView->toPlainText().contains(QStringLiteral("当前无实时 CAN"));};
    if(!ck(wait(offlineDisplay)&&offlineNormal()&&w.updateInstallIdle(),
           "restored Normal draft stays offline in both live status and health heading"))return 1;
    const auto occupiedDisplay=[&]{
        const auto detail=healthView->toPlainText();
        // An occupied reservation is not a confirmed receiving mode. The
        // short labels cannot claim either mode; the banner and health must
        // positively identify the unconfirmed/occupied state, not just hide it.
        const bool ok=modeChip->text()==QStringLiteral("ZLG OCCUPIED") &&
            modeStatus->text()==QStringLiteral("ZLG 占用") &&
            modeBanner->toolTip().contains(QStringLiteral("禁止 Mock 与 TX")) &&
            healthView->isVisible() && detail.contains(QStringLiteral("ZLG 占用")) &&
            detail.contains(QStringLiteral("尚未确认接收")) &&
            !detail.contains(QStringLiteral("ZLG 正常模式")) &&
            !detail.contains(QStringLiteral("ZLG 只听模式"));
        if(!ok)qInfo().noquote()<<"occupied-display actual:"<<modeChip->text()<<"|"<<modeStatus->text()
                               <<"|"<<detail.section(QLatin1Char('\n'),0,2);
        return ok;
    };
    struct HeldState {
        std::atomic_bool allowOpen{false},allowClose{false};
        std::atomic_int opens{0},closes{0},sends{0};
    };
    struct HeldProbe final : drivers::ICanRxBackend {
        explicit HeldProbe(std::shared_ptr<HeldState> s):state(std::move(s)){}
        static bool until(const std::atomic_bool &allowed, QString *error) {
            // A failed GUI assertion cannot strand a worker or occupy CPU.
            QElapsedTimer clock;clock.start();
            while(!allowed.load()&&clock.elapsed()<6000)QThread::msleep(2);
            if(allowed.load())return true;
            if(error)*error=QStringLiteral("synthetic gate timeout");
            return false;
        }
        bool open(const drivers::CanRxConfig &,drivers::CanRxOpenInfo *info,QString *error) override {
            ++state->opens;
            info->deviceDescription=QStringLiteral("synthetic held-open/close probe");
            return until(state->allowOpen,error);
        }
        drivers::CanRxReadBatch readBatch(int) override{return {};}
        drivers::CanTxResult transmit(int,const CanPacket &) override{++state->sends;return {};}
        bool close(QString *error) override{++state->closes;return until(state->allowClose,error);}
        std::shared_ptr<HeldState> state;
    };
    for(const auto busMode:{drivers::CanBusMode::ListenOnly,drivers::CanBusMode::ActiveBench}){
        const bool activeBus=busMode==drivers::CanBusMode::ActiveBench;
        const auto state=std::make_shared<HeldState>();
        drivers::CanDevicePanel probe(hub,nullptr,[state]{return std::make_unique<HeldProbe>(state);});
        // Release both wait conditions on every scope exit, before the panel
        // destructor executes its unmodified bounded stop/cleanup path.
        struct ReleaseWaits {
            std::shared_ptr<HeldState> s;
            ~ReleaseWaits(){s->allowOpen=true;s->allowClose=true;}
        } release{state};
        probe.setWorkspaceDevice(0,QUuid::createUuid().toString(QUuid::WithoutBraces));
        drivers::CanRxConfig fake;
        fake.sdkLibraryPath=QDir(qApp->applicationDirPath()).filePath("zlgcan.dll");
        fake.mode=busMode;fake.channels.append(drivers::CanRxChannelConfig{});
        const auto reservedSafe=[&]{return hub->externalCanActive() && hub->externalCanTxMode()==activeBus &&
            !can->isBusy()&&!can->isReceiving()&&!can->physicalTxReady()&&!realConnect->isEnabled()&&
            !hub->txArmed()&&!hub->canStartCanTx()&&!w.updateInstallIdle()&&!hub->health().txDepth&&
            !probe.physicalTxReady()&&!probe.controller()->txPending()&& !state->sends.load()&& !physicalRequests;};
        const auto stillOccupied=[&]{return modeStatus->text()==QStringLiteral("ZLG 占用") &&
            healthView->isVisible()&&!healthView->toPlainText().contains(QStringLiteral("当前无实时 CAN"));};
        if(!ck(probe.controller()->start(fake,&error) && wait([&]{return state->opens==1&&stillOccupied();}) &&
               probe.controller()->state()==drivers::CanRxState::Opening && probe.stateText()==QStringLiteral("连接中")&&
               reservedSafe(),activeBus?"Normal: held asynchronous open is reservation only, no send/connection claim":
                                        "Listen-only: held asynchronous open is reservation only, no send/connection claim"))return 1;
        const bool openingCaptured=!activeBus||screenshot(w,"mode-reserved-opening.png");
        ck(occupiedDisplay()&&openingCaptured,
           activeBus?"Normal opening: actual main and health labels identify occupancy, not a confirmed mode":
                     "Listen-only opening: actual main and health labels identify occupancy, not a confirmed mode");
        state->allowOpen=true;
        if(!ck(wait([&]{return probe.isReceiving();}) &&
               probe.stateText()==(activeBus?QStringLiteral("正常模式 · 已连接"):QStringLiteral("只听模式 · 已连接"))&&
               reservedSafe(),"separate fake panel only reports its actual confirmed receive, never grants main-owner TX"))return 1;
        probe.requestStop();
        if(!ck(wait([&]{return state->closes==1&&stillOccupied();}) &&
               probe.controller()->state()==drivers::CanRxState::Stopping&&probe.stateText()==QStringLiteral("断开中")&&
               reservedSafe(),activeBus?"Normal: held asynchronous close still reserves, no receive or TX":
                                        "Listen-only: held asynchronous close still reserves, no receive or TX"))return 1;
        const bool stoppingCaptured=!activeBus||screenshot(w,"mode-reserved-stopping.png");
        ck(occupiedDisplay()&&stoppingCaptured,
           activeBus?"Normal stopping: actual main and health labels identify occupancy, not a confirmed mode":
                     "Listen-only stopping: actual main and health labels identify occupancy, not a confirmed mode");
        state->allowClose=true;
        if(!ck(wait([&]{return !probe.isBusy()&&w.updateInstallIdle()&&offlineDisplay();}) &&
               probe.stateText()==QStringLiteral("未连接")&&offlineNormal()&&state->opens==1&&state->closes==1&&
               !state->sends.load()&&!physicalRequests&&fx::bytes(project)==projectBefore&&fx::bytes(native)==original,
               "confirmed release returns actual headings and status to offline; Normal draft retained, no TX or source edits"))return 1;
    }
    {
        drivers::CanDevicePanel probe(hub,nullptr,[&]{
            return std::make_unique<CleanupProbe>(probeOpens,probeSends);
        });
        const auto probeOwner=QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto replacementOwner=QUuid::createUuid().toString(QUuid::WithoutBraces);
        probe.setWorkspaceDevice(0,probeOwner);
        drivers::CanRxConfig fakeConfig;
        fakeConfig.sdkLibraryPath=QDir(qApp->applicationDirPath()).filePath("zlgcan.dll");
        fakeConfig.channels.append(drivers::CanRxChannelConfig{});
        if(!ck(realConnect && !projectBefore.isEmpty() &&
               probe.controller()->start(fakeConfig,&error) &&
               wait([&]{return probe.isReceiving();}) &&
               hub->externalCanActive() && !w.updateInstallIdle() &&
               !realConnect->isEnabled() && !can->isBusy() && !can->physicalTxReady() &&
               !probe.physicalTxReady() && !hub->txArmed(),
               "injected fake reservation blocks the actual workbench Connect and update gate; no vendor open"))return 1;
        probe.requestStop();
        if(!ck(wait([&]{return probe.controller()->state()==drivers::CanRxState::Fault;}) &&
               hub->externalCanActive() && !probe.isBusy() &&
               probe.controller()->error().contains(QStringLiteral("synthetic shared-hub close failure")),
               "completed fake worker with failed cleanup retains reservation and visible diagnostic"))return 1;
        ck(occupiedDisplay(),"retained failed-cleanup reservation never claims a receiving mode in actual main/health labels");
        probe.setWorkspaceDevice(7,replacementOwner);
        qApp->processEvents();
        QString projectRefusal,replayRefusal,removeRefusal;
        const bool noProject=w.openProject(project,&projectRefusal)==false;
        const bool noReplay=w.openReplayAt(native,&replayRefusal)==false;
        const bool noRemove=w.removeWorkspaceDevice(profile,&removeRefusal)==false;
        ck(noProject&&!projectRefusal.isEmpty() && noReplay&&!replayRefusal.isEmpty() &&
           noRemove&&!removeRefusal.isEmpty() && w.workspaceRegistry().device(profile).has_value() &&
           !probe.controller()->clearCompletedSessionDiagnostics() &&
           probe.controller()->state()==drivers::CanRxState::Fault &&
           probe.controller()->error().contains(QStringLiteral("synthetic shared-hub close failure")) &&
           hub->externalCanActive() && !hub->replayMode() && !w.updateInstallIdle() &&
           !realConnect->isEnabled() && !can->physicalTxReady() && !hub->txArmed() &&
           !hub->health().txDepth && !probe.controller()->txPending() &&
           probeOpens==1 && probeSends==0 && physicalRequests==0 &&
           fx::bytes(project)==projectBefore && fx::bytes(native)==original,
           "new diagnostic owner cannot hide cleanup failure, release real workbench gates, alter originals or submit TX");
        // Let the injected panel/controller destruct normally. It is not allowed
        // to discard the retained reservation simply because the probe goes away.
    }
    qApp->processEvents();
    ck(hub->externalCanActive() && !w.updateInstallIdle() && !realConnect->isEnabled() &&
       !can->physicalTxReady() && !hub->txArmed() && probeOpens==1 && probeSends==0 &&
       physicalRequests==0 && fx::bytes(project)==projectBefore && fx::bytes(native)==original,
       "normal fake-panel destruction does not release the failed-cleanup hub reservation or alter originals");
    ck(occupiedDisplay(),"retained reservation remains an unconfirmed occupancy after normal fake-panel destruction");
    // Intentionally do not call endExternalCan(): the simulated unreleased
    // ownership lives until this isolated application is destroyed.
    qInfo()<<"CROSS_FORMAT"<<checks<<"checks"<<failures<<"failures";
    return failures?1:0;
}
} // namespace rd
