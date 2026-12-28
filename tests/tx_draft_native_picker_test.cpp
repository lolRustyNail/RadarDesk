// SPDX-License-Identifier: MIT
// Actual X11 Qt widgets and QtTest mouse/key interaction in the disposable
// Xvfb fixture, with no file-selection injection into the product.
#include "core/tx_draft_exchange.h"
#include "ui/tx_panel.h"
#include "ui/theme.h"
#include <QApplication>
#include <QAction>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QTest>
#include <cstdio>

using namespace rd;
int main(int argc,char **argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);theme::apply(app,theme::Density::Compact,theme::Appearance::Light);
    if(app.platformName()!="xcb"){qCritical()<<"unexpected real Qt/platform"<<qVersion()<<app.platformName();return 1;}
    QTemporaryDir temp;const auto path=temp.filePath("normal-picker.rdtx.json");
    txdraft::Record r;r.name="Qt6.4 proof";r.channel="CAN0";r.packet.id=0x177;r.packet.fd=false;r.packet.data=QByteArray::fromHex("03");
    QByteArray bytes;QString why;if(!txdraft::encode({r},&bytes,&why))return 2;
    {QFile file(path);if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)||file.write(bytes)!=bytes.size())return 3;}
    EventHub hub;hub.setMockAllowed(false);TxPanel tx(&hub);tx.setWorkspaceBinding("CAN0",false);
    tx.resize(850,620);tx.show();tx.activateWindow();QTest::qWait(200);
    auto *button=tx.findChild<QPushButton *>("txDraftExchange");auto *table=tx.findChild<QTableWidget *>("txJobs");
    if(!button||!table)return 4;
    // Two real chooser cycles, first Cancel and then explicit Add, with a
    // third real duplicate-file attempt. No calls to QFileDialog::selectFile
    // or the deterministic production-path helper.
    for(int cycle=0;cycle<3;++cycle) {
        bool menu=false,picker=false,typed=false,opened=false,preview=false,warning=false,timeout=false;
        QElapsedTimer elapsed;elapsed.start();QElapsedTimer inputElapsed;
        QTimer driver;driver.setInterval(20);
        QObject::connect(&driver,&QTimer::timeout,&driver,[&]{
            if(elapsed.elapsed()>10000) {
                timeout=true;
                if(auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget()))d->reject();
                if(auto *m=qobject_cast<QMenu *>(QApplication::activePopupWidget()))m->close();
                return;
            }
            if(auto *m=qobject_cast<QMenu *>(QApplication::activePopupWidget());m&&m->objectName()=="txDraftExchangeMenu"&&!menu) {
                auto *item=m->findChild<QAction *>("txImportDrafts");if(!item||!item->isEnabled())return;
                menu=true;QTimer::singleShot(0,m,[m,item]{QTest::mouseClick(m,Qt::LeftButton,Qt::NoModifier,m->actionGeometry(item).center());});return;
            }
            if(auto *dialog=QApplication::activeModalWidget()) {
                if(auto *file=qobject_cast<QFileDialog *>(dialog)) {
                    auto *entry=file->findChild<QLineEdit *>("fileNameEdit");
                    if(!entry)return;
                    if(!picker){picker=true;inputElapsed.start();return;}
                    if(!typed&&inputElapsed.elapsed()>200) {
                        QTest::mouseClick(entry,Qt::LeftButton);
                        QTest::keyClick(entry,Qt::Key_A,Qt::ControlModifier);
                        QTest::keyClicks(entry,path);
                        typed=entry->text()==path;inputElapsed.restart();return;
                    }
                    if(typed&&!opened&&inputElapsed.elapsed()>250&&file->selectedFiles().size()==1&&
                        QFileInfo(file->selectedFiles().first())==QFileInfo(path)) {
                        auto *box=file->findChild<QDialogButtonBox *>();
                        auto *open=box?box->button(QDialogButtonBox::Open):nullptr;
                        if(open&&open->isEnabled()){opened=true;QTest::mouseClick(open,Qt::LeftButton);}
                    }
                } else if(auto *message=qobject_cast<QMessageBox *>(dialog)) {
                    warning=message->text().contains(QStringLiteral("完全重复"));
                    if(auto *ok=message->button(QMessageBox::Ok))QTest::mouseClick(ok,Qt::LeftButton);else message->reject();
                } else if(dialog->objectName()=="txDraftImportPreview"&&!preview) {
                    preview=true;
                    auto *choice=dialog->findChild<QPushButton *>(cycle==0?"txCancelImportDrafts":"txConfirmImportDrafts");
                    if(choice)QTest::mouseClick(choice,Qt::LeftButton);
                }
            }
        });
        driver.start();QTest::mouseClick(button,Qt::LeftButton);driver.stop();QTest::qWait(150);
        const bool ok=menu&&picker&&typed&&opened&&!timeout&&(cycle==0?preview&&!warning&&table->rowCount()==0:
                                      cycle==1?preview&&!warning&&table->rowCount()==1:!preview&&warning&&table->rowCount()==1);
        qInfo()<<"PICKER cycle"<<cycle+1<<"menu"<<menu<<"picker"<<picker<<"typed"<<typed<<"open"<<opened<<"preview"<<preview<<"duplicate"<<warning<<"rows"<<table->rowCount()<<(ok?"PASS":"FAIL");
        if(!ok)return 5;
    }
    qInfo()<<"REAL Qt"<<qVersion()<<app.platformName()<<"THREE CONSECUTIVE MOUSE/KEY PICKERS PASS; no TX"<<!hub.txArmed()<<hub.health().txDepth;
    return hub.txArmed()||hub.health().txDepth?6:0;
}
