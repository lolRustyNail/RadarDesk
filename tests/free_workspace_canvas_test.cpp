// SPDX-License-Identifier: MIT
#include "ui/free_workspace_canvas.h"
#include "ui/theme.h"
#include <QApplication>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QJsonArray>
#include <QImage>
#include <QPalette>
#include <QPixmap>
#include <cmath>
#include <QLabel>
#include <QLineEdit>
#include <QMdiSubWindow>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionTitleBar>
#include <QToolButton>
#include <QKeyEvent>
#include <QVBoxLayout>
#include <cstdio>

using namespace rd;
namespace {
int checks=0, failures=0;
void check(bool ok, const char *what) {
    ++checks;
    if(!ok){++failures;std::fprintf(stderr,"FAIL %s\n",what);std::fflush(stderr);}
}
void settle(){for(int i=0;i<5;++i)QCoreApplication::processEvents();}
void event(QWidget *w,QEvent::Type type,const QPoint &global,Qt::MouseButton button,Qt::MouseButtons buttons,
           Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    const QPoint local=w->mapFromGlobal(global);
    QMouseEvent mouse(type,QPointF(local),QPointF(w->mapTo(w->window(),local)),QPointF(global),
                      button,buttons,modifiers);
    QApplication::sendEvent(w,&mouse);
}
void mouseDrag(QWidget *w,QPoint start,QPoint delta,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
    // Qt's QMdiSubWindow recomputes native resize hit regions on its 200ms
    // resize timer. Process the real event loop after the prior resize; then
    // move the pointer from the interior onto its title/frame as a user does.
    QEventLoop loop;QTimer::singleShot(250,&loop,&QEventLoop::quit);loop.exec();
    const QPoint global=w->mapToGlobal(start);
    event(w,QEvent::MouseMove,w->mapToGlobal(w->rect().center()),Qt::NoButton,Qt::NoButton);
    event(w,QEvent::MouseMove,global,Qt::NoButton,Qt::NoButton);
    event(w,QEvent::MouseButtonPress,global,Qt::LeftButton,Qt::LeftButton,modifiers);
    for(int i=1;i<=4;++i)event(w,QEvent::MouseMove,global+delta*i/4,Qt::NoButton,Qt::LeftButton,modifiers);
    event(w,QEvent::MouseButtonRelease,global+delta,Qt::LeftButton,Qt::NoButton,modifiers);
    settle();
}
bool clickNativeTitleButton(QMdiSubWindow *w,QStyle::SubControl control){
    QEventLoop loop;QTimer::singleShot(260,&loop,&QEventLoop::quit);loop.exec();
    QStyleOptionTitleBar opt;opt.initFrom(w);opt.titleBarFlags=w->windowFlags();
    opt.titleBarState=int(w->windowState());opt.subControls=QStyle::SC_All;opt.text=w->windowTitle();
    const int border=w->isMaximized()||w->style()->styleHint(QStyle::SH_TitleBar_NoBorder,&opt,w)?0:4;
    const int h=w->style()->pixelMetric(QStyle::PM_TitleBarHeight,&opt,w);
    opt.rect=QRect(border,border,w->width()-2*border,h);
    const auto target=w->style()->subControlRect(QStyle::CC_TitleBar,&opt,control,w);
    if(!target.isValid()||!w->rect().contains(target.center()))return false;
    const auto global=w->mapToGlobal(target.center());
    event(w,QEvent::MouseMove,w->mapToGlobal(w->rect().center()),Qt::NoButton,Qt::NoButton);
    event(w,QEvent::MouseMove,global,Qt::NoButton,Qt::NoButton);
    event(w,QEvent::MouseButtonPress,global,Qt::LeftButton,Qt::LeftButton);
    event(w,QEvent::MouseButtonRelease,global,Qt::LeftButton,Qt::NoButton);
    settle();return true;
}
double luminosity(const QColor &color){
    const auto linear=[](double v){return v<=0.04045?v/12.92:std::pow((v+0.055)/1.055,2.4);};
    return 0.2126*linear(color.redF())+0.7152*linear(color.greenF())+0.0722*linear(color.blueF());
}
double contrast(const QColor &a,const QColor &b){
    const double la=luminosity(a),lb=luminosity(b);
    return (qMax(la,lb)+0.05)/(qMin(la,lb)+0.05);
}
bool titleContrast(FreeWorkspaceCanvas &canvas,QMdiSubWindow *w,bool active){
    QStyleOptionTitleBar opt;opt.initFrom(w);opt.titleBarFlags=w->windowFlags();
    opt.titleBarState=int(w->windowState());opt.subControls=QStyle::SC_All;opt.text=w->windowTitle();
    const int border=w->style()->styleHint(QStyle::SH_TitleBar_NoBorder,&opt,w)?0:4;
    const int h=w->style()->pixelMetric(QStyle::PM_TitleBarHeight,&opt,w);
    opt.rect=QRect(border,border,w->width()-2*border,h);
    // Capture the parent canvas composite exactly as the application exposes
    // it. A child-only grab can repaint with a different palette cache and
    // conceal a stale native titlebar after an application-wide theme switch.
    const QPixmap pix=canvas.grab();const auto image=pix.toImage();
    if(image.isNull())return false;
    const auto sample=[&](QPoint p){const qreal d=pix.devicePixelRatio();p=w->mapTo(&canvas,p);
        return image.pixelColor(qBound(0,qRound(p.x()*d),image.width()-1),
                                qBound(0,qRound(p.y()*d),image.height()-1));};
    // A blank section just after the system icon, far from the centered title
    // and buttons. Grab the actual native chrome, not merely palette values.
    const auto bg=sample(QPoint(border+32,border+h/2));
    const QColor text=active?QColor(Qt::white):w->palette().color(QPalette::Active,QPalette::Text);
    const QColor glyph=active?QColor(Qt::white):QColor(Qt::black);
    const auto close=w->style()->subControlRect(QStyle::CC_TitleBar,&opt,QStyle::SC_TitleBarCloseButton,w);
    if(!close.isValid())return false;
    // Verify the actual close X has foreground-colored pixels in its center.
    bool glyphPainted=false;
    for(int dy=-2;dy<=2;++dy)for(int dx=-2;dx<=2;++dx){
        const double l=luminosity(sample(close.center()+QPoint(dx,dy)));
        glyphPainted|=active?l>0.85:l<0.08;
    }
    const auto intended=w->palette().color(QPalette::Active,active?QPalette::Highlight:QPalette::Window);
    const auto maxChannelDelta=qMax(qAbs(bg.red()-intended.red()),
        qMax(qAbs(bg.green()-intended.green()),qAbs(bg.blue()-intended.blue())));
    const auto ratio=contrast(bg,text),glyphRatio=contrast(bg,glyph);
    std::fprintf(stderr,"native %s title background %s (role %s), text contrast %.2f, glyph %.2f, close painted %d\n",
                 active?"active":"inactive",qPrintable(bg.name()),qPrintable(intended.name()),ratio,glyphRatio,int(glyphPainted));
    return ratio>=4.5&&glyphRatio>=3.0&&glyphPainted&&maxChannelDelta<=24;
}
bool crispCompactEdges(QMdiSubWindow *w, bool active, const QColor &body) {
    const auto &tokens=theme::tokens();
    const QColor stroke=active?tokens.accent:tokens.line;
    // This is an actual native widget screenshot; inspect physical pixels
    // rather than merely checking palette values or the four-pixel handles.
    const QPixmap pix=w->grab();const auto img=pix.toImage();
    if(img.isNull())return false;
    const qreal dpr=pix.devicePixelRatio();
    const int maxStroke=int(std::ceil(dpr));
    const int x=img.width()/4,y=img.height()/2;
    const auto run=[&](int sx,int sy,int dx,int dy){
        int count=0;
        while(sx>=0&&sy>=0&&sx<img.width()&&sy<img.height()&&
              img.pixelColor(sx,sy)==stroke){
            ++count;sx+=dx;sy+=dy;
        }
        return count;
    };
    const int left=run(0,y,1,0),right=run(img.width()-1,y,-1,0);
    const int top=run(x,0,0,1),bottom=run(x,img.height()-1,0,-1);
    const int inside=qMax(1,qRound(2.5*dpr));
    const auto leftFill=img.pixelColor(inside,y),rightFill=img.pixelColor(img.width()-1-inside,y);
    const auto topFill=img.pixelColor(x,inside),bottomFill=img.pixelColor(x,img.height()-1-inside);
    const auto gripFill=img.pixelColor(x,qRound(10*dpr));
    const auto gripLast=img.pixelColor(x,qRound(15*dpr));
    const auto sideGrip=img.pixelColor(inside,qRound(9*dpr));
    std::fprintf(stderr,
        "compact %s DPR %.2f stroke %s physical L/T/R/B %d/%d/%d/%d, inner %s/%s/%s/%s grip %s/%s side-grip %s\n",
        active?"active":"inactive",double(dpr),qPrintable(stroke.name()),left,top,right,bottom,
        qPrintable(leftFill.name()),qPrintable(topFill.name()),qPrintable(rightFill.name()),
        qPrintable(bottomFill.name()),qPrintable(gripFill.name()),qPrintable(gripLast.name()),
        qPrintable(sideGrip.name()));
    if(left==0||top==0||right==0||bottom==0){
        std::fprintf(stderr,"edge raw left %s,%s,%s,%s top %s,%s,%s,%s\n",
            qPrintable(img.pixelColor(0,y).name()),qPrintable(img.pixelColor(1,y).name()),
            qPrintable(img.pixelColor(2,y).name()),qPrintable(img.pixelColor(3,y).name()),
            qPrintable(img.pixelColor(x,0).name()),qPrintable(img.pixelColor(x,1).name()),
            qPrintable(img.pixelColor(x,2).name()),qPrintable(img.pixelColor(x,3).name()));
        const auto id=w->objectName().mid(QString("freeWorkspaceWindow_").size());
        if(auto *handle=w->findChild<QWidget*>("freeWorkspaceCompactResize_"+id+"_l")){
            for(auto *child:handle->findChildren<QWidget*>()){
                const auto r=child->geometry();
                std::fprintf(stderr,"edge child %d,%d %dx%d palette %s visible=%d\n",
                    r.x(),r.y(),r.width(),r.height(),qPrintable(child->palette().color(QPalette::Window).name()),int(child->isVisible()));
            }
        }
    }
    const bool corners=img.pixelColor(0,0)==stroke&&img.pixelColor(img.width()-1,0)==stroke&&
        img.pixelColor(0,img.height()-1)==stroke&&img.pixelColor(img.width()-1,img.height()-1)==stroke;
    return left>=1&&left<=maxStroke&&right>=1&&right<=maxStroke&&
           top>=1&&top<=maxStroke&&bottom>=1&&bottom<=maxStroke&&corners&&
           leftFill==body&&rightFill==body&&bottomFill==body&&topFill==tokens.chrome&&
           gripFill==tokens.chrome&&gripLast==tokens.chrome&&sideGrip==tokens.chrome;
}
QWidget *sourceHeaderFixture() {
    auto *body=new QWidget;
    body->setMinimumSize(360,420);
    auto *layout=new QVBoxLayout(body);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    auto *header=new QWidget(body);header->setObjectName("sourcePaneHeader");
    header->setFixedHeight(26);theme::setRole(header,"toolbar");
    layout->addWidget(header);
    layout->addWidget(new QLineEdit(QStringLiteral("Source data"),body));
    layout->addStretch(1);
    return body;
}
QColor sidePixel(QMdiSubWindow *w,int logicalY){
    const QPixmap pix=w->grab();const auto image=pix.toImage();
    const qreal dpr=pix.devicePixelRatio();
    return image.pixelColor(qRound(2.5*dpr),qRound(logicalY*dpr));
}
bool sameBodyPalette(const QPalette &a,const QPalette &b){
    for(const auto group:{QPalette::Active,QPalette::Inactive,QPalette::Disabled})
        for(const auto role:{QPalette::Window,QPalette::Highlight,QPalette::Text,QPalette::HighlightedText,
                             QPalette::Base,QPalette::WindowText,QPalette::ButtonText})
            if(a.color(group,role)!=b.color(group,role))return false;
    return true;
}
QRect rect(const QJsonObject &snapshot,const QString &id){
    const auto o=snapshot.value("windows").toObject().value(id).toObject();
    return QRect(o.value("x").toInt(),o.value("y").toInt(),o.value("w").toInt(),o.value("h").toInt());
}
bool near(const QRect &a,const QRect &b,int tolerance=3){
    return qAbs(a.x()-b.x())<=tolerance&&qAbs(a.y()-b.y())<=tolerance&&
           qAbs(a.width()-b.width())<=tolerance&&qAbs(a.height()-b.height())<=tolerance;
}
void printRect(const char *label,const QRect &r){
    std::fprintf(stderr,"%s (%d,%d %dx%d)\n",label,r.x(),r.y(),r.width(),r.height());
}
QJsonObject node(QJsonObject snapshot,const QString&id){return snapshot.value("windows").toObject().value(id).toObject();}
}

int main(int argc,char **argv){
    QApplication app(argc,argv);
    theme::apply(app,theme::Density::Compact,theme::Appearance::Light);
    FreeWorkspaceCanvas canvas;
    canvas.resize(1100,720);canvas.show();settle();
    auto *a=new QLabel(QStringLiteral("独立 Trace（测试数据）"));
    a->setMinimumSize(720,390);
    auto *b=new QLineEdit(QStringLiteral("独立日志视图"));
    a->ensurePolished();b->ensurePolished();
    const auto lightA=a->palette(),lightB=b->palette();
    QPointer<QWidget> aGuard(a),bGuard(b);
    check(canvas.addControl("trace",QStringLiteral("Trace / CAN0"),a),"add actual native trace window");
    check(canvas.addControl("log",QStringLiteral("Log / CAN0"),b),"add actual native log window");
    auto *wa=canvas.window("trace"),*wb=canvas.window("log");
    check(wa&&wb&&wa!=wb&&canvas.controlIds().size()==2,"independent native subwindows");
    if(!wa||!wb)return 1;
    check(!canvas.addControl("trace","duplicate",a)&&!canvas.addControl("duplicate","same body",a),
          "reject duplicate ids or adopted content");
    check(wa->minimumWidth()==252&&wa->minimumHeight()==164,"outer native minimum independent of content width");
    check(wa->findChild<QScrollArea*>("freeWorkspaceScroll_trace")!=nullptr,"per-control scroll host");
    // Programmatic fixture positions only; user move/resize below are delivered
    // through native title/edge QMouseEvent handlers, no geometry fallback.
    const QRect initial(40,40,300,200),neighbor(500,40,300,200);
    wa->setGeometry(initial);wb->setGeometry(neighbor);canvas.activateControl("trace");settle();
    const QPoint title(100,wa->style()->pixelMetric(QStyle::PM_TitleBarHeight,nullptr,wa)/2);
    mouseDrag(wa,title,{155,3});
    check(wa->geometry()==initial.translated(160,0)&&wb->geometry()==neighbor,"snap adjacent frames and align tops");
    wa->setGeometry(initial);
    mouseDrag(wa,wa->rect().bottomRight()-QPoint(1,1),{155,0});
    check(wa->geometry()==initial.adjusted(0,0,160,0),"resize snaps only moving edge");
    wa->setGeometry(initial);
    mouseDrag(wa,title,{155,3},Qt::AltModifier);
    check(wa->geometry()==initial.translated(155,3),"Alt bypasses snapping");
    canvas.setSnappingEnabled(false);wa->setGeometry(initial);
    mouseDrag(wa,title,{-35,-35});
    check(wa->geometry()==initial.translated(-35,-35),"snapping switch off");
    canvas.setSnappingEnabled(true);wa->setGeometry(initial);
    mouseDrag(wa,title,{-35,-35});
    check(wa->geometry()==QRect(0,0,300,200),"snap to viewport");
    wa->setGeometry(35,40,380,250);wb->setGeometry(560,320,340,230);
    canvas.activateControl("trace");settle();
    check(sameBodyPalette(a->palette(),lightA)&&sameBodyPalette(b->palette(),lightB),
          "light body and editor palettes unaffected by native title chrome");
    check(titleContrast(canvas,wa,true)&&titleContrast(canvas,wb,false),
          "actual light active/inactive title text and native close glyph have readable contrast");
    auto pa=wa->geometry(),pb=wb->geometry();
    const int titleHeight=wa->style()->pixelMetric(QStyle::PM_TitleBarHeight,nullptr,wa);
    mouseDrag(wa,QPoint(100,qMax(8,titleHeight/2)),QPoint(90,55));
    auto moved=wa->geometry();
    printRect("native title before",pa);printRect("native title after",moved);
    check(near(moved,pa.translated(90,55)),"native titlebar mouse drag moves one pane");
    check(wb->geometry()==pb,"other pane geometry unaffected by title drag");

    const auto beforeResize=wa->geometry();
    mouseDrag(wa,wa->rect().bottomRight()-QPoint(1,1),QPoint(95,65));
    const auto resized=wa->geometry();
    printRect("native edge before",beforeResize);printRect("native edge after",resized);
    check(resized.width()>=beforeResize.width()+90&&resized.height()>=beforeResize.height()+60&&
          resized.topLeft()==beforeResize.topLeft(),"native bottom-right edge drag resizes one pane");
    check(wb->geometry()==pb,"other pane geometry unaffected by edge resize");
    // First drag to a feasible small rectangle; native QMdi rejects wildly
    // out-of-range pointer positions instead of teleporting to its minimum.
    // Then attempt to cross the actual minimum: either clamping or retaining
    // the last valid rectangle is acceptable, never stretching the content host.
    mouseDrag(wa,wa->rect().bottomRight()-QPoint(1,1),
              QPoint(258-resized.width(),170-resized.height()));
    check(wa->width()<=262&&wa->height()<=174,"native edge drag reaches a small usable window");
    mouseDrag(wa,wa->rect().bottomRight()-QPoint(1,1),QPoint(-24,-24));
    const auto shrunk=wa->geometry();
    printRect("native constrained",shrunk);
    check(shrunk.width()>=252&&shrunk.width()<=270&&shrunk.height()>=164&&shrunk.height()<=182,
          "native resize stops at small minimum, not body minimum");
    auto *scroll=wa->findChild<QScrollArea*>("freeWorkspaceScroll_trace");
    check(scroll&&scroll->horizontalScrollBar()->maximum()>0&&scroll->verticalScrollBar()->maximum()>0,
          "wide/tall body scrolls in small window rather than forcing other geometry");
    check(wb->geometry()==pb,"small independent pane does not alter neighbor");

    int visSignals=0,activeSignals=0;
    QObject::connect(&canvas,&FreeWorkspaceCanvas::controlVisibilityChanged,[&](const QString&,bool){++visSignals;});
    QObject::connect(&canvas,&FreeWorkspaceCanvas::controlActivated,[&](const QString&){++activeSignals;});
    const auto closedGeometry=wa->geometry();
    check(clickNativeTitleButton(wa,QStyle::SC_TitleBarCloseButton),"actual mouse click native close button rectangle");
    check(!canvas.controlVisible("trace")&&canvas.window("trace")==wa&&aGuard&&visSignals==1,
          "native close mouse action hides and retains same control/subwindow");
    check(canvas.activeControl()=="log","hiding active control focuses remaining one");
    canvas.setControlVisible("trace",true);settle();
    check(canvas.controlVisible("trace")&&wa->geometry()==closedGeometry&&aGuard&&visSignals==2,
          "reopen hidden control restores exact geometry and original content");
    canvas.hide();settle();
    check(canvas.controlVisible("trace")&&canvas.controlVisible("log")&&visSignals==2,
          "temporarily hidden host preserves logical visibility, no signal");
    canvas.show();settle();
    check(canvas.controlVisible("trace")&&visSignals==2,"host show emits no logical visibility change");

    canvas.activateControl("trace");settle();
    const auto norm=rect(canvas.presentation(),"trace");
    check(clickNativeTitleButton(wa,QStyle::SC_TitleBarMaxButton)&&wa->isMaximized(),
          "actual native maximize button click works with palette-only chrome");
    check(clickNativeTitleButton(wa,QStyle::SC_TitleBarNormalButton)&&!wa->isMaximized()&&
          near(rect(canvas.presentation(),"trace"),norm),
          "actual native restore button click restores same normal geometry");
    canvas.toggleFocused();settle();
    const auto maximized=canvas.presentation();
    check(wa->isMaximized()&&node(maximized,"trace").value("maximized").toBool(),
          "focused control maximizes natively");
    check(near(rect(maximized,"trace"),norm),"maximized snapshot preserves normal rectangle");
    canvas.toggleFocused();settle();
    check(!wa->isMaximized()&&near(rect(canvas.presentation(),"trace"),norm),
          "focused native restore returns original normal rectangle");
    check(canvas.applyPresentation(maximized),"restore maximized snapshot");
    settle();
    check(wa->isMaximized()&&near(rect(canvas.presentation(),"trace"),norm),"restored maximized state/normal rectangle");
    canvas.toggleFocused();settle();

    // Compact chrome is a per-control presentation preference, not a new
    // window or data pane. Fixtures are positioned once; gestures below
    // move/resize only through their real mouse event targets.
    wa->setGeometry(80,60,430,300);wb->setGeometry(600,320,340,230);
    canvas.activateControl("log");settle();
    const auto compactBase=rect(canvas.presentation(),"trace");
    const int normalContentTop=scroll->mapTo(wa,QPoint(0,0)).y();
    const auto originalNeighbor=wb->geometry();
    const auto baseOrder=canvas.presentation().value("order");
    check(!canvas.setControlCompact("missing",true)&&!canvas.controlCompact("missing"),
          "unknown compact control rejected");
    check(canvas.setControlCompact("trace",true)&&canvas.controlCompact("trace"),
          "compact titleless preference changes existing control");
    settle();
    auto *compactGrip=wa->findChild<QWidget*>("freeWorkspaceCompactGrip_trace");
    auto *compactBR=wa->findChild<QWidget*>("freeWorkspaceCompactResize_trace_br");
    auto *compactTL=wa->findChild<QWidget*>("freeWorkspaceCompactResize_trace_tl");
    auto *restoreTitle=wa->findChild<QToolButton*>("freeWorkspaceCompactRestore_trace");
    check(canvas.window("trace")==wa&&aGuard&&canvas.activeControl()=="log"&&
          rect(canvas.presentation(),"trace")==compactBase&&wb->geometry()==originalNeighbor&&
          canvas.presentation().value("order")==baseOrder,
          "inactive compact toggle preserves identity/geometry/stacking/active and neighbor");
    check((wa->windowFlags()&Qt::FramelessWindowHint)&&wa->widget()->geometry().top()==0&&
          compactGrip&&compactGrip->isVisible()&&compactGrip->height()==12&&compactBR&&compactBR->isVisible()&&compactBR->size()==QSize(4,4)&&
          compactTL&&compactTL->isVisible()&&restoreTitle&&restoreTitle->isVisible()&&
          restoreTitle->size()==QSize(22,12)&&restoreTitle->iconSize()==QSize(11,11)&&
          !restoreTitle->accessibleName().isEmpty(),
          "actual native title/frame absent, thin titleless drag strip and accessible edge/restore controls");
    if(!compactGrip||!compactBR||!compactTL||!restoreTitle)return 1;
    const int compactContentTop=scroll->mapTo(wa,QPoint(0,0)).y();
    std::fprintf(stderr,"native top %d px, compact top %d px, recovered %d px\n",normalContentTop,compactContentTop,normalContentTop-compactContentTop);
    check(compactContentTop<=16&&normalContentTop-compactContentTop>=8,
          "compact source starts within 16 logical pixels and recovers at least 8 vertical pixels");
    check(wa->findChild<QScrollArea*>("freeWorkspaceScroll_trace")==scroll&&scroll->widget()==a,
          "compact mode retains exact scrolling host and adopted body");
    check(crispCompactEdges(wa,false,theme::tokens().canvas),
          "actual inactive light compact outer outline is one logical pixel, seamless interior/grip/corners");
    mouseDrag(compactGrip,compactGrip->rect().center(),QPoint(55,35));
    auto cMoved=rect(canvas.presentation(),"trace");
    printRect("compact titleless drag",cMoved);
    check(cMoved==compactBase.translated(55,35)&&wb->geometry()==originalNeighbor&&canvas.activeControl()=="trace",
          "real thin grip drag moves only compact pane and activates it");
    check(crispCompactEdges(wa,true,theme::tokens().canvas),
          "actual active compact accent remains exactly one logical pixel with unchanged fills");
    mouseDrag(compactBR,compactBR->rect().center(),QPoint(originalNeighbor.left()-cMoved.right()-6,0));
    check(wa->geometry().right()+1==originalNeighbor.left()&&wa->geometry().topLeft()==cMoved.topLeft(),
          "compact resize joins neighbor without overlap");
    wa->setGeometry(cMoved);
    mouseDrag(compactBR,compactBR->rect().center(),QPoint(60,40));
    auto cGrown=rect(canvas.presentation(),"trace");
    printRect("compact BR resize",cGrown);
    check(cGrown.topLeft()==cMoved.topLeft()&&cGrown.size()==cMoved.size()+QSize(60,40)&&
          wb->geometry()==originalNeighbor,"actual compact bottom-right edge grows only one control");
    mouseDrag(compactTL,compactTL->rect().center(),QPoint(-30,-25));
    auto cCorner=rect(canvas.presentation(),"trace");
    check(cCorner.topLeft()==cGrown.topLeft()-QPoint(30,25)&&cCorner.bottomRight()==cGrown.bottomRight()&&
          wb->geometry()==originalNeighbor,"actual compact top-left edge anchors opposite corner");
    mouseDrag(compactBR,compactBR->rect().center(),QPoint(-1000,-1000));
    auto cShrunk=rect(canvas.presentation(),"trace");
    printRect("compact constrained",cShrunk);
    check(cShrunk.size()==QSize(252,164)&&wb->geometry()==originalNeighbor&&
          scroll->horizontalScrollBar()->maximum()>0&&scroll->verticalScrollBar()->maximum()>0,
          "compact mouse resize clamps at minimum and preserves scrollable body/neighbor");
    // The titleless drag strip uses the real native maximize state on double
    // click; this remains independent of its ordinary drag gesture.
    event(compactGrip,QEvent::MouseButtonDblClick,compactGrip->mapToGlobal(compactGrip->rect().center()),
          Qt::LeftButton,Qt::LeftButton);settle();
    check(wa->isMaximized()&&rect(canvas.presentation(),"trace")==cShrunk,
          "actual compact grip double click maximizes and remembers normal geometry");
    event(compactGrip,QEvent::MouseButtonDblClick,compactGrip->mapToGlobal(compactGrip->rect().center()),
          Qt::LeftButton,Qt::LeftButton);settle();
    check(!wa->isMaximized()&&rect(canvas.presentation(),"trace")==cShrunk,
          "actual compact grip double click restores same normal rectangle");
    int titleRequests=0;QString requestedId;bool requestedCompact=true;
    QObject::connect(&canvas,&FreeWorkspaceCanvas::controlCompactRequested,
                     [&](const QString &id,bool compact){++titleRequests;requestedId=id;requestedCompact=compact;});
    const auto restoreGlobal=restoreTitle->mapToGlobal(restoreTitle->rect().center());
    event(restoreTitle,QEvent::MouseButtonPress,restoreGlobal,Qt::LeftButton,Qt::LeftButton);
    event(restoreTitle,QEvent::MouseButtonRelease,restoreGlobal,Qt::LeftButton,Qt::NoButton);settle();
    check(titleRequests==1&&requestedId=="trace"&&!requestedCompact&&canvas.controlCompact("trace"),
          "actual restore button requests main persistence once, never silently changes preference");
    check(canvas.setControlCompact("trace",false),"restore ordinary native title");settle();
    check(!canvas.controlCompact("trace")&&!(wa->windowFlags()&Qt::FramelessWindowHint)&&
          compactGrip->isHidden()&&compactBR->isHidden()&&rect(canvas.presentation(),"trace")==cShrunk&&
          canvas.window("trace")==wa&&wb->geometry()==originalNeighbor,
          "restore native title preserves exact compact-adjusted geometry and identity");
    check(clickNativeTitleButton(wa,QStyle::SC_TitleBarMaxButton)&&wa->isMaximized(),
          "restored native maximize mouse button works");
    check(canvas.setControlCompact("trace",true)&&wa->isMaximized()&&
          rect(canvas.presentation(),"trace")==cShrunk,"compact while maximized preserves normal rectangle and max state");
    check(canvas.setControlCompact("trace",false)&&wa->isMaximized()&&
          rect(canvas.presentation(),"trace")==cShrunk,"native title restoration preserves max state");
    wa->showNormal();settle();
    check(!wa->isMaximized()&&rect(canvas.presentation(),"trace")==cShrunk,
          "maximized compact/restore cycle returns same normal geometry");

    check(canvas.setControlCompact("trace",true),"compact presentation save fixture");
    canvas.setControlVisible("log",false);
    check(canvas.setControlCompact("log",true)&&!canvas.controlVisible("log"),
          "compact preference also changes an existing hidden control without reopening");
    const auto compactSaved=canvas.presentation();
    check(node(compactSaved,"trace").value("compact").toBool()&&
          node(compactSaved,"log").value("compact").toBool()&&
          FreeWorkspaceCanvas::validatePresentation(compactSaved,QSet<QString>{"trace","log"},false),
          "compact state persisted for visible and hidden windows");
    auto malformedCompact=compactSaved;auto compactNodes=malformedCompact.value("windows").toObject();
    auto malformedNode=compactNodes.value("trace").toObject();malformedNode["compact"]="true";
    compactNodes["trace"]=malformedNode;malformedCompact["windows"]=compactNodes;
    check(!canvas.applyPresentation(malformedCompact)&&canvas.presentation()==compactSaved,
          "malformed compact boolean rejected atomically");
    auto oldLayout=compactSaved;compactNodes=oldLayout.value("windows").toObject();
    for(const auto &id:QStringList{"trace","log"}){
        auto oldNode=compactNodes.value(id).toObject();oldNode.remove("compact");compactNodes[id]=oldNode;
    }
    oldLayout["windows"]=compactNodes;
    check(canvas.applyPresentation(oldLayout)&&!canvas.controlCompact("trace")&&!canvas.controlCompact("log")&&
          !canvas.controlVisible("log"),"old schema without compact retains ordinary native title");
    check(canvas.applyPresentation(compactSaved)&&canvas.controlCompact("trace")&&canvas.controlCompact("log")&&
          !canvas.controlVisible("log")&&rect(canvas.presentation(),"trace")==rect(compactSaved,"trace"),
          "compact presentation restored without losing hidden state or geometry");
    canvas.setControlVisible("log",true);settle();
    check(canvas.controlCompact("log")&&canvas.window("log")==wb&&
          (wb->windowFlags()&Qt::FramelessWindowHint),"reopen hidden compact keeps same titleless window");
    // A compact terminal's own editable content still owns ordinary mouse
    // clicks. The grip/edge filters never intercept content selection.
    canvas.activateControl("log");b->setCursorPosition(0);b->setFocus();settle();
    const auto editorGeometry=wb->geometry();
    const auto editorPoint=b->mapToGlobal(QPoint(b->width()-8,b->height()/2));
    event(b,QEvent::MouseButtonPress,editorPoint,Qt::LeftButton,Qt::LeftButton);
    event(b,QEvent::MouseButtonRelease,editorPoint,Qt::LeftButton,Qt::NoButton);settle();
    check(b->isVisible()&&b->cursorPosition()==b->text().size()&&wb->geometry()==editorGeometry,
          "ordinary actual text click places cursor without moving compact control");
    auto *logRestore=wb->findChild<QToolButton*>("freeWorkspaceCompactRestore_log");
    if(logRestore){
        logRestore->setFocus();settle();
        QKeyEvent press(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier);
        QApplication::sendEvent(logRestore,&press);QApplication::sendEvent(logRestore,&release);settle();
    }
    check(logRestore&&titleRequests==2&&requestedId=="log"&&!requestedCompact&&canvas.controlCompact("log"),
          "keyboard-accessible compact restore requests persistence without mutating state");
    canvas.setControlCompact("trace",false);
    canvas.setControlCompact("log",false);

    canvas.activateControl("log");settle();canvas.setControlVisible("trace",false);
    const auto saved=canvas.presentation();
    const QSet<QString> allowed{"trace","log"};
    check(FreeWorkspaceCanvas::validatePresentation(saved,allowed,false),"strict complete valid snapshot");
    canvas.setControlVisible("trace",true);canvas.arrangeTiled();settle();
    check(canvas.applyPresentation(saved),"restores saved layouts with hidden control");
    settle();
    check(!canvas.controlVisible("trace")&&canvas.controlVisible("log")&&canvas.activeControl()=="log"&&
          near(rect(canvas.presentation(),"log"),rect(saved,"log"))&&
          near(rect(canvas.presentation(),"trace"),rect(saved,"trace")),
          "project hidden/active/geometry exact after restore");
    check(canvas.presentation().value("order")==saved.value("order"),"stacking order restored");
    const auto unchanged=canvas.presentation();
    auto invalid=saved;
    auto nodes=invalid.value("windows").toObject();
    auto bad=nodes.value("trace").toObject();bad["w"]=1000000;nodes["trace"]=bad;invalid["windows"]=nodes;
    check(!canvas.applyPresentation(invalid)&&canvas.presentation()==unchanged,"oversize invalid geometry atomically rejected");
    invalid=saved;invalid["order"]=QJsonArray{"log","log"};
    check(!canvas.applyPresentation(invalid)&&canvas.presentation()==unchanged,"duplicate z-order atomically rejected");
    invalid=saved;invalid["active"]="trace";
    check(!canvas.applyPresentation(invalid),"hidden focus invalid");
    invalid=saved;nodes=invalid.value("windows").toObject();bad=nodes.value("trace").toObject();
    bad["x"]=0.5;nodes["trace"]=bad;invalid["windows"]=nodes;
    check(!canvas.applyPresentation(invalid),"nonintegral logical geometry invalid");
    invalid=saved;nodes=invalid.value("windows").toObject();nodes["unknown"]=nodes.value("trace");invalid["windows"]=nodes;
    check(!canvas.applyPresentation(invalid),"unknown id invalid");
    invalid=saved;nodes=invalid.value("windows").toObject();nodes.remove("trace");invalid["windows"]=nodes;invalid["order"]=QJsonArray{"log"};
    check(FreeWorkspaceCanvas::validatePresentation(invalid,allowed,true)&&
          !FreeWorkspaceCanvas::validatePresentation(invalid,allowed,false),"named subset valid only under explicit subset rule");
    check(canvas.applyPresentation(invalid)&&!canvas.controlVisible("trace"),"subset restore does not create or change other controls");

    canvas.setControlVisible("trace",true);canvas.arrangeTiled();settle();
    auto ta=rect(canvas.presentation(),"trace"),tb=rect(canvas.presentation(),"log");
    check(!ta.intersects(tb)&&ta.width()>=252&&tb.width()>=252&&ta.height()>=164&&tb.height()>=164,
          "responsive tile creates nonoverlapping usable rectangles");
    canvas.arrangeCascaded();settle();
    ta=rect(canvas.presentation(),"trace");tb=rect(canvas.presentation(),"log");
    check(ta.size()==tb.size()&&tb.topLeft()-ta.topLeft()==QPoint(28,28),"explicit cascade offsets title bars equally");
    canvas.renameControl("log",QStringLiteral("已重命名的独立日志"));
    check(wb->windowTitle()==QStringLiteral("已重命名的独立日志"),"rename preserves same native identity");

    // Scroll the outer area, verify logical coordinates do not depend on its viewport offset.
    auto far=canvas.presentation();nodes=far.value("windows").toObject();auto log=nodes.value("log").toObject();
    log["x"]=1700;log["y"]=920;nodes["log"]=log;far["windows"]=nodes;
    check(canvas.applyPresentation(far),"restore overflow geometry via outer workspace scroll");
    settle();
    auto beforeScroll=canvas.presentation();
    canvas.horizontalScrollBar()->setValue(canvas.horizontalScrollBar()->maximum());
    canvas.verticalScrollBar()->setValue(canvas.verticalScrollBar()->maximum());settle();
    check(rect(canvas.presentation(),"trace")==rect(beforeScroll,"trace")&&
          rect(canvas.presentation(),"log")==rect(beforeScroll,"log"),"scroll viewport leaves saved logical rectangles unchanged");

    canvas.arrangeTiled();canvas.activateControl("trace");settle();
    const auto preTheme=canvas.presentation();
    theme::setAppearance(app,theme::Appearance::Dark);canvas.refreshTheme();
    QEventLoop themeLoop;QTimer::singleShot(80,&themeLoop,&QEventLoop::quit);themeLoop.exec();settle();
    QLabel standaloneLabel;QLineEdit standaloneEditor;
    standaloneLabel.ensurePolished();standaloneEditor.ensurePolished();
    const auto darkA=standaloneLabel.palette(),darkB=standaloneEditor.palette();
    check(canvas.controlVisible("trace")&&canvas.controlVisible("log")&&aGuard&&bGuard,"theme refresh preserves all controls");
    check(rect(preTheme,"trace")==rect(canvas.presentation(),"trace")&&
          rect(preTheme,"log")==rect(canvas.presentation(),"log"),"theme palette refresh preserves logical rectangles");
    check(sameBodyPalette(a->palette(),darkA)&&sameBodyPalette(b->palette(),darkB),
          "dark body and editor palettes match ordinary application widgets");
    check(titleContrast(canvas,wa,true)&&titleContrast(canvas,wb,false),
          "actual just-switched dark active/inactive title text and native close glyph have readable contrast");
    if(qEnvironmentVariableIsSet("RADARDESK_EXPECT_HIDPI"))check(canvas.devicePixelRatioF()>1.0,"actual fractional scaling");

    check(canvas.setControlCompact("trace",true)&&compactGrip->isVisible()&&
          sameBodyPalette(a->palette(),darkA)&&sameBodyPalette(b->palette(),darkB),
          "dark compact chrome preserves data/editor theme and visible grip");
    check(crispCompactEdges(wa,true,theme::tokens().canvas),
          "actual dark active compact accent is one logical pixel, continuous grip and neutral interior");
    canvas.activateControl("log");settle();
    check(crispCompactEdges(wa,false,theme::tokens().canvas),
          "actual dark inactive compact outline is one logical pixel with same content fill");
    check(canvas.setControlCompact("trace",false),"dark compact restores native chrome");
    QPointer<QMdiSubWindow> nativeA(wa),nativeB(wb);
    check(canvas.takeControl("trace")==a&&aGuard&&!a->parent()&&a->isHidden()&&!nativeA,
          "transfer synchronously retains original hidden parentless body and frees host");
    check(canvas.takeControl("log")==b&&bGuard&&!b->parent()&&!nativeB,"second transfer independent");
    check(sameBodyPalette(a->palette(),darkA)&&sameBodyPalette(b->palette(),darkB),
          "detached controls retain the ordinary app theme, no title palette ownership");
    delete a;delete b;
    check(!aGuard&&!bGuard&&canvas.controlIds().isEmpty()&&canvas.activeControl().isEmpty(),"clean canvas after transfer");
    for(int i=0;i<120;++i){
        QWidget *body=i%2==0?sourceHeaderFixture():static_cast<QWidget*>(new QLineEdit);
        QPointer<QWidget> guard(body);
        const auto id=QString("repeat_%1").arg(i);
        const bool added=canvas.addControl(id,id,body,i%2==0);
        QPointer<QMdiSubWindow> w(canvas.window(id));
        const bool compactCycle=canvas.setControlCompact(id,true);
        canvas.setControlVisible(id,true);
        canvas.setControlVisible(id,false);
        const bool keptCompact=canvas.controlCompact(id);
        if(i%3==0)canvas.setControlCompact(id,false);
        auto *taken=canvas.takeControl(id);
        check(added&&compactCycle&&keptCompact&&taken==body&&guard&&!w&&!body->parent()&&body->isHidden(),"repeat compact lifecycle preserves and frees exact ownership");
        delete taken;
        settle();
    }
    check(canvas.controlIds().isEmpty()&&canvas.subWindowList().isEmpty(),"no native hosts after 120 cycles");
    check(activeSignals>0,"logical activation signals delivered");
    {
        FreeWorkspaceCanvas sourceCanvas;
        sourceCanvas.resize(700,460);sourceCanvas.show();settle();
        auto *source=sourceHeaderFixture();
        check(sourceCanvas.addControl("source",QStringLiteral("Source"),source)&&
              sourceCanvas.setControlCompact("source",true),"actual source header compact fixture");
        auto *native=sourceCanvas.window("source");
        native->setGeometry(20,20,360,220);settle();
        auto *sourceScroll=native->findChild<QScrollArea*>("freeWorkspaceScroll_source");
        auto *mark=native->findChild<QWidget*>("freeWorkspaceCompactGripMark_source");
        check(mark&&mark->size()==QSize(24,1)&&mark->testAttribute(Qt::WA_TransparentForMouseEvents),
              "flat compact grip mark is centered input-transparent standard widget");
        check(sourceScroll&&sourceScroll->verticalScrollBar()->maximum()>0&&
              crispCompactEdges(native,true,theme::tokens().canvas)&&
              sidePixel(native,21)==theme::tokens().chrome,
              "actual source header and neighboring inner edge form continuous chrome above body");
        if(sourceScroll)sourceScroll->verticalScrollBar()->setValue(sourceScroll->verticalScrollBar()->maximum());
        settle();
        check(sidePixel(native,9)==theme::tokens().chrome&&sidePixel(native,21)==theme::tokens().canvas,
              "when source header scrolls away, matching side fill follows actual header while grip remains chrome");
        auto *taken=sourceCanvas.takeControl("source");
        check(taken==source&&!source->parent(),"source header detach releases event filter safely");
        delete taken;
    }
    bool destructorSafe=true;
    for(int i=0;i<16;++i){
        QPointer<QWidget> body;
        QPointer<QMdiSubWindow> native;
        {
            FreeWorkspaceCanvas live;
            live.resize(700,460);live.show();settle();
            body=i%2==0?sourceHeaderFixture():static_cast<QWidget*>(new QLineEdit);
            destructorSafe &= live.addControl("live",QStringLiteral("Compact"),body);
            destructorSafe &= live.setControlCompact("live",true);
            native=live.window("live");
            if(i%3==1)live.setControlVisible("live",false);
            else if(i%3==2 && native)native->showMaximized();
            settle();
            destructorSafe &= bool(body)&&bool(native)&&live.controlCompact("live");
            // Leave the live compact body and native wrapper owned by the
            // canvas; scope exit exercises actual whole-widget destruction.
        }
        destructorSafe &= !body&&!native;
        settle();
    }
    check(destructorSafe,"16 complete native compact canvas destructors with visible/hidden/maximized live content");
    std::fprintf(stderr,"free workspace canvas: %d checks, %d failures\n",checks,failures);
    return failures?1:0;
}
