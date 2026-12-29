// SPDX-License-Identifier: MIT
#include "app/trace_signal_link_audit.h"
#include "app/mainwindow.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include "dbc/dbc_start_provenance.h"
#include <QApplication>
#include <QAction>
#include <QComboBox>
#include <QCheckBox>
#include <QClipboard>
#include <QDockWidget>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QDebug>
#include <QDialog>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QKeyEvent>
#include <QJsonDocument>
#include <QItemSelectionModel>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QTableView>
#include <QTableWidget>
#include <QTextBrowser>
#include <QToolTip>
#include <QHelpEvent>
#include <QTemporaryDir>
#include <QTimer>
namespace rd {
namespace {
void settle(int ms = 25) {
    QEventLoop wait;
    QTimer::singleShot(ms, &wait, &QEventLoop::quit);
    wait.exec();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
bool put(const QString &path, const QByteArray &v) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(v) == v.size();
}
QByteArray hash(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256)
                                       : QByteArray();
}
void key(QWidget *w, int code) {
    QKeyEvent a(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(w, &a);
    QKeyEvent b(QEvent::KeyRelease, code, Qt::NoModifier);
    QApplication::sendEvent(w, &b);
}
bool clickActionOnRow(QTableView *t, quint64 seq, bool context) {
    if (!t || !t->isVisible()) {
        qWarning() << "Inactive receive table" << seq;
        return false;
    }
    QModelIndex ix;
    for (int i = 0; i < t->model()->rowCount(); ++i) {
        const auto idx = t->model()->index(i, 0);
        if (idx.data(Qt::UserRole + 1).toULongLong() == seq) {
            ix = idx;
            break;
        }
    }
    if (!ix.isValid()) {
        qWarning() << "Missing visible sequence" << seq << t->model()->rowCount();
        return false;
    }
    // A user navigating old rows first turns off tail-follow through the real scrollbar.
    t->verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMinimum);
    t->scrollTo(ix, QAbstractItemView::PositionAtCenter);
    settle();
    auto *vp = t->viewport();
    const auto rect = t->visualRect(ix).intersected(vp->rect());
    if (!rect.isValid()) {
        qWarning() << "No visible cell" << seq << t->visualRect(ix) << vp->rect() << t->isColumnHidden(0);
        return false;
    }
    const auto pos = rect.center();
    if (context) {
        bool seen = false;
        QTimer pick, guard;
        pick.setInterval(20);
        guard.setSingleShot(true);
        QObject::connect(&guard, &QTimer::timeout, &guard, [] {
            if (auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
                m->hide();
        });
        QObject::connect(&pick, &QTimer::timeout, &pick, [&] {
            auto *m = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!m)
                return;
            for (auto *a : m->actions())
                if (a->objectName() == "traceInspectSignals") {
                    seen = true;
                    pick.stop();
                    m->setActiveAction(a);
                    key(m, Qt::Key_Return);
                    return;
                }
        });
        pick.start();
        guard.start(1200);
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, vp->mapToGlobal(pos));
        QApplication::sendEvent(vp, &event);
        if (!seen)
            qWarning() << "Context action not opened" << seq << rect;
        return seen;
    }
    t->setFocus();
    const auto mouse = [&](QEvent::Type type, Qt::MouseButtons held) {
        QMouseEvent e(type, QPointF(pos), QPointF(vp->mapToGlobal(pos)), Qt::LeftButton, held,
                      Qt::NoModifier);
        QApplication::sendEvent(vp, &e);
    };
    mouse(QEvent::MouseButtonPress, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, Qt::NoButton);
    mouse(QEvent::MouseButtonDblClick, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, Qt::NoButton);
    return true;
}
} // namespace
int runTraceSignalLinkAudit(MainWindow &w, const QString &screens) {
    int checks = 0;
    bool pass = true;
    const auto check = [&](bool ok, const char *name) {
        ++checks;
        pass &= ok;
        qInfo().noquote() << (ok ? "PASS" : "FAIL") << name;
        return ok;
    };
    QTemporaryDir tmp;
    QString err;
    const auto a = tmp.filePath("a.dbc"), b = tmp.filePath("b.dbc"), log = tmp.filePath("rx.jsonl");
    const QByteArray A = "BO_ 801 Engine: 2 Demo\n SG_ Mode M : 0|8@1+ (1,0) [0|255] \"\" Demo\n"
                         " SG_ Speed m1 : 8|8@1+ (2,0) [0|510] \"km/h\" Demo\n SG_ Temp m2 : 8|8@1+ (1,-40) "
                         "[-40|215] \"C\" Demo\nVAL_ 801 Mode 1 \"ACTIVE\" 2 \"TEMP\" ;\n";
    const QByteArray B = "BO_ 801 Bench: 2 Demo\n SG_ Speed : 8|8@1+ (10,1) [1|2551] \"rpm\" Demo\n";
    auto *tx = w.txPanel();
    auto *scope = w.findChild<SignalScope *>();
    int txRequests = 0;
    QObject::connect(w.hub(), &EventHub::physicalCanTxRequested, &w, [&] { ++txRequests; });
    const auto locked = [&] {
        return !w.hub()->mockAllowed() && !w.hub()->txArmed() && !w.hub()->externalCanActive() &&
               !w.hub()->isMockRunning() && w.hub()->health().txDepth == 0 && txRequests == 0;
    };
    if (!check(tmp.isValid() && tx && scope && put(a, A) && put(b, B) && tx->loadDbc("CAN0", a, &err) &&
                   tx->loadDbc("CAN1", b, &err) && locked(),
               "two definitions at same standard ID, no hardware or TX"))
        return 1;
    EventHub fixture;
    const auto meta =
        QJsonObject{{"dbcProvenanceAtStart",
                     writeDbcStartMappings({{dbcStartFingerprint(tx->databaseForChannel("CAN0")),
                                             dbcStartFingerprint(tx->databaseForChannel("CAN1"))}})}};
    if (!check(fixture.startRecording(log, meta, &err), "isolated accepted recording"))
        return 1;
    auto emitFrame = [&](const QString &ch, quint32 id, const char *hex, bool ext = false) {
        RawEvent e;
        e.channel = ch;
        e.can.id = id;
        e.can.extended = ext;
        e.can.data = QByteArray::fromHex(hex);
        fixture.injectMock(e);
        settle(5);
    };
    emitFrame("CAN0", 0x321, "0105");
    emitFrame("CAN1", 0x321, "0105");
    emitFrame("CAN0", 0x321, "0106");
    emitFrame("CAN0", 0x321, "01");
    emitFrame("CAN0", 0x321, "0105", true);
    emitFrame("CAN0", 0x322, "0105");
    for (auto bytes : {"0103", "0109", "0107", "010B", "0108"}) {
        settle(270);
        emitFrame("CAN1", 0x321, bytes);
    }
    fixture.stopRecording();
    const auto digest = hash(log);
    QString readerId, primaryId;
    if (!check(!digest.isEmpty() && w.openReplayAt(log, &err) && w.hub()->snapshot().size() == 11 &&
                   locked() && w.addWorkspaceView(ViewKind::Trace, {}, {}, &primaryId, &err) &&
                   w.bindWorkspaceView(primaryId, "replay:CAN1", &err) &&
                   w.addWorkspaceView(ViewKind::Trace, {}, {}, &readerId, &err) && readerId != primaryId &&
                   w.bindWorkspaceView(readerId, "replay:CAN0", &err),
               "real independent RX panel bound to strictly read-only fixture"))
        return 1;
    const auto rows = w.hub()->snapshot();
    const auto srcSeq = rows.at(0).seq;
    auto *pane = w.findChild<QWidget *>("workspacePane_" + readerId);
    auto *t = pane ? pane->findChild<QTableView *>("traceTable") : nullptr;
    auto open = [&](quint64 seq, bool context = false) -> QDialog * {
        w.showWorkspaceView(readerId);
        settle(40);
        if (!clickActionOnRow(t, seq, context))
            return nullptr;
        settle();
        auto *d = w.findChild<QDialog *>("traceSignalDialog");
        return d && d->isVisible() ? d : nullptr;
    };
    auto field = [&](QDialog *d, const QString &name) {
        auto *f = d->findChild<QTableWidget *>("traceSignalFields");
        for (int i = 0; i < f->rowCount(); ++i)
            if (f->item(i, 0)->text() == name)
                return i;
        return -1;
    };
    auto close = [&](QDialog *d) {
        d->reject();
        settle();
    };
    QDialog *d = open(srcSeq, true);
    if (!check(d, "actual context menu opens the source row with a native dialog"))
        return 1;
    auto *f = d->findChild<QTableWidget *>("traceSignalFields");
    int i = field(d, "Speed");
    if (!check(
            i >= 0 && f->rowCount() == 2 && field(d, "Mode") >= 0 &&
                f->item(field(d, "Mode"), 4)->text() == "ACTIVE" && field(d, "Temp") < 0 &&
                f->item(i, 1)->text() == "10" && f->item(i, 2)->text() == "km/h" &&
                f->item(i, 3)->text() == "5" &&
                d->findChild<QLabel *>("traceSignalIdentity")->text().contains("CAN0") &&
                d->findChild<QLabel *>("traceSignalProvenance")->text().contains(QStringLiteral("（匹配）")),
            "exact CAN0 payload, active mux branch, engineering value/unit/raw and recording-start match"))
        return 1;
    f->setCurrentCell(i, 0);
    if (!screens.isEmpty())
        check(QDir().mkpath(screens) && d->grab().save(QDir(screens).filePath("rx-frame-dbc-signals.png")),
              "capture native frame signal dialog with synthetic data");
    close(d);
    check(scope->seriesCount() == 0 && locked(), "cancel creates no curve and does not authorize anything");
    if (!check(w.bindWorkspaceView(readerId, "replay:CAN1", &err) && (d = open(rows[1].seq)) != nullptr,
               "real double-click follows exact second channel"))
        return 1;
    i = field(d, "Speed");
    f = d->findChild<QTableWidget *>("traceSignalFields");
    if (!check(i >= 0 && f->rowCount() == 1 && f->item(i, 1)->text() == "51" &&
                   f->item(i, 2)->text() == "rpm",
               "same ID/bytes/name decodes with CAN1 definition, not CAN0"))
        return 1;
    f->setCurrentCell(i, 0);
    d->findChild<QPushButton *>("traceSignalPlot")->click();
    settle(80);
    const auto csv = tmp.filePath("scope.csv");
    QFile exported(csv);
    check(w.workspaceViewVisible("scope") && scope->seriesCount() == 1 && w.selectedSeq() == rows[1].seq &&
              scope->exportCsv(csv, &err) && exported.open(QIODevice::ReadOnly),
          "chosen signal opens actual scope and shared exact sequence");
    const auto history = exported.readAll();
    int scanned = 0;
    bool exact = true;
    const auto lines = history.trimmed().split('\n');
    for (const auto &r : rows)
        if (r.channel == "CAN1") {
            ++scanned;
            const auto cols = lines.value(scanned).trimmed().split(',');
            const int raw = quint8(r.can.data[1]);
            exact &= cols.size() == 17 && cols.value(0) == "\"CAN1\"" && cols.value(1) == "\"0x321\"" &&
                     cols.value(2) == "standard" && cols.value(3) == "\"Speed\"" &&
                     cols.value(4) == "\"rpm\"" && cols.value(5) == QByteArray::number(r.seq) &&
                     cols.value(6) == QByteArray::number(r.monoNs) &&
                     cols.value(7) == QByteArray::number(r.epoch) &&
                     cols.value(8) == '"' + r.sourceKey.toUtf8() + '"' &&
                     cols.value(9) == QByteArray::number(r.sourceSeq) && cols.value(10) == "RX" &&
                     cols.value(11) == "1" && cols.value(12) == QByteArray::number(raw * 10 + 1) &&
                     cols.value(13) == QByteArray::number(raw);
        }
    check(exact && scanned == 6 && lines.size() == scanned + 1 && scope->retainedSampleCount() == scanned &&
              locked(),
          "all six exported samples have exact CAN1 source, original seq/time, direction, raw and physical "
          "values");
    if (!screens.isEmpty()) {
        auto *scale = scope->findChild<QComboBox *>("scopeTimeWindow");
        auto *focus = w.findChild<QAction *>("workspaceFocusAction");
        if (!check(scale && focus && focus->isEnabled(), "actual curve time and maximize controls available"))
            return 1;
        scale->setCurrentIndex(scale->findData(2));
        focus->trigger();
        settle(70);
        check(w.grab().save(QDir(screens).filePath("rx-linked-curve.png")),
              "capture actual linked signal scope in native workspace");
        focus->trigger();
        settle();
    }
    d = open(rows[1].seq);
    if (!check(d, "same source frame can be reopened"))
        return 1;
    d->findChild<QPushButton *>("traceSignalPlot")->click();
    settle();
    check(w.workspaceViewVisible("scope") && scope->seriesCount() == 1 && scope->retainedSampleCount() == 6 &&
              w.selectedSeq() == rows[1].seq && locked(),
          "duplicate subscription reuses the same six samples and exact cursor");
    if (!check(w.bindWorkspaceView(readerId, "replay:CAN0", &err),
               "return to original independent receive channel"))
        return 1;
    auto invalid = [&](quint64 seq, const QString &expected) {
        auto *dlg = open(seq);
        if (!dlg)
            return false;
        auto *state = dlg->findChild<QLabel *>("traceSignalState");
        bool valid = state->text().contains(expected) &&
                     !dlg->findChild<QPushButton *>("traceSignalPlot")->isEnabled() &&
                     !dlg->findChild<QTableWidget *>("traceSignalFields")->rowCount();
        close(dlg);
        return valid;
    };
    check(invalid(rows[3].seq, QStringLiteral("无法解码")) &&
              invalid(rows[4].seq, QStringLiteral("没有匹配")) &&
              invalid(rows[5].seq, QStringLiteral("没有匹配")),
          "truncated frame, extended ID alias and unknown ID never guess a decode");
    d = open(srcSeq);
    if (!check(d, "exact event reopened to test mid-dialog DBC replacement"))
        return 1;
    tx->loadDbc("CAN0", b, &err);
    settle();
    check(!d->findChild<QPushButton *>("traceSignalPlot")->isEnabled() &&
              d->findChild<QLabel *>("traceSignalState")->text().contains(QStringLiteral("已变化")),
          "live remap invalidates captured dialog action");
    close(d);
    d = open(srcSeq);
    if (!check(d, "current remapped frame is explicitly previewable"))
        return 1;
    auto *ack = d->findChild<QCheckBox *>("traceSignalCurrentDefinition");
    auto *plot = d->findChild<QPushButton *>("traceSignalPlot");
    check(ack->isVisible() && !plot->isEnabled() &&
              d->findChild<QLabel *>("traceSignalProvenance")->text().contains(QStringLiteral("不匹配")),
          "definition mismatches are visible and do not silently subscribe to a different scale");
    ack->setChecked(true);
    check(plot->isEnabled(), "explicit current-definition choice enables only a read-only plot");
    const auto old = srcSeq;
    check(w.openReplayAt(log, &err) && w.hub()->snapshot().at(0).seq == old,
          "reopening archive reuses raw sequence in a different scene");
    settle();
    check(!plot->isEnabled() && scope->seriesCount() == 1 && locked(),
          "stale modal cannot attach the new scene despite equal sequence");
    close(d);
    tx->applyConfig(QJsonObject{{"dbcPaths", QJsonObject{{"CAN0", ""}, {"CAN1", b}}}});
    w.bindWorkspaceView(readerId, "replay:CAN0", &err);
    check(invalid(srcSeq, QStringLiteral("未映射")) && scope->seriesCount() == 1 && hash(log) == digest &&
              locked(),
          "absent CAN0 definition never borrows CAN1; exact recording bytes untouched");
    // Historical TX is a direction in a synthetic text file only. No transmit API is called.
    const auto legacy = tmp.filePath("legacy-offline.jsonl");
    const auto line = [](const QJsonObject &o) {
        return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
    };
    QByteArray legacyBytes =
        line({{"type", "radardesk"}, {"schema", 1}, {"source", "mock"}, {"config", QJsonObject{}}});
    for (int k = 0; k < 2; ++k)
        legacyBytes += line({{"type", "event"},
                             {"seq", QString::number(77 + k)},
                             {"monoNs", QString::number(5 + k)},
                             {"channel", "CAN0"},
                             {"serial", false},
                             {"tx", bool(k)},
                             {"note", "OFFLINE DIRECTION FIXTURE"},
                             {"data64", "AQU="},
                             {"id", 801},
                             {"fd", false},
                             {"brs", false},
                             {"extended", false}});
    if (!check(put(legacy, legacyBytes) && tx->loadDbc("CAN0", b, &err) && w.openReplayAt(legacy, &err) &&
                   w.bindWorkspaceView(readerId, "replay:CAN0", &err),
               "native window opens independent legacy RX/TX fixture without transmission"))
        return 1;
    d = open(77);
    if (!check(d, "legacy raw RX row opens"))
        return 1;
    check(d->findChild<QCheckBox *>("traceSignalCurrentDefinition")->isVisible() &&
              !d->findChild<QPushButton *>("traceSignalPlot")->isEnabled() &&
              d->findChild<QLabel *>("traceSignalProvenance")->text().contains(QStringLiteral("无法比较")),
          "unknown starting provenance is not called a match");
    close(d);
    // The keyboard opens the same preview without mouse menu/implicit RX fallback.
    w.showWorkspaceView(readerId);
    w.activateWindow();
    settle();
    t->setFocus();
    for (int r = 0; r < t->model()->rowCount(); ++r)
        if (t->model()->index(r, 0).data(Qt::UserRole + 1).toULongLong() == 78)
            t->setCurrentIndex(t->model()->index(r, 0));
    if (!check(t->currentIndex().data(Qt::UserRole + 1).toULongLong() == 78,
               "keyboard fixture selects exact archived TX row before activation"))
        return 1;
    key(t, Qt::Key_Return);
    settle();
    d = w.findChild<QDialog *>("traceSignalDialog");
    if (!check(d && d->isVisible(),
               "Enter activates the exact selected row through the real keyboard shortcut"))
        return 1;
    check(d->findChild<QLabel *>("traceSignalIdentity")->text().contains("TX") && field(d, "Speed") >= 0 &&
              !d->findChild<QPushButton *>("traceSignalPlot")->isEnabled() &&
              !d->findChild<QCheckBox *>("traceSignalCurrentDefinition")->isVisible() &&
              scope->seriesCount() == 1 && locked(),
          "captured TX values are preview-only, never offered as an RX curve or a send");
    close(d);
    // A real maximum-length read-only FD capture. Mouse context belongs to
    // the row at the pointer; keyboard context belongs to the selected row
    // independently of pointer location. Distinct first/last bytes expose
    // an incorrect row immediately, including the bytes clipped by a narrow pane.
    const auto fdLog=tmp.filePath("keyboard-fd64.jsonl");
    EventHub fdFixture;
    if(!check(fdFixture.startRecording(fdLog,&err),"start isolated 64B recording"))return 1;
    QByteArray bytesA,bytesB;
    for(int i=0;i<64;++i){bytesA.append(char(i));bytesB.append(char(255-i));}
    for(const auto &data:{bytesA,bytesB}){
        RawEvent e;e.channel="CAN0";e.can.id=0x456;e.can.fd=true;e.can.brs=true;e.can.data=data;
        fdFixture.injectMock(e);settle(5);
    }
    fdFixture.stopRecording();
    const auto fdDigest=hash(fdLog);
    if(!check(!fdDigest.isEmpty() && w.openReplayAt(fdLog,&err) && w.hub()->snapshot().size()==2 &&
              w.bindWorkspaceView(readerId,"replay:CAN0",&err)&&locked(),
              "strict reopen of two exact 64B RX rows, still locked"))return 1;
    auto *fdPane=w.findChild<QWidget *>("workspacePane_"+readerId);
    auto *fdTrace=fdPane?fdPane->findChild<TracePanel *>():nullptr;
    auto *fdTable=fdPane?fdPane->findChild<QTableView *>("traceTable"):nullptr;
    if(!check(fdTrace&&fdTable,"actual independent FD receive table"))return 1;
    fdTrace->showAggregate(false);w.showWorkspaceView(readerId);settle(50);
    auto *inspectorDock=w.findChild<QDockWidget *>("propertyDock");
    auto *inspector=w.findChild<QTextBrowser *>("eventInspector");
    auto *copyHex=w.findChild<QPushButton *>("inspectorCopyHex");
    if(!check(inspectorDock&&inspector&&copyHex,"real original-event inspector and HEX button"))return 1;
    inspectorDock->show();inspectorDock->raise();settle(40);
    const auto observed=w.hub()->snapshot();
    const auto seqA=observed.at(0).seq,seqB=observed.at(1).seq;
    auto rowIndex=[&](quint64 seq){
        for(int r=0;r<fdTable->model()->rowCount();++r){
            auto ix=fdTable->model()->index(r,0);
            if(ix.data(Qt::UserRole+1).toULongLong()==seq)return ix;
        }
        return QModelIndex{};
    };
    const auto ixA=rowIndex(seqA),ixB=rowIndex(seqB);
    if(!check(ixA.isValid()&&ixB.isValid(),"both full-length rows visible in the model"))return 1;
    auto select=[&](const QModelIndex &ix){
        fdTable->setFocus();fdTable->setCurrentIndex(ix);
        fdTable->selectionModel()->select(ix,QItemSelectionModel::ClearAndSelect|QItemSelectionModel::Rows);
        fdTable->scrollTo(ix,QAbstractItemView::EnsureVisible);
        settle(25);
        return fdTable->currentIndex().data(Qt::UserRole+1)==ix.data(Qt::UserRole+1)&&w.selectedSeq()==ix.data(Qt::UserRole+1).toULongLong();
    };
    auto hitPos=[&](const QModelIndex &ix){
        fdTable->scrollTo(ix,QAbstractItemView::EnsureVisible);settle(15);
        return fdTable->visualRect(ix).intersected(fdTable->viewport()->rect()).center();
    };
    const QString sentinel=QStringLiteral("clipboard fixture sentinel");
    auto copyFromContext=[&](QContextMenuEvent::Reason reason,const QPoint &point){
        QApplication::clipboard()->setText(sentinel);
        bool chosen=false;
        QTimer pick,guard;pick.setInterval(15);guard.setSingleShot(true);
        QObject::connect(&guard,&QTimer::timeout,&guard,[]{
            if(auto *m=qobject_cast<QMenu *>(QApplication::activePopupWidget()))m->hide();
        });
        QObject::connect(&pick,&QTimer::timeout,&pick,[&]{
            auto *m=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if(!m)return;
            for(auto *a:m->actions())if(a->text()==QStringLiteral("复制完整 HEX")){
                chosen=true;pick.stop();m->setActiveAction(a);key(m,Qt::Key_Return);return;
            }
        });
        pick.start();guard.start(1000);
        QContextMenuEvent context(reason,point,fdTable->viewport()->mapToGlobal(point));
        QApplication::sendEvent(fdTable->viewport(),&context);
        pick.stop();guard.stop();settle(15);
        return qMakePair(chosen,QApplication::clipboard()->text());
    };
    const QString rawA=hexBytes(bytesA),rawB=hexBytes(bytesB);
    if(!check(select(ixA)&&copyHex->isVisible()&&copyHex->isEnabled()&&
              inspector->toPlainText().contains(rawA)&&inspector->toPlainText().contains(QStringLiteral("64")),
              "selected older 64B frame shows full original data in the real inspector"))return 1;
    QApplication::clipboard()->setText(sentinel);copyHex->click();settle();
    check(QApplication::clipboard()->text()==rawA,"actual Inspector HEX copies all 64 bytes of selected older row");
    const QPoint pointerA=hitPos(ixA),pointerB=hitPos(ixB);
    if(!check(fdTable->indexAt(pointerA).data(Qt::UserRole+1).toULongLong()==seqA&&
              fdTable->indexAt(pointerB).data(Qt::UserRole+1).toULongLong()==seqB,
              "mouse locations point at two distinct visible rows"))return 1;
    const auto mouseA=copyFromContext(QContextMenuEvent::Mouse,pointerA);
    const auto mouseB=copyFromContext(QContextMenuEvent::Mouse,pointerB);
    check(mouseA.first&&mouseA.second==rawA&&mouseB.first&&mouseB.second==rawB,
          "actual mouse menus copy exact full 64B of each pointed-to row");
    if(!check(select(ixA),"restore keyboard focus to the older row while pointer context can refer to another"))return 1;
    const auto keyboardOther=copyFromContext(QContextMenuEvent::Keyboard,pointerB);
    check(keyboardOther.first&&keyboardOther.second==rawA,
          "keyboard context must copy the selected row, not a different row underneath the pointer");
    QPoint blank(-1,-1);
    for(int y=fdTable->viewport()->height()-2;y>=0;--y){
        const QPoint p(pointerA.x(),y);
        if(!fdTable->indexAt(p).isValid()){blank=p;break;}
    }
    check(select(ixA),"keep selected older row before keyboard context without a row under pointer");
    const auto keyboardBlank=copyFromContext(QContextMenuEvent::Keyboard,blank);
    check(keyboardBlank.first&&keyboardBlank.second==rawA,
          "keyboard context still reaches full HEX with no row underneath the pointer");
    const auto mouseBlank=copyFromContext(QContextMenuEvent::Mouse,blank);
    check(!mouseBlank.first&&mouseBlank.second==sentinel,"mouse on blank area must not act on the previously selected row");
    fdTable->clearSelection();fdTable->setCurrentIndex(QModelIndex{});
    const auto keyboardNone=copyFromContext(QContextMenuEvent::Keyboard,pointerB);
    check(!keyboardNone.first&&keyboardNone.second==sentinel,
          "keyboard context with no valid current row cannot copy an arbitrary pointer row");
    check(select(ixA),"restore exact old event for visible tooltip");
    const auto tooltipIndex=fdTable->model()->index(ixA.row(),3);
    const auto tipPos=hitPos(tooltipIndex);
    const auto tip=tooltipIndex.data(Qt::ToolTipRole).toString();
    QHelpEvent hover(QEvent::ToolTip,tipPos,fdTable->viewport()->mapToGlobal(tipPos));
    QApplication::sendEvent(fdTable->viewport(),&hover);settle(15);
    check(tip.contains(rawA)&&QToolTip::text()==tip,"actual row hover keeps every original payload byte");
    QToolTip::hideText();
    if(!screens.isEmpty())check(w.grab().save(QDir(screens).filePath("rx-keyboard-fd64.png")),
                                "actual narrow-window 64B receive/inspector screenshot");
    check(hash(fdLog)==fdDigest&&hash(log)==digest&&w.selectedSeq()==seqA&&locked(),
          "all original recordings unchanged, no hardware or output permission");
    qInfo() << "RX SIGNAL LINK" << checks << (pass ? "ALL PASS" : "FAIL");
    return pass ? 0 : 1;
}
} // namespace rd
