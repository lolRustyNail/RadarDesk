// SPDX-License-Identifier: MIT
#pragma once
#include <QApplication>
#include <QMenu>
#include <QDebug>
#include <QEventLoop>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QWidget>
#include <functional>

namespace rd {
// Exercise the ordinary editor or the same editor in the real native popup.
// Never send input to a hidden widget.
inline void makeTerminalWidgetReachable(QWidget *widget) {
    if(!widget)return;
    for(auto *p=widget->parentWidget();p;p=p->parentWidget())
        if(auto *scroll=qobject_cast<QScrollArea*>(p))scroll->ensureWidgetVisible(widget,0,0);
    QApplication::processEvents();
}
inline bool withTerminalViewControls(QWidget *panel,QWidget *target,const std::function<bool()> &visit) {
    if(!panel||!target)return false;
    if(target->isVisible()){
        makeTerminalWidgetReachable(target);
        if(target->isVisible())return visit();
    }
    auto *button=panel->findChild<QPushButton*>("terminalViewSettings");
    if(!button||!button->isVisible()||!button->menu())return false;
    makeTerminalWidgetReachable(button);
    auto *menu=button->menu();
    bool passed=false,sawMenu=false;
    QTimer attempt,timeout;
    attempt.setInterval(15);timeout.setSingleShot(true);
    QObject::connect(&attempt,&QTimer::timeout,menu,[&]{
        if(menu->isVisible()&&!sawMenu){
            sawMenu=true;
            qInfo()<<"terminal settings popup"<<target->objectName()<<target->isVisible()<<target->isHidden()
                   <<menu->isAncestorOf(target)<<menu->size()<<target->size();
        }
        if(menu->isVisible()&&target->isVisible()&&menu->isAncestorOf(target)&&
           menu->rect().contains(QRect(target->mapTo(menu,QPoint()),target->size()))){
            // QWidgetAction is laid out asynchronously on some native styles.
            attempt.stop();
            passed=visit();
            if(menu->isVisible())menu->hide();
        }
    });
    QObject::connect(&timeout,&QTimer::timeout,menu,&QMenu::hide);
    attempt.start();timeout.start(2000);
    button->showMenu();
    if(menu->isVisible()&&!passed){
        QEventLoop loop;
        QObject::connect(menu,&QMenu::aboutToHide,&loop,&QEventLoop::quit);
        QObject::connect(&timeout,&QTimer::timeout,&loop,&QEventLoop::quit);
        loop.exec();
    }
    attempt.stop();timeout.stop();
    if(!passed)qInfo()<<"Terminal editor not reached through popup"<<target->objectName()<<sawMenu<<target->isVisible();
    QApplication::processEvents();
    return passed;
}
} // namespace rd
