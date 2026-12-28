// SPDX-License-Identifier: MIT
#pragma once
#include "ui/tx_panel.h"
#include <QApplication>
#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <functional>

namespace rd::draftfixture {
// The first picker and the actual MainWindow audit exercise the menu action
// and file chooser end-to-end. Repeated validation cases use this private
// access to supply a known isolated path, not to bypass loading, preview,
// confirmation, idle-state checks, DBC checks or export no-clobber.
struct Access {
    static void importPath(TxPanel &panel,const QString &path) {panel.importDraftFile(path);}
    static void exportPath(TxPanel &panel,bool selected,const QString &path) {panel.exportDraftFile(selected,path);}
};
// Drive the real menu action, native Qt file-selection code and modal preview
// in a headless test. All paths belong to a test-created directory; only our
// own application's dialogs are handled.
struct Interaction {
    QString path,warning;
    bool approve=false, sawFile=false, typedFile=false, sawPreview=false, defaultCancel=false,timedOut=false;
    int previewRows=0;
    std::function<void(QDialog *)> onPreview;
    void run(const std::function<void()> &action) {
        QTimer pulse;
        QElapsedTimer elapsed;elapsed.start();
        QElapsedTimer fileAttempt;
        QPointer<QFileDialog> picker;
        QObject::connect(&pulse,&QTimer::timeout,&pulse,[&]{
            auto *modal=QApplication::activeModalWidget();
            if (!modal) return;
            if (elapsed.elapsed()>6000) {
                timedOut=true;
                if (auto *dialog=qobject_cast<QDialog *>(modal)) dialog->reject();
                return;
            }
            if (auto *file=qobject_cast<QFileDialog *>(modal)) {
                const QFileInfo desired(path);
                if(picker!=file) {
                    picker=file;sawFile=true;
                    file->setDirectory(desired.absolutePath());
                    fileAttempt.start();
                    return; // QFileSystemModel resolves files asynchronously
                }
                if(fileAttempt.elapsed()<100) return;
                // Use the actual filename edit's user text-input path. Qt 6.4
                // selectFile() alone may leave the second reused dialog's
                // previous selection / filename model stale.
                auto *edit=file->findChild<QLineEdit *>("fileNameEdit");
                if(!edit){timedOut=true;file->reject();return;}
                if(!typedFile) {
                    edit->setFocus();edit->selectAll();
                    QKeyEvent press(QEvent::KeyPress,Qt::Key_unknown,Qt::NoModifier,desired.absoluteFilePath());
                    QApplication::sendEvent(edit,&press);
                    QKeyEvent release(QEvent::KeyRelease,Qt::Key_unknown,Qt::NoModifier,desired.absoluteFilePath());
                    QApplication::sendEvent(edit,&release);
                    typedFile=edit->text()==desired.absoluteFilePath();
                    fileAttempt.restart();return;
                }
                const auto selected=file->selectedFiles();
                const bool matches=selected.size()==1&&QFileInfo(selected.first()).absoluteFilePath().compare(desired.absoluteFilePath(),
#ifdef Q_OS_WIN
                    Qt::CaseInsensitive
#else
                    Qt::CaseSensitive
#endif
                    )==0;
                if(!matches) {
                    typedFile=false;fileAttempt.restart();return;
                }
                if(auto *box=file->findChild<QDialogButtonBox *>()) {
                    auto *open=box->button(file->acceptMode()==QFileDialog::AcceptSave?QDialogButtonBox::Save:QDialogButtonBox::Open);
                    if(open&&open->isEnabled()){fileAttempt.restart();open->click();}
                }
                return;
            }
            if (auto *box=qobject_cast<QMessageBox *>(modal)) {
                warning=box->text();
                if (auto *button=box->button(QMessageBox::Ok)) button->click();
                else box->reject();
                return;
            }
            if (auto *dialog=qobject_cast<QDialog *>(modal);dialog && dialog->objectName()=="txDraftImportPreview" && !sawPreview) {
                sawPreview=true;
                auto *cancel=dialog->findChild<QPushButton *>("txCancelImportDrafts");
                auto *confirm=dialog->findChild<QPushButton *>("txConfirmImportDrafts");
                auto *table=dialog->findChild<QTableWidget *>("txDraftPreviewRows");
                defaultCancel=cancel && confirm && cancel->isDefault() && !confirm->autoDefault();
                previewRows=table?table->rowCount():0;
                if (onPreview) onPreview(dialog);
                auto *choice=approve?confirm:cancel;
                if (choice) choice->click(); else dialog->reject();
            }
        });
        pulse.start(10);
        action();
        pulse.stop();
    }
    void run(QAction *action) {run([action]{action->trigger();});}
};
} // namespace rd::draftfixture
