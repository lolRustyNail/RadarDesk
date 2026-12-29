#pragma once
// SPDX-License-Identifier: MIT
#include "app/update_fetch.h"
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <memory>
#include <utility>
#include <functional>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#include <shellapi.h>
#endif

namespace rd::updates {
struct PendingInstall { std::unique_ptr<QTemporaryDir> folder; Release release; };
// In-process handoff only: no command-line path, environment or project option.
inline std::unique_ptr<PendingInstall> pendingInstall;

// Startup and a manual dialog may have metadata queries in flight together.
class UpdateMenuCheck {
public:
    explicit UpdateMenuCheck(QAction *action):action_(action){
        if(!action_)return;
        serial_=action_->property("radardeskUpdateMenuQuery").toULongLong()+1;
        action_->setProperty("radardeskUpdateMenuQuery",QVariant::fromValue(serial_));
        action_->setText(QStringLiteral("检查更新…"));
    }
    bool current() const{return action_&&action_->property("radardeskUpdateMenuQuery").toULongLong()==serial_;}
    void present(const Check &result) const{
        if(!current())return;
        QString label;
        if(!result.parsed)label=QStringLiteral("检查更新（未能核验）…");
        else if(result.advisory){
            label=result.advisory->newer?QStringLiteral("检查更新（公开记录 %1，待核验）…").arg(result.advisory->newer->text)
                                        :QStringLiteral("检查更新（公开记录待核验）…");
        }else if(result.release)label=QStringLiteral("检查更新（发现 %1）…").arg(result.release->ver.text);
        else label=QStringLiteral("检查更新（暂无新版）…");
        action_->setText(label);
    }
private:
    QPointer<QAction> action_;quint64 serial_=0;
};

class UpdateDialog final : public QDialog {
public:
    explicit UpdateDialog(QWidget *parent,std::function<bool()> idle,std::function<bool(QWidget *)> saveProject,
                          std::unique_ptr<Transport> transport={},bool autoCheck=true)
        :QDialog(parent),idle_(std::move(idle)),saveProject_(std::move(saveProject)),fetch_(transport?std::move(transport):std::make_unique<Fetch>()){
        setWindowTitle(QStringLiteral("RadarDesk · 软件更新"));resize(540,390);
        auto *layout=new QVBoxLayout(this);
        state_=new QLabel(QStringLiteral("当前版本：%1").arg(qApp->applicationVersion()),this);
        state_->setObjectName("updateStatus");state_->setWordWrap(true);state_->setTextFormat(Qt::PlainText);layout->addWidget(state_);
        releases_=new QPushButton(QStringLiteral("在浏览器查看 GitHub 发布页"),this);
        releases_->setObjectName("updateReleases");releases_->setAutoDefault(false);releases_->hide();
        layout->addWidget(releases_,0,Qt::AlignLeft);
        connect(releases_,&QPushButton::clicked,this,[]{QDesktopServices::openUrl(QUrl(ReleasePage));});
        notes_=new QPlainTextEdit(this);notes_->setObjectName("updateNotes");notes_->setReadOnly(true);notes_->setPlaceholderText(QStringLiteral("发布说明（纯文本）"));layout->addWidget(notes_);
        auto *transfer=new QHBoxLayout;
        progress_=new QProgressBar(this);progress_->setObjectName("updateProgress");
        // The byte/percentage label above already provides the exact value.
        // Keep the themed fill visually clean instead of painting a second
        // potentially low-contrast number across two progress colors.
        progress_->setTextVisible(false);progress_->setAccessibleName(QStringLiteral("更新下载进度"));
        cancelRequest_=new QPushButton(QStringLiteral("取消本次请求"),this);cancelRequest_->setObjectName("updateCancelRequest");cancelRequest_->setAutoDefault(false);
        transfer->addWidget(progress_,1);transfer->addWidget(cancelRequest_);layout->addLayout(transfer);
        progress_->hide();cancelRequest_->hide();
        auto *row=new QHBoxLayout;check_=new QPushButton(QStringLiteral("检查更新"),this);download_=new QPushButton(QStringLiteral("下载并校验"),this);
        install_=new QPushButton(QStringLiteral("关闭并安装"),this);auto *close=new QPushButton(QStringLiteral("关闭窗口"),this);
        close->setToolTip(QStringLiteral("关闭将取消当前请求，并删除尚未交接给安装器的暂存安装包。"));
        check_->setObjectName("updateCheck");download_->setObjectName("updateDownload");install_->setObjectName("updateInstall");close->setObjectName("updateCancel");
        for(auto *b:{check_,download_,install_,close}){b->setAutoDefault(false);row->addWidget(b);}layout->addLayout(row);
        download_->setEnabled(false);install_->setEnabled(false);
        connect(check_,&QPushButton::clicked,this,[this]{checkNow();});
        connect(download_,&QPushButton::clicked,this,[this]{downloadNow();});
        connect(install_,&QPushButton::clicked,this,[this]{confirmInstall();});
        connect(cancelRequest_,&QPushButton::clicked,this,[this]{
            if(!fetch_->busy())return;
            cancelledRequest_=true;fetch_->cancel(QStringLiteral("已取消此次请求，可重新检查或下载"));
        });
        connect(close,&QPushButton::clicked,this,&QDialog::reject);
        // Only the user's explicit opening of this dialog starts a manual query.
        if(autoCheck)QTimer::singleShot(0,this,[this]{if(isVisible()&&!closing_&&!release_&&!ready_)checkNow();});
    }
    void setUpdateMenuAction(QAction *action){menuAction_=action;}
    ~UpdateDialog() override { closing_=true;fetch_->cancel();folder_.reset(); }
    std::unique_ptr<PendingInstall> take(){
        if(!accepted_||!ready_||!folder_||!release_)return {};
        return std::make_unique<PendingInstall>(PendingInstall{std::move(folder_),*release_});
    }
protected:
    void reject() override { closing_=true;fetch_->cancel();QDialog::reject(); }
private:
    std::function<bool()> idle_;std::function<bool(QWidget *)> saveProject_;
    QPointer<QAction> menuAction_;
    std::unique_ptr<Transport> fetch_;QLabel *state_;QPlainTextEdit *notes_;QPushButton *check_,*download_,*install_,*releases_,*cancelRequest_;QProgressBar *progress_;
    std::optional<Release> release_;std::unique_ptr<QTemporaryDir> folder_;bool ready_=false,accepted_=false,closing_=false,cancelledRequest_=false;
    void busy(bool b){
        check_->setEnabled(!b);download_->setEnabled(!b&&release_.has_value()&&!ready_);install_->setEnabled(!b&&ready_);
        progress_->setVisible(b);cancelRequest_->setVisible(b);
        if(b){progress_->setRange(0,0);cancelledRequest_=false;}
    }
    void failed(const QString &e){ready_=false;folder_.reset();if(closing_)return;state_->setText(QStringLiteral("更新未完成：%1。当前安装未修改。").arg(e));busy(false);}
    void checkNow(){
        if(fetch_->busy())return;
        if(ready_&&folder_&&release_){
            QMessageBox confirm(QMessageBox::Question,QStringLiteral("重新检查更新"),
                QStringLiteral("%1 的安装包已下载并校验。重新检查会删除这个暂存包；如果仍需此版本，须重新下载。").arg(release_->ver.text),
                QMessageBox::Discard|QMessageBox::Cancel,this);
            confirm.button(QMessageBox::Discard)->setText(QStringLiteral("丢弃并重新检查"));
            confirm.button(QMessageBox::Cancel)->setText(QStringLiteral("保留安装包"));
            confirm.setDefaultButton(QMessageBox::Cancel);confirm.setEscapeButton(QMessageBox::Cancel);
            if(confirm.exec()!=QMessageBox::Discard||closing_)return;
        }
        release_.reset();ready_=false;folder_.reset();notes_->clear();state_->setText(QStringLiteral("正在检查 GitHub RadarDesk 发布…"));busy(true);
        releases_->hide();
        const UpdateMenuCheck menuCheck(menuAction_.data());
        fetch_->metadata(qApp->applicationVersion(),[this,menuCheck](Check result){
            if(closing_)return;
            if(!cancelledRequest_)menuCheck.present(result);
            if(!result.parsed){if(!cancelledRequest_)releases_->show();failed(result.error);return;}
            if(result.advisory){
                const auto &notice=*result.advisory;
                const QString status=notice.newer?QStringLiteral("公开发布记录中列出较新版本 %1（仅提示，待核验）").arg(notice.newer->text)
                                                  :QStringLiteral("近期公开发布记录中未发现更高版本（尚未完成安装包核验）");
                state_->setText(QStringLiteral("当前版本 %1。%2。").arg(qApp->applicationVersion(),status));
                notes_->setPlainText(notice.reason+QStringLiteral("。暂时无法核对安装包，请稍后重新检查。"));
                releases_->show();busy(false);return;
            }
            release_=result.release;
            if(!release_){state_->setText(QStringLiteral("当前没有更高的可用版本。当前版本：%1").arg(qApp->applicationVersion()));busy(false);return;}
            state_->setText(QStringLiteral("当前 %1，可更新到 %2，安装包 %3 MiB。下载不会关闭程序或安装。").arg(qApp->applicationVersion(),release_->ver.text,QString::number(double(release_->installer.size)/(1024*1024),'f',1)));
            notes_->setPlainText(release_->notes);busy(false);
        });
    }
    void downloadNow(){
        if(fetch_->busy()||!release_||ready_)return;
        if(!idle_()){QMessageBox::warning(this,QStringLiteral("工作台仍在使用"),QStringLiteral("请先返回工作台，停止采集、录制、回放或发送授权，再下载安装包。"));return;}
        const auto r=*release_;busy(true);state_->setText(QStringLiteral("下载更新清单并检查 SHA-256…"));
        fetch_->manifest(r,[this,r](bool ok,QByteArray b,QString e){
            if(!ok){failed(e);return;}if(!validateManifest(b,r)){failed(QStringLiteral("清单与发布资产不匹配"));return;}
            folder_=std::make_unique<QTemporaryDir>(QDir::tempPath()+QStringLiteral("/RadarDesk-update-XXXXXX"));
            if(!folder_->isValid()){failed(QStringLiteral("无法建立独立临时目录"));return;}
            const auto target=folder_->filePath(r.installer.name);state_->setText(QStringLiteral("正在下载安装包并流式校验（可取消）…"));
            fetch_->installer(r,target,[this,r](bool success,QByteArray,QString err){
                if(!success){failed(err);return;}ready_=true;
                state_->setText(QStringLiteral("%1 安装包已完成长度与 SHA-256 验证（不是数字签名）。安装前可保存当前工程。新版独立安装，保留旧版本；安装后请从新版快捷方式启动。不要跳过 Windows 安全提示。").arg(r.ver.text));
                busy(false);if(!idle_())state_->setText(state_->text()+QStringLiteral(" 当前工作台忙，请关闭测量或其它工作台，再试关闭并安装。"));
            },[this](qint64 n,qint64 total){
                if(total>0&&state_){
                    const auto percent=int(qBound(qint64(0),100*n/total,qint64(100)));
                    progress_->setRange(0,100);progress_->setValue(percent);
                    state_->setText(QStringLiteral("正在下载并校验：%1 / %2 MiB（%3%），可取消。")
                        .arg(double(n)/(1024*1024),0,'f',1).arg(double(total)/(1024*1024),0,'f',1).arg(percent));
                }
            });
        });
    }
    void confirmInstall(){
        if(!ready_||fetch_->busy()||!folder_||!release_)return;
        if(!idle_()){QMessageBox::warning(this,QStringLiteral("工作台仍在使用"),QStringLiteral("请返回主界面停止采集、录制、回放或授权并保存工程。不会强制关闭或启动安装。"));return;}
        QMessageBox confirm(QMessageBox::Question,QStringLiteral("确认退出并安装"),
            QStringLiteral("安装器已做来源、长度与 SHA-256 校验，但不是数字签名认证。要先保存当前工程吗？\n安装完成由安装器显示，旧版本不会被覆盖。"),
            QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,this);
        confirm.button(QMessageBox::Save)->setText(QStringLiteral("保存工程并退出"));
        confirm.button(QMessageBox::Discard)->setText(QStringLiteral("不保存并退出"));
        confirm.button(QMessageBox::Cancel)->setText(QStringLiteral("取消"));
        confirm.button(QMessageBox::Save)->setEnabled(bool(saveProject_));
        confirm.setDefaultButton(QMessageBox::Cancel);confirm.setEscapeButton(QMessageBox::Cancel);
        const int choice=confirm.exec();
        if(choice!=QMessageBox::Save&&choice!=QMessageBox::Discard)return;
        if(closing_||!idle_()){state_->setText(QStringLiteral("工作台已变为活动状态，未安装。"));return;}
        if(choice==QMessageBox::Save&&(!saveProject_||!saveProject_(this))){
            state_->setText(QStringLiteral("工程未保存，程序未退出。已校验的安装包仍保留，可再试关闭并安装。"));
            return;
        }
        if(closing_||!idle_()){state_->setText(QStringLiteral("工作台已变为活动状态，未安装。"));return;}
        accepted_=true;QDialog::accept();
    }
};

// A downloaded installer is held open for read-sharing only during final
// validation and process creation on Windows. Failure preserves the directory
// for an informed manual retry, never launches an unvalidated file.
inline void launchPendingInstaller(){
    auto p=std::move(pendingInstall);if(!p||!p->folder||!p->folder->isValid())return;
    const auto target=p->folder->filePath(p->release.installer.name);const QFileInfo info(target),dir(p->folder->path());
    auto failed=[&](const QString &msg){p->folder->setAutoRemove(false);QMessageBox::warning(nullptr,QStringLiteral("更新未启动"),msg+QStringLiteral("\n不要手动运行未通过本次安全检查的文件。\n保留下载目录：%1").arg(dir.absoluteFilePath()));};
    if(!validAsset(p->release,p->release.installer,true)||!info.isFile()||info.isSymLink()||!info.isAbsolute()||dir.isSymLink()||info.canonicalPath()!=dir.canonicalFilePath()||info.fileName()!=setupName(p->release.ver)||info.size()!=p->release.installer.size){
        failed(QStringLiteral("已校验安装包路径或大小发生变化，不执行。"));return;
    }
#ifdef Q_OS_WIN
    // A temp folder can be redirected by Windows/profile settings. Require
    // ordinary drive-letter paths on a fixed local volume before attachment
    // services or shell launch, including the resolved actual file location.
    const auto fixedDrive=[](const QString &file){
        const auto native=QDir::toNativeSeparators(file);
        if(native.size()<3)return false;
        const auto letter=native.at(0).unicode();
        if(!((letter>='A'&&letter<='Z')||(letter>='a'&&letter<='z'))||
           native.at(1)!=QLatin1Char(':')||native.at(2)!=QLatin1Char('\\'))return false;
        const auto wide=native.toStdWString();wchar_t volume[MAX_PATH]{};
        return GetVolumePathNameW(wide.c_str(),volume,DWORD(sizeof(volume)/sizeof(volume[0])))&&GetDriveTypeW(volume)==DRIVE_FIXED;
    };
    if(!fixedDrive(target)||!fixedDrive(info.canonicalFilePath())){failed(QStringLiteral("安装包必须位于普通本地固定磁盘，不执行。"));return;}
    const auto path=QDir::toNativeSeparators(target).toStdWString();
    // Use Windows Attachment Services to preserve downloaded-file security
    // policy/zone information, including its normal trust/antivirus checks.
    // No option suppressing Windows security prompts or forcing elevation.
    const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(com)){failed(QStringLiteral("无法初始化 Windows 附件安全服务，不执行。"));return;}
    struct ComHold{~ComHold(){CoUninitialize();}} comHold;
    IAttachmentExecute *attachment=nullptr;
    const HRESULT created=CoCreateInstance(CLSID_AttachmentServices,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&attachment));
    if(FAILED(created)||!attachment){failed(QStringLiteral("Windows 附件安全服务不可用，不执行。"));return;}
    struct AttachmentHold{IAttachmentExecute *p;~AttachmentHold(){p->Release();}} attachmentHold{attachment};
    const GUID clientId={0x2ba91852,0x6f50,0x4b42,{0xb1,0x66,0x7c,0x71,0x68,0x42,0x03,0x6e}};
    const auto source=p->release.installer.url.toString(QUrl::FullyEncoded).toStdWString();
    if(FAILED(attachment->SetClientGuid(clientId))||FAILED(attachment->SetClientTitle(L"RadarDesk software update"))||
       FAILED(attachment->SetSource(source.c_str()))||FAILED(attachment->SetLocalPath(path.c_str()))||FAILED(attachment->Save())){
        failed(QStringLiteral("Windows 拒绝或未完成下载附件安全检查，不执行。"));return;
    }
    // Attachment Services may have scanned/changed/deleted the file. Rehash
    // only afterwards, hold a non-write/non-delete share until shell launch.
    HANDLE h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(h==INVALID_HANDLE_VALUE){failed(QStringLiteral("无法独占保护并重新读取安装包，不执行。"));return;}
    struct Hold{HANDLE h;~Hold(){CloseHandle(h);}} hold{h};
    BY_HANDLE_FILE_INFORMATION fi{};
    if(!GetFileInformationByHandle(h,&fi)||(fi.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){failed(QStringLiteral("安装包不是普通本地文件，不执行。"));return;}
    QCryptographicHash hash(QCryptographicHash::Sha256);qint64 n=0;char buffer[64*1024];
    while(true){DWORD read=0;if(!ReadFile(h,buffer,DWORD(sizeof buffer),&read,nullptr)){failed(QStringLiteral("安装包重新校验失败，不执行。"));return;}if(read==0)break;if(qint64(read)>p->release.installer.size-n){failed(QStringLiteral("安装包大小发生变化，不执行。"));return;}n+=read;hash.addData(QByteArrayView(buffer,qsizetype(read)));}
    if(n!=p->release.installer.size||QString::fromLatin1(hash.result().toHex())!=p->release.installer.hash){failed(QStringLiteral("安装包内容发生变化，不执行。"));return;}
    // Ordinary Windows ShellExecuteEx preserves zone checks and Windows UI.
    // Only the exact verified absolute executable, no command or parameters.
    const auto working=QDir::toNativeSeparators(p->folder->path()).toStdWString();
    SHELLEXECUTEINFOW launch{};launch.cbSize=sizeof(launch);launch.fMask=SEE_MASK_NOASYNC|SEE_MASK_NOCLOSEPROCESS;
    launch.lpVerb=L"open";launch.lpFile=path.c_str();launch.lpDirectory=working.c_str();launch.nShow=SW_SHOWNORMAL;
    if(!ShellExecuteExW(&launch)){failed(QStringLiteral("Windows 未能启动安装器，可能已被用户或系统安全策略取消。"));return;}
    if(!launch.hProcess){
        p->folder->setAutoRemove(false);
        QMessageBox::warning(nullptr,QStringLiteral("更新交接未确认"),QStringLiteral("Windows 未返回安装器进程句柄，无法确认交接；不会自动重试。请先检查是否已出现安装窗口。\n保留下载目录：%1").arg(dir.absoluteFilePath()));
        return;
    }
    CloseHandle(launch.hProcess);
    p->folder->setAutoRemove(false);
#else
    failed(QStringLiteral("安装仅适用于 Windows x64。"));
#endif
}

inline void addStartupCheck(QAction *entry){
    if(qApp->property("radarTestMode").toBool()||qApp->property("radardeskUpdateScheduled").toBool())return;
    QFile marker(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("installed.marker")));
    if(!marker.open(QIODevice::ReadOnly)||marker.read(128)!=QByteArray("RadarDesk windows-x64 installed\n"))return;
    const qint64 now=QDateTime::currentSecsSinceEpoch();QSettings s(QSettings::IniFormat,QSettings::UserScope,QStringLiteral("RadarDesk"),QStringLiteral("RadarDeskUpdates"));
    const qint64 last=s.value(QStringLiteral("lastAutomaticCheck"),0).toLongLong();if(last>0&&now>=last&&now-last<86400)return;
    qApp->setProperty("radardeskUpdateScheduled",true);
    const UpdateMenuCheck menuCheck(entry);
    QTimer::singleShot(2000,entry,[entry,menuCheck]{
        if(!menuCheck.current())return;
        QSettings(QSettings::IniFormat,QSettings::UserScope,QStringLiteral("RadarDesk"),QStringLiteral("RadarDeskUpdates")).setValue(QStringLiteral("lastAutomaticCheck"),QDateTime::currentSecsSinceEpoch());
        auto *f=new Fetch(entry);f->metadata(qApp->applicationVersion(),[f,menuCheck](Check result){
            menuCheck.present(result);
            f->deleteLater();
        });
    });
}
} // namespace rd::updates
