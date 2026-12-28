// SPDX-License-Identifier: MIT
#pragma once
#include <QApplication>
#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <functional>

namespace rd::draftfixture {
// Drive the real menu action, native Qt file-selection code and modal preview
// in a headless test. All paths belong to a test-created directory; only our
// own application's dialogs are handled.
struct Interaction {
    QString path,warning;
    bool approve=false, sawFile=false, sawPreview=false, defaultCancel=false,timedOut=false;
    int previewRows=0;
    std::function<void(QDialog *)> onPreview;
    void run(QAction *action) {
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
                    file->selectFile(desired.fileName());
                    fileAttempt.start();
                    return; // QFileSystemModel resolves files asynchronously
                }
                if(fileAttempt.elapsed()<100) return;
                const auto selected=file->selectedFiles();
                const bool matches=selected.size()==1&&QFileInfo(selected.first()).absoluteFilePath().compare(desired.absoluteFilePath(),
#ifdef Q_OS_WIN
                    Qt::CaseInsensitive
#else
                    Qt::CaseSensitive
#endif
                    )==0;
                if(!matches) {
                    file->selectFile(desired.fileName());fileAttempt.restart();return;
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
        action->trigger();
        pulse.stop();
    }
};
} // namespace rd::draftfixture
