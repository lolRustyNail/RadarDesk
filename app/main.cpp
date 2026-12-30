// SPDX-License-Identifier: MIT
#include "app/replay_csv_audit.h"
#include "app/cross_format_audit.h"
#include "app/fault_window_async_audit.h"
#include "app/recovery_transaction_audit.h"
#include <QAction>
#include <QCheckBox>
#include "app/mainwindow.h"
#include "app/tx_draft_exchange_audit.h"
#include "app/bookmark_window_regression.h"
#include "app/workspace_navigation_audit.h"
#include "app/workspace_font_audit.h"
#if defined(Q_OS_WIN) && QT_POINTER_SIZE == 8
#include "app/update_dialog.h"
#endif
#include "app/workspace_regression.h"
#include "app/free_workspace_regression.h"
#include "app/workspace_ui_audit.h"
#include "app/terminal_highlight_regression.h"
#include "app/compact_workspace_regression.h"
#include "app/terminal_density_audit.h"
#include "app/tx_inspector_regression.h"
#include "app/dbc_provenance_regression.h"
#include "app/replay_transport_regression.h"
#include "app/data_first_workspace_regression.h"
#include "app/session_result_regression.h"
#include "app/archive_find_audit.h"
#include "app/project_dbc_recovery_audit.h"
#include "app/trace_signal_link_audit.h"
#include "app/asc_import_audit.h"
#include "app/replay_provenance_ui_audit.h"
#include "app/replay_health_ui_audit.h"
#include "app/rx_flag_provenance_audit.h"
#include "app/bookmark_identity_audit.h"
#include "app/endpoint_navigation_audit.h"
#include "drivers/can_device_panel.h"
#ifdef RADARDESK_HAVE_SERIALPORT
#include "drivers/serial_panel.h"
#endif
#include "drivers/can_rx_backend.h"
#include "ui/theme.h"
#include "ui/channel_stats.h"
#include "ui/trace_terminal.h"
#include "ui/tx_panel.h"
#include "ui/signal_scope.h"
#include "ui/dbc_browser.h"
#include "ui/session_manager.h"
#include "ui/fault_trigger_panel.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QStyleFactory>
#include <QTimer>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QDebug>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QDockWidget>
#include <QTableView>
#include <QLabel>
#include <QComboBox>
#include <QPushButton>
#include <QPointer>
#include <QLineEdit>
#include <QInputMethodEvent>
#include <QTableWidget>
#include <QListWidget>
#include <QJsonObject>
#include <QMessageBox>
#include <QInputDialog>
#include <QTextBrowser>
#include <QTextDocument>
#include <QSlider>
#include <QSpinBox>
#include <QElapsedTimer>
#include <QPainter>
#include <QIcon>
#include <QPixmap>
#include <QRegularExpression>
#include <algorithm>
#include <QAbstractButton>
#include <QAbstractItemModel>
#include <QImage>
#include <QCoreApplication>
#include <QWidget>
#include <QStringList>
#include <QEventLoop>
#include <memory>
#include <QFile>
#include <QCryptographicHash>
#include <QSettings>
#include <QDialog>
#include <QToolBar>
#include <QStatusBar>
#include <QTabBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QJsonDocument>
#include <QJsonArray>
#include <QDir>
#include "ui/device_workspace_widgets.h"

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setApplicationName("CanDesk");
    app.setDesktopFileName("CanDesk");
    app.setOrganizationName("CanDesk");
    app.setApplicationVersion(RADARDESK_VERSION);
    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("CanDesk Native · automotive development workspace: mock CAN / optional ZLG Win64 "
                       "default listen-only / explicit bench CAN TX / optional UART RX/TX"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption smoke("smoke", "Run native GUI smoke checks and exit.");
    QCommandLineOption captures("screenshot-dir", "Save actual widget screenshots to the directory.", "dir");
    QCommandLineOption windowSize("window-size", "Window size in WxH pixels for verification.", "WxH");
    parser.addOption(smoke);
    parser.addOption(captures);
    parser.addOption(windowSize);
    QCommandLineOption fontSize("font-size", "Temporary 9/10/11pt interface font for viewport verification.", "pt");
    parser.addOption(fontSize);
    QCommandLineOption acceptanceDir(
        "acceptance-dir",
        "Open an isolated synthetic guided acceptance window and create a new child folder here.", "folder");
    QCommandLineOption acceptanceSmoke("acceptance-smoke",
                                       "Run actual guided UI acceptance actions and exit; no hardware.");
    QCommandLineOption acceptanceScreens("acceptance-screens-dir",
                                         "Save actual guided acceptance screenshots during acceptance-smoke.",
                                         "dir");
    parser.addOption(acceptanceDir);
    parser.addOption(acceptanceSmoke);
    parser.addOption(acceptanceScreens);
    QCommandLineOption appearance("theme", "Interface appearance: light or dark (does not persist).", "mode");
    QCommandLineOption settingsSmoke("settings-smoke",
                                     "Verify actual native workbench navigation and settings controls.");
    QCommandLineOption bookmarkSmoke("bookmark-smoke",
                                     "Verify aged-out early bookmark against strict synthetic replay.");
    parser.addOption(appearance);
    parser.addOption(settingsSmoke);
    parser.addOption(bookmarkSmoke);
    QCommandLineOption bookmarkWindow("bookmark-window-audit", "Verify original reader window restoration through the native bookmark tree.");
    parser.addOption(bookmarkWindow);
    QCommandLineOption navigationAudit("workspace-navigation-audit","Verify grouped commands, caption layout and session-exact bookmark deletion.");
    parser.addOption(navigationAudit);
    QCommandLineOption fontAudit("workbench-font-audit","Offline rendered-glyph, density and safety-control audit on CAN receive/transmit pages.");
    parser.addOption(fontAudit);
    QCommandLineOption nativeFrameAudit("workspace-native-frame-audit","Verify actual native title drag, resize, minimize/maximize and restore on a disposable test desktop.");
    parser.addOption(nativeFrameAudit);
    QCommandLineOption canDeviceSmoke(
        "can-device-smoke",
        "Verify the actual ZLG device panel and RX guards without loading any DLL or device.");
    QCommandLineOption sdkProbeFile(
        "sdk-probe-file", "Explicit local file-only SDK probe for can-device-smoke; never opens driver.",
        "path");
    parser.addOption(canDeviceSmoke);
    parser.addOption(sdkProbeFile);
    QCommandLineOption replayFileSmoke("replay-smoke-file",
                                       "Explicit local synthetic long trace: test cancellation, strict open, rapid seek, screenshots.",
                                       "jsonl");
    parser.addOption(replayFileSmoke);
    QCommandLineOption workspaceSmoke("workspace-smoke", "Test clean device-first workspace, offline bindings and project restore; no hardware.");
    parser.addOption(workspaceSmoke);
    QCommandLineOption workspaceLifecycle("workspace-lifecycle", "Run extended native offline device/control/project/layout and lifecycle regression.");
    parser.addOption(workspaceLifecycle);
    QCommandLineOption replaySourcesAudit("replay-sources-audit", "Test verified whole-file sources and explorer filtering with the native workbench; no hardware.");
    parser.addOption(replaySourcesAudit);
    QCommandLineOption archiveFindAudit("archive-find-audit", "Verify native whole-archive CAN match preview and unchanged workbench state; no hardware.");
    parser.addOption(archiveFindAudit);
    QCommandLineOption replayInvalidNoticeAudit("replay-invalid-notice-audit", "Verify Chinese invalid replay action hints and retained technical diagnostics through real offline find, slider and scope controls.");
    parser.addOption(replayInvalidNoticeAudit);
    QCommandLineOption projectDbcRecoveryAudit("project-dbc-recovery-audit", "Verify actual offline project DBC recovery and Save As without activating missing mappings.");
    parser.addOption(projectDbcRecoveryAudit);
    QCommandLineOption dbcChannelUiAudit("dbc-channel-ui-audit", "Check channel-context DBC imports in the native offline workbench.");
    parser.addOption(dbcChannelUiAudit);
    QCommandLineOption txDraftExchangeAudit("tx-draft-exchange-audit","Verify offline native CAN draft preview, project save/reopen and exact export.");
    parser.addOption(txDraftExchangeAudit);
    QCommandLineOption rxSignalAudit("rx-signal-link-audit", "Verify exact read-only RX row to DBC/curve navigation.");
    parser.addOption(rxSignalAudit);
    QCommandLineOption ascAudit("asc-import-audit", "Verify read-only ASC import through actual native workbench controls.");
    parser.addOption(ascAudit);
    QCommandLineOption replayProvenanceUiAudit(
        "replay-provenance-ui-audit",
        "Test real offline replay observation/source labels and unchanged CSV semantics.");
    parser.addOption(replayProvenanceUiAudit);
    QCommandLineOption replayHealthUiAudit(
        "replay-health-ui-audit", "Exercise actual Health and status declaration semantics; offline only.");
    parser.addOption(replayHealthUiAudit);
    QCommandLineOption rxFlagProvenanceAudit(
        "rx-flag-provenance-audit",
        "Verify read-only original CAN flags and length/code presentation without transport.");
    parser.addOption(rxFlagProvenanceAudit);
    QCommandLineOption bookmarkIdentityAudit(
        "bookmark-identity-audit",
        "Test persistent archive bookmark identity and explicit migration; offline only.");
    parser.addOption(bookmarkIdentityAudit);
    QCommandLineOption denseBookmarkProbe("bookmark-dense-boundary-probe", "Isolated software probe for exact bookmark navigation with 30000 equal-time original records.");
    parser.addOption(denseBookmarkProbe);
    QCommandLineOption endpointAudit("endpoint-navigation-audit", "Verify exact physical endpoint navigation in the offline workbench.");
    parser.addOption(endpointAudit);
    QCommandLineOption freeWorkspaceRegression("free-workspace-regression", "Run native free canvas gesture, geometry and persistence regression; no hardware.");
    parser.addOption(freeWorkspaceRegression);
    QCommandLineOption uiAudit("ui-audit", "Run actual native UI accessibility, compact toolbar and free-canvas viewport audit; no hardware.");
    parser.addOption(uiAudit);
    QCommandLineOption highlightAudit("terminal-highlight-audit", "Run native terminal rule editing, replay and project validation; no hardware.");
    parser.addOption(highlightAudit);
    QCommandLineOption compactAudit("compact-workspace-audit", "Run actual per-control compact title, movement, docking, persistence and lifecycle checks; no hardware.");
    parser.addOption(compactAudit);
    QCommandLineOption replayCsvAudit("replay-csv-audit", "Exercise cancellable, transactional offline CSV export; synthetic files only.");
    parser.addOption(replayCsvAudit);
    QCommandLineOption crossFormatAudit("cross-format-audit", "Verify integrated native/ASC/recovery/export gates and Trace identities; synthetic files only.");
    parser.addOption(crossFormatAudit);
    QCommandLineOption faultWindowAudit("fault-window-async-audit", "Test responsive offline fault slice export using synthetic records only.");
    parser.addOption(faultWindowAudit);
    QCommandLineOption recoveryAudit("recovery-transaction-audit", "Exercise cancellable interrupted-capture recovery; synthetic files only.");
    parser.addOption(recoveryAudit);
    QCommandLineOption terminalDensityAudit("terminal-density-audit","Run compact, data-first terminal viewport and real popup tests; no hardware.");
    parser.addOption(terminalDensityAudit);
    QCommandLineOption txInspectorAudit("tx-inspector-audit", "Test native Inspector text and offline state, including independent Mock. No hardware.");
    parser.addOption(txInspectorAudit);
    QCommandLineOption dbcProvenanceAudit("dbc-provenance-audit", "Verify native recording-start DBC fingerprints and read-only comparison with synthetic data.");
    parser.addOption(dbcProvenanceAudit);
    QCommandLineOption replayTransportAudit("replay-transport-audit", "Test native read-only replay transport and independent latest signal observations; no hardware.");
    parser.addOption(replayTransportAudit);
    QCommandLineOption dataFirstWorkspaceAudit("data-first-workspace-audit", "Test actual four-reader first rows and layout/focus restoration; no hardware.");
    parser.addOption(dataFirstWorkspaceAudit);
    QCommandLineOption sessionResultAudit("session-result-audit", "Test real session-center replay result, retry, cancellation and metadata guards; no hardware.");
    parser.addOption(sessionResultAudit);
#if defined(Q_OS_WIN) && QT_POINTER_SIZE == 8
    QCommandLineOption updateTlsCheck("update-tls-check", "Verify the native Schannel update TLS backend without contacting a server.");
    parser.addOption(updateTlsCheck);
    QCommandLineOption zlgPackageCheck("zlg-package-check", "Check the installed 200U panel and exact app-local SDK files, without opening hardware.");
    parser.addOption(zlgPackageCheck);
#endif
    parser.process(app);
#if defined(Q_OS_WIN) && QT_POINTER_SIZE == 8
    if(parser.isSet(zlgPackageCheck)) {
        rd::EventHub hub;
        rd::drivers::CanDevicePanel panel(&hub);
        auto *channel=panel.findChild<QCheckBox *>("canChannel0Enabled");
        auto *mode=panel.findChild<QComboBox *>("canBusMode");
        QString details, error, runtimeError;
        const bool files=rd::drivers::inspectZlgDeployment(rd::drivers::bundledZlgLibraryPath(), &details, &error);
        const bool runtime=rd::drivers::inspectZlgSystemRuntime(&runtimeError);
        const bool ok=rd::drivers::zlgBackendBuilt()&&rd::drivers::prepareZlgWorkingDirectory()&&
            files&&channel&&channel->isChecked()&&mode&&!panel.findChild<QWidget *>("canSdkPath")&&
            (runtime||!runtimeError.isEmpty())&&
            mode->currentData().toInt()==int(rd::drivers::CanBusMode::ListenOnly)&&
            !panel.isBusy()&&!panel.isReceiving()&&!hub.externalCanActive()&&!panel.physicalTxReady();
        qInfo().noquote()<<"CANDESK ZLG PACKAGE"<<(ok?"PASS":"FAIL")
                         <<"app-local, file-only, no hardware; VC120 files:"
                         <<(runtime?QStringLiteral("present (not loaded)"):runtimeError)<<error;
        return ok?0:1;
    }
    if(parser.isSet(updateTlsCheck)) {
        const bool ok=rd::updates::nativeTlsReady();
        qInfo()<<"CANDESK UPDATE TLS"<<QSslSocket::activeBackend()<<(ok?"PASS":"FAIL");
        return ok?0:1;
    }
#endif
    const bool workspaceAudit = parser.isSet(crossFormatAudit) || parser.isSet(faultWindowAudit) || parser.isSet(recoveryAudit) || parser.isSet(replayCsvAudit) || parser.isSet(fontAudit) || parser.isSet(navigationAudit) ||
                                parser.isSet(nativeFrameAudit) || parser.isSet(bookmarkWindow) ||
                                parser.isSet(workspaceLifecycle) || parser.isSet(replaySourcesAudit) ||
                                parser.isSet(replayTransportAudit) || parser.isSet(terminalDensityAudit) ||
                                parser.isSet(dataFirstWorkspaceAudit) || parser.isSet(archiveFindAudit) || parser.isSet(replayInvalidNoticeAudit) ||
                                parser.isSet(projectDbcRecoveryAudit) || parser.isSet(dbcChannelUiAudit) ||
                                parser.isSet(rxSignalAudit) || parser.isSet(ascAudit) ||
                                parser.isSet(replayProvenanceUiAudit) || parser.isSet(endpointAudit) || parser.isSet(bookmarkIdentityAudit) || parser.isSet(denseBookmarkProbe) || parser.isSet(txDraftExchangeAudit) || parser.isSet(replayHealthUiAudit) || parser.isSet(rxFlagProvenanceAudit);
    const bool testMode = parser.isSet(smoke) || parser.isSet(captures) || parser.isSet(acceptanceDir) ||
                          parser.isSet(acceptanceSmoke) || parser.isSet(settingsSmoke) ||
                          parser.isSet(bookmarkSmoke) || parser.isSet(canDeviceSmoke) || parser.isSet(replayFileSmoke) ||
                          parser.isSet(workspaceSmoke) || workspaceAudit || parser.isSet(freeWorkspaceRegression) ||
                          parser.isSet(uiAudit) || parser.isSet(highlightAudit) || parser.isSet(compactAudit) ||
                          parser.isSet(txInspectorAudit) || parser.isSet(dbcProvenanceAudit) || parser.isSet(sessionResultAudit);
    app.setProperty("radarTestMode", testMode);
    app.setProperty("radardeskChromeAudit",parser.isSet(navigationAudit) || parser.isSet(fontAudit));
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    // Launchers and shortcuts may supply an unrelated working directory.
    // Set this once at startup, never during an active device session.
    if (!testMode && rd::drivers::zlgBackendBuilt() && !rd::drivers::prepareZlgWorkingDirectory())
        qWarning() << "Cannot set the ZLG working directory, hardware access will remain blocked.";
#endif
    QSettings uiPreferences;
    if (!testMode && !uiPreferences.contains("migration/radarDeskV1")) {
        QSettings legacy(QStringLiteral("RadarDesk"), QStringLiteral("RadarDesk"));
        for (const auto &key : legacy.allKeys()) {
            if ((key == "ui/fontPt" || key == "ui/appearance" || key.startsWith("devices/zlg200u/mode/")) &&
                !uiPreferences.contains(key))
                uiPreferences.setValue(key, legacy.value(key));
        }
        uiPreferences.setValue("migration/radarDeskV1", true);
        uiPreferences.sync();
    }
    const QString requested = parser.isSet(appearance) ? parser.value(appearance).trimmed().toLower()
                              : testMode               ? QStringLiteral("dark")
                                         : uiPreferences.value("ui/appearance", "dark").toString();
    if (requested != "light" && requested != "dark") {
        qCritical() << "--theme must be light or dark";
        return 2;
    }
    rd::theme::apply(app, rd::theme::Density::Compact,
                     requested == "dark" ? rd::theme::Appearance::Dark : rd::theme::Appearance::Light);
    if (!testMode) {
        rd::theme::setInterfacePointSize(app,qBound(9, uiPreferences.value("ui/fontPt", 9).toInt(), 11));
    }

    if (parser.isSet(fontSize)) {
        bool ok = false;
        const int pt = parser.value(fontSize).toInt(&ok);
        if (!ok || pt < 9 || pt > 11) {
            qCritical() << "--font-size must be 9, 10 or 11";
            return 2;
        }
        rd::theme::setInterfacePointSize(app,pt);
    }
    const bool guided = parser.isSet(acceptanceDir) || parser.isSet(acceptanceSmoke);
    std::unique_ptr<QTemporaryDir> automaticFolder;
    QString acceptanceBase = parser.value(acceptanceDir);
    if (guided && acceptanceBase.isEmpty()) {
        automaticFolder = std::make_unique<QTemporaryDir>();
        if (!automaticFolder->isValid()) {
            qCritical() << "Cannot create temporary acceptance directory";
            return 1;
        }
        acceptanceBase = automaticFolder->path();
    }
    rd::MainWindow w(nullptr, guided || parser.isSet(bookmarkSmoke), testMode && !parser.isSet(workspaceSmoke) && !workspaceAudit && !parser.isSet(freeWorkspaceRegression) && !parser.isSet(uiAudit) && !parser.isSet(highlightAudit) && !parser.isSet(compactAudit) && !parser.isSet(txInspectorAudit) && !parser.isSet(sessionResultAudit));
    if (parser.isSet(windowSize)) {
        const auto m = QRegularExpression("^(\\d+)x(\\d+)$", QRegularExpression::CaseInsensitiveOption)
                           .match(parser.value(windowSize));
        if (m.hasMatch())
            w.resize(qBound(w.minimumWidth(), m.captured(1).toInt(), 3840), qBound(w.minimumHeight(), m.captured(2).toInt(), 2160));
    }
    w.show();
    if(parser.isSet(navigationAudit))return rd::runWorkspaceNavigationAudit(w,parser.value(captures));
    if(parser.isSet(fontAudit))return rd::runWorkspaceFontAudit(w,parser.value(captures));
    if(parser.isSet(nativeFrameAudit))return rd::runWorkspaceNativeFrameAudit(w,parser.value(captures));
    if(parser.isSet(bookmarkWindow))return rd::runBookmarkWindowRegression(w);
    if(parser.isSet(txInspectorAudit))return rd::runTxInspectorRegression(w,parser.value(captures));
    if(parser.isSet(dbcProvenanceAudit))return rd::runDbcProvenanceRegression(w,parser.value(captures));
    if(parser.isSet(replaySourcesAudit))return rd::runReplaySourcesAudit(w,parser.value(captures));
    if(parser.isSet(replayTransportAudit))return rd::runReplayTransportRegression(w,parser.value(captures));
    if(parser.isSet(dataFirstWorkspaceAudit))return rd::runDataFirstWorkspaceRegression(w,parser.value(captures));
    if(parser.isSet(sessionResultAudit))return rd::runSessionResultRegression(w,parser.value(captures));
    if(parser.isSet(archiveFindAudit))return rd::runArchiveFindAudit(w,parser.value(captures));
    if(parser.isSet(replayInvalidNoticeAudit))return rd::runReplayInvalidationNoticeAudit(w,parser.value(captures));
    if(parser.isSet(endpointAudit))return rd::runEndpointNavigationAudit(w,parser.value(captures));
    if(parser.isSet(denseBookmarkProbe))return rd::runDenseBookmarkBoundaryProbe(w,parser.value(captures));
    if (parser.isSet(bookmarkIdentityAudit))
        return rd::runBookmarkIdentityAudit(w, parser.value(captures));
    if (parser.isSet(rxFlagProvenanceAudit))
        return rd::runRxFlagProvenanceAudit(w, parser.value(captures));
    if (parser.isSet(replayHealthUiAudit))
        return rd::runReplayHealthUiAudit(w, parser.value(captures));
    if (parser.isSet(replayProvenanceUiAudit))
        return rd::runReplayProvenanceUiAudit(w, parser.value(captures));
    if(parser.isSet(ascAudit))return rd::runAscImportAudit(w,parser.value(captures));
    if(parser.isSet(rxSignalAudit))return rd::runTraceSignalLinkAudit(w,parser.value(captures));
    if(parser.isSet(dbcChannelUiAudit))return rd::runDbcChannelUiAudit(w);
    if(parser.isSet(txDraftExchangeAudit))return rd::runTxDraftExchangeAudit(w,parser.value(captures));
    if(parser.isSet(projectDbcRecoveryAudit))return rd::runProjectDbcRecoveryAudit(w,parser.value(captures));
    if(parser.isSet(uiAudit))return rd::runUiAuditRegression(w,parser.value(captures));
    if(parser.isSet(highlightAudit))return rd::runTerminalHighlightRegression(w,parser.value(captures));
    if(parser.isSet(recoveryAudit))return rd::runRecoveryTransactionAudit(w);
    if(parser.isSet(faultWindowAudit))return rd::runFaultWindowAsyncAudit(w,parser.value(captures));
    if(parser.isSet(replayCsvAudit))return rd::runReplayCsvAudit(w);
    if(parser.isSet(crossFormatAudit))return rd::runCrossFormatAudit(w,parser.value(captures));
    if(parser.isSet(terminalDensityAudit))return rd::runTerminalDensityAudit(w,parser.value(captures));
    if(parser.isSet(compactAudit))return rd::runCompactWorkspaceRegression(w,parser.value(captures));
    if(parser.isSet(freeWorkspaceRegression))return rd::runFreeWorkspaceRegression(w,parser.value(captures));
    if(parser.isSet(workspaceLifecycle)){
        w.setWorkspaceFreeLayout(false);
        const auto dir=parser.value(captures);
        QTimer::singleShot(260,&w,[&w,&app,dir]{app.exit(rd::runWorkspaceRegression(w,dir));});
        return app.exec();
    }
    if (parser.isSet(workspaceSmoke)) {
        w.setWorkspaceFreeLayout(false);
        const QString shots=parser.value(captures);
        QTimer::singleShot(260,&w,[&w,&app,shots]{
            bool ok=true;int checks=0;
            auto check=[&](bool result,const QString &label){++checks;ok &= result;
                qInfo().noquote()<<(result?"PASS":"FAIL")<<label;};
            auto settle=[](int ms=100){QEventLoop loop;QTimer::singleShot(ms,&loop,&QEventLoop::quit);loop.exec();};
            auto shot=[&](const QString &name){
                settle(180);if(shots.isEmpty())return;
                if(w.statusBar())w.statusBar()->clearMessage();
                QApplication::processEvents();
                QDir().mkpath(shots);
                check(w.grab().save(QDir(shots).filePath(name+".png")),QStringLiteral("capture ")+name);
            };
            auto *tabs=w.findChild<QTabWidget*>("primaryTabs");
            auto *tree=w.findChild<QTreeWidget*>("projectTree");
            auto *welcome=w.findChild<rd::WorkspaceWelcome*>();
            QString error,can,serial,eth;
            check(w.deviceWorkspaceMode()&&!w.hub()->mockAllowed()&&w.workspaceRegistry().devices().isEmpty()&&w.workspaceRegistry().views().isEmpty(),"clean normal workspace, zero configured devices and widgets");
            check(tabs&&tabs->count()==0&&welcome&&welcome->isVisible(),"native welcome visible and no default views");
            w.hub()->startMock();w.hub()->seedDemo();settle();
            check(!w.hub()->isMockRunning()&&w.hub()->snapshot().isEmpty()&&!w.hub()->txArmed(),"normal Mock ingress disabled");
            check(w.txPanel()->config().value("jobs").toArray().isEmpty()&&!w.txPanel()->databaseForChannel("CAN0"),"no synthetic TX drafts or DBC");
            shot("01-empty");
            // Drafts for other transports may remain in the form, but they
            // must not leak through the actual Add button into a new profile.
            if(auto *action=w.findChild<QAction*>("workspaceAddDevice")){
                for(int target=0;target<3;++target){
                    bool draftIntact=false;QString rejected;
                    QTimer::singleShot(50,&w,[&]{
                        auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                        if(!dialog)return;
                        auto *kind=dialog->findChild<QComboBox*>("deviceKindPicker");
                        auto *index=dialog->findChild<QSpinBox*>("addDeviceIndex");
                        auto *port=dialog->findChild<QLineEdit*>("devicePortName");
                        auto *button=dialog->findChild<QPushButton*>("confirmAddDevice");
                        if(!kind||!index||!port||!button){dialog->reject();return;}
                        kind->setCurrentIndex(0);index->setValue(7);
                        kind->setCurrentIndex(1);port->setText("COM14");
                        kind->setCurrentIndex(0);
                        draftIntact=index->isVisible()&&index->value()==7&&!port->isVisible();
                        kind->setCurrentIndex(target);
                        draftIntact=draftIntact&&(index->isVisible()==(target==0))&&
                                    (port->isVisible()==(target==1))&&port->text()=="COM14";
                        // If a regression leaves an invalid *hidden* field,
                        // capture and dismiss the real warning instead of hanging.
                        QTimer::singleShot(80,dialog,[dialog,&rejected]{
                            if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
                                rejected=box->text();box->reject();dialog->reject();
                            }
                        });
                        button->click();
                    });
                    action->trigger();
                    if(!rejected.isEmpty())qInfo().noquote()<<"Add form refused:"<<rejected;
                    const auto devices=w.workspaceRegistry().devices();
                    const auto wanted=target==0?rd::DeviceKind::Zlg200U:target==1?rd::DeviceKind::Serial:rd::DeviceKind::EthernetPlanned;
                    const bool correct=devices.size()==1&&devices.first().kind==wanted&&
                        devices.first().canIndex==(target==0?7:0)&&devices.first().port==(target==1?QStringLiteral("COM14"):QString())&&
                        !w.hub()->externalCanActive()&&!w.hub()->txArmed()&&!w.hub()->externalSerialEpoch("SERIAL:COM14");
                    check(draftIntact&&rejected.isEmpty()&&correct,
                          QStringLiteral("add form submits only the selected transport fields: ")+rd::WorkspaceRegistry::deviceKindKey(wanted));
                    for(const auto &device:devices)w.removeWorkspaceDevice(device.id,&error);
                }
            }
            // Exercise the actual modal form with a committed Chinese IME name.
            const QString customName=QStringLiteral("左前雷达");
            bool dialogConfirmed=false;
            if(auto *action=w.findChild<QAction*>("workspaceAddDevice")){
                QTimer::singleShot(50,&w,[&]{
                    if(auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget())){
                        auto *button=dialog->findChild<QPushButton*>("confirmAddDevice");
                        auto *kind=dialog->findChild<QComboBox*>("deviceKindPicker");
                        auto *name=dialog->findChild<QLineEdit*>("deviceProfileName");
                        if(kind&&name){
                            kind->setCurrentIndex(1);
                            check(name->text()==QStringLiteral("调试串口"),"unchanged device name follows the selected device type");
                            QInputMethodEvent write;write.setCommitString(customName);
                            name->selectAll();QApplication::sendEvent(name,&write);
                            kind->setCurrentIndex(2);const bool keptOnFirstChange=name->text()==customName;
                            kind->setCurrentIndex(0);
                            check(keptOnFirstChange&&name->text()==customName,"manually entered device name survives type switch and return");
                            name->selectAll();QInputMethodEvent spaces;spaces.setCommitString(QStringLiteral("  "));
                            QApplication::sendEvent(name,&spaces);kind->setCurrentIndex(1);
                            check(name->text()==QStringLiteral("调试串口"),"cleared name resumes the type default on the next switch");
                            name->selectAll();QApplication::sendEvent(name,&write);kind->setCurrentIndex(0);
                        }
                        dialogConfirmed=button&&kind&&name;if(dialogConfirmed)button->click();else dialog->reject();
                    }
                });
                action->trigger();
            }
            check(dialogConfirmed&&w.workspaceRegistry().devices().size()==1,"actual add-device dialog adds disconnected CAN profile");
            if(!w.workspaceRegistry().devices().isEmpty())can=w.workspaceRegistry().devices().first().id;
            const auto named=w.workspaceRegistry().device(can);
            check(named&&named->label==customName&&!w.hub()->externalCanActive()&&!w.hub()->txArmed(),
                  "add commits the typed display name without a physical connection or send grant");
            if(auto *action=w.findChild<QAction*>("workspaceAddDevice")){
                bool fresh=false;
                QTimer::singleShot(50,&w,[&]{
                    if(auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget())){
                        auto *name=dialog->findChild<QLineEdit*>("deviceProfileName");
                        fresh=name&&!name->isModified()&&!name->text().isEmpty()&&name->text()!=customName;dialog->reject();
                    }
                });
                action->trigger();
                check(fresh&&w.workspaceRegistry().devices().size()==1,"a new cancelled add dialog never inherits another profile name");
            }
            auto *canSettings=w.findChild<rd::drivers::CanDevicePanel*>();
            check(canSettings&&!can.isEmpty()&&!canSettings->isBusy(),"device configuration open with hardware still disconnected");
            const QJsonObject requestedCan{{"schema",1},{"channels",QJsonArray{
                QJsonObject{{"index",0},{"enabled",true},{"arbitrationBps",250000},{"dataBps",2000000},{"nonIso",false}},
                QJsonObject{{"index",1},{"enabled",true},{"arbitrationBps",500000},{"dataBps",2000000},{"nonIso",true}}}}};
            check(canSettings&&canSettings->applyWorkspaceConfig(requestedCan,&error),"apply safe CAN bitrates offline");
            shot("02a-device-config");
            if(auto *dock=w.findChild<QDockWidget*>("canDeviceDock"))dock->hide();
            check(w.addWorkspaceDevice(rd::DeviceKind::Serial,"调试串口", "COM3",0,&serial,&error),"add disconnected serial profile");
            check(w.addWorkspaceDevice(rd::DeviceKind::EthernetPlanned,"Ethernet",{},0,&eth,&error),"add planned Ethernet placeholder");
            check(w.workspaceRegistry().endpoints().size()==3&&!w.hub()->externalCanActive(),"only ZLG two CAN and serial one endpoint; Ethernet no adapter");
            check(tree&&tree->topLevelItemCount()==1,"device/project tree exists");
            shot("02-device-profiles");
            bool viewDialog=false;
            if(auto *action=w.findChild<QAction*>("workspaceAddView")){
                QTimer::singleShot(50,&w,[&]{
                    if(auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget())){
                        auto *button=dialog->findChild<QPushButton*>("confirmAddView");
                        viewDialog=button!=nullptr;if(button)button->click();else dialog->reject();
                    }
                });
                action->trigger();
            }
            check(viewDialog&&w.workspaceRegistry().view("trace").has_value(),"actual add-widget dialog creates an unbound Trace");
            shot("02b-unbound-trace");
            const QJsonObject requestedSerial{{"schema",1},{"baud",57600},{"dataBits",7},{"parity","E"},{"stopBits",2}};
#ifdef RADARDESK_HAVE_SERIALPORT
            auto *serialSettings=w.findChild<rd::drivers::SerialPanel*>();
            check(serialSettings&&serialSettings->applyWorkspaceConfig("SERIAL:COM3",requestedSerial,&error),"apply safe UART draft offline");
#endif
            check(w.addWorkspaceView(rd::ViewKind::Console,"consoleDock",{},nullptr,&error),"add CLI independently");
            check(w.addWorkspaceView(rd::ViewKind::Log,"logDock",{},nullptr,&error),"add RX-only Log independently");
            check(w.addWorkspaceView(rd::ViewKind::Uart,"uartDock",{},nullptr,&error),"add UART independently");
            check(w.addWorkspaceView(rd::ViewKind::Tx,"tx",{},nullptr,&error),"add TX independently");
            check(w.addWorkspaceView(rd::ViewKind::Trace,"trace2",QStringLiteral("第二个 Trace"),nullptr,&error),"second Trace independently");
            check(w.workspaceRegistry().view("consoleDock")->binding.isEmpty()&&w.workspaceRegistry().view("logDock")->binding.isEmpty(),"new widgets never bind by default");
            check(w.bindWorkspaceView("trace",can+"/can0",&error)&&w.bindWorkspaceView("consoleDock",can+"/can0",&error)&&w.bindWorkspaceView("logDock",can+"/can0",&error)&&w.bindWorkspaceView("tx",can+"/can1",&error)&&w.bindWorkspaceView("uartDock",serial+"/uart",&error),"same CAN0 simultaneously and independent source bindings");
            check(!w.bindWorkspaceView("trace2",serial+"/uart",&error)&&w.workspaceRegistry().view("trace2")->binding.isEmpty(),"incompatible source rejected atomically");
            w.showWorkspaceView("trace");
            // Keep separate terminals visible; remove unneeded visual clutter only by actual close controls.
            check(w.findChild<rd::SourcePane*>("workspacePane_consoleDock")&&w.findChild<rd::SourcePane*>("workspacePane_logDock")&&w.findChild<rd::SourcePane*>("workspacePane_uartDock"),"independent native source panes");
            check(!w.hub()->isMockRunning()&&!w.hub()->externalCanActive()&&!w.hub()->txArmed()&&w.hub()->snapshot().isEmpty(),"offline bindings no fake traffic or TX");
            shot("03-bound-debug-widgets");
            w.showWorkspaceView("tx");
            auto *focus=w.findChild<QAction*>("workspaceFocusAction");
            auto *logDock=w.findChild<QDockWidget*>("logDock");
            if(focus)focus->trigger();
            settle();
            check(focus&&logDock&&logDock->isHidden()&&w.workspaceRegistry().view("logDock")->binding==can+"/can0","focus hides dock without dissolving independent binding");
            shot("04-tx-bound-offline-focus");
            if(focus)focus->trigger();
            settle();
            check(logDock&&!logDock->isHidden(),"focus restore preserves dock");
            w.moveWorkspaceViewToDock("trace2");settle();
            check(w.findChild<QDockWidget*>("workspacePrimary_trace2")!=nullptr,"independent main control can move to native dock");
            QTemporaryDir temp;
            const auto path=temp.filePath("workspace.rdp");
            check(temp.isValid()&&w.saveProject(path,&error),"save v5 project");
            QFile f(path);check(f.open(QIODevice::ReadOnly),"read saved project");
            const auto saved=QJsonDocument::fromJson(f.readAll()).object();f.close();
            check(saved.value("version").toInt()==5&&saved.value("deviceWorkspace").isObject()&&!saved.value("physicalCanAutoConnect").toBool()&&!saved.value("txAuthorizationPersisted").toBool(),"v5 only configuration persisted");
            check(saved.value("deviceSettings").toObject().value(can).toObject()==requestedCan,"CAN parameters saved without runtime state");
#ifdef RADARDESK_HAVE_SERIALPORT
            check(saved.value("deviceSettings").toObject().value(serial).toObject()==requestedSerial,"UART settings saved without TX permission");
#endif
            check(w.removeWorkspaceDevice(can,&error)&&w.workspaceRegistry().view("trace")->binding.isEmpty()&&w.workspaceRegistry().view("logDock")->binding.isEmpty()&&!w.workspaceRegistry().view("uartDock")->binding.isEmpty(),"removing device clears only its dependent widgets");
            QString newCan;check(w.addWorkspaceDevice(rd::DeviceKind::Zlg200U,"替换 200U",{},0,&newCan,&error)&&newCan!=can&&w.workspaceRegistry().view("trace")->binding.isEmpty(),"replacement never inherits old bindings");
            const bool restored=w.openProject(path,&error);check(restored,"restore project: "+error);
            check(w.workspaceRegistry().devices().size()==3&&w.workspaceRegistry().views().size()==6&&w.workspaceRegistry().view("consoleDock")->binding==can+"/can0"&&w.workspaceRegistry().view("trace2")->binding.isEmpty(),"restored exact configured endpoint identities");
            settle();
            check(!w.hub()->isMockRunning()&&!w.hub()->txArmed()&&!w.hub()->externalCanActive()&&w.hub()->snapshot().isEmpty(),"restored project remains offline and locked");
            check(canSettings&&canSettings->workspaceConfig()==requestedCan,"safe CAN parameters restored; no connection");
#ifdef RADARDESK_HAVE_SERIALPORT
            check(serialSettings&&serialSettings->workspaceConfig("SERIAL:COM3")==requestedSerial,"UART settings restored to exact source");
#endif
            check(w.findChild<QDockWidget*>("workspacePrimary_trace2")!=nullptr,"dock presentation restored");

            // Device settings must be preflighted before the real scene-reset
            // signal and registry/widget replacement, not merely diagnosed
            // and replaced by plausible default timings after the fact.
            const auto readBytes=[](const QString &p){QFile input(p);
                return input.open(QIODevice::ReadOnly)?input.readAll():QByteArray();};
            const auto writeProject=[](const QString &p,const QJsonObject &o){
                QFile output(p);const auto bytes=QJsonDocument(o).toJson();
                return output.open(QIODevice::WriteOnly|QIODevice::Truncate)&&output.write(bytes)==bytes.size();
            };
            const auto initialHash=QCryptographicHash::hash(readBytes(path),QCryptographicHash::Sha256);
            const auto offline=[&]{
                bool ok=canSettings&&!canSettings->isBusy()&&!canSettings->physicalTxReady()&&
                    !w.hub()->mockAllowed()&&!w.hub()->isMockRunning()&&!w.hub()->externalCanActive()&&
                    !w.hub()->externalSerialEpoch("SERIAL:COM3")&&!w.hub()->txArmed()&&
                    !w.hub()->recording()&&!w.hub()->replayMode()&&w.hub()->snapshot().isEmpty();
#ifdef RADARDESK_HAVE_SERIALPORT
                ok=ok&&serialSettings&&!serialSettings->isOpen()&&!serialSettings->anyTxAvailable()&&
                    !serialSettings->hasPendingSerialTx();
#endif
                return ok;
            };
            // Both a missing per-profile draft and an explicit empty object
            // remain accepted (older v5 projects used those safe defaults).
            auto defaults=saved;
            defaults["deviceSettings"]=QJsonObject{{can,QJsonObject{}}};
            const auto defaultsPath=temp.filePath("defaults.rdp");
            const QJsonObject defaultCan{{"schema",1},{"channels",QJsonArray{
                QJsonObject{{"index",0},{"enabled",true},{"arbitrationBps",500000},{"dataBps",2000000},{"nonIso",false}},
                QJsonObject{{"index",1},{"enabled",false},{"arbitrationBps",500000},{"dataBps",2000000},{"nonIso",false}}}}};
            check(writeProject(defaultsPath,defaults)&&w.openProject(defaultsPath,&error)&&offline()&&
                  canSettings->workspaceConfig()==defaultCan,
                  "v5 empty CAN object and omitted UART settings retain safe offline defaults");
#ifdef RADARDESK_HAVE_SERIALPORT
            const QJsonObject defaultSerial{{"schema",1},{"baud",115200},{"dataBits",8},{"parity","N"},{"stopBits",1}};
            check(serialSettings&&serialSettings->workspaceConfig("SERIAL:COM3")==defaultSerial,
                  "omitted UART profile does not inherit the old serial draft");
#endif
            // A legal portable project with a UART format is also testable
            // without SerialPort: save must retain the exact dormant format,
            // while runtime-only fields must never become permissions.
            auto portable=saved;
            auto savedCan=requestedCan;
            auto canRows=savedCan.value("channels").toArray();
            auto firstCan=canRows.at(0).toObject();firstCan["termination"]=1;
            canRows.replace(0,firstCan);savedCan["channels"]=canRows;
            savedCan["allowTx"]=true;savedCan["mode"]="ActiveBench";
            auto savedSerial=requestedSerial;savedSerial["allowTx"]=true;
            portable["deviceSettings"]=QJsonObject{{can,savedCan},{serial,savedSerial}};
            portable["physicalCanAutoConnect"]=true;portable["txAuthorizationPersisted"]=true;
            const auto portablePath=temp.filePath("portable.rdp");
            check(writeProject(portablePath,portable)&&w.openProject(portablePath,&error)&&offline()&&
                  canSettings->workspaceConfig()==requestedCan,
                  "valid non-default CAN/UART project opens without restoring runtime flags");
            settle();
            auto *selectedMode=canSettings?canSettings->findChild<QComboBox*>("canBusMode"):nullptr;
            auto *selectedTermination=canSettings?canSettings->findChild<QComboBox*>("canTermination0"):nullptr;
            check(selectedMode&&selectedMode->currentIndex()==0&&selectedTermination&&selectedTermination->currentIndex()==0,
                  "restored CAN remains Listen-only with unchanged physical termination");
            // Only an explicit local user selection is remembered for this
            // profile, never the imported project's runtime flags.
            if(selectedMode){
                selectedMode->setCurrentIndex(1);
                QMetaObject::invokeMethod(selectedMode,"activated",Qt::DirectConnection,Q_ARG(int,1));
                check(w.openProject(portablePath,&error)&&offline()&&selectedMode->currentIndex()==1&&
                      !canSettings->physicalTxReady(),"same saved profile restores local active draft without opening or authorizing");
                selectedMode->setCurrentIndex(0);
                QMetaObject::invokeMethod(selectedMode,"activated",Qt::DirectConnection,Q_ARG(int,0));
                QSettings().remove(QStringLiteral("devices/zlg200u/mode/%1/0").arg(can));
            }

            // Non-default control/draft state must remain live while a bad
            // project is refused. A rejected load must not emit reset, stop
            // or replace any widget; a subsequent explicit save is evidence.
            auto traceConfig=w.trace()->config();traceConfig["id"]="0x123";w.trace()->applyConfig(traceConfig);
            auto txConfig=w.txPanel()->config();
            txConfig["jobs"]=QJsonArray{QJsonObject{{"name","Offline retained draft"},{"channel","CAN1"},{"id","0x321"},
                {"fd",true},{"extended",false},{"brs",false},{"data","01 02"},{"periodic",false},{"interval",100},
                {"sequence",false},{"offset",0},{"dbcDraft",false},{"dbcRevision",""}}};
            w.txPanel()->applyConfig(txConfig);
            check(offline()&&w.txPanel()->config().value("jobs").toArray().size()==1,
                  "retain a non-default Trace filter and an unarmed offline TX draft");
            const auto statePath=temp.filePath("retained-workspace.rdp");
            check(w.saveProject(statePath,&error),"save current workspace before invalid project preflight");
            const auto before=QJsonDocument::fromJson(readBytes(statePath)).object();
            const auto beforeDevices=before.value("deviceSettings").toObject();
            check(beforeDevices.value(can).toObject()==requestedCan&&beforeDevices.value(serial).toObject()==requestedSerial&&
                  !before.value("physicalCanAutoConnect").toBool()&&!before.value("txAuthorizationPersisted").toBool(),
                  "native/dormant safe device formats round-trip exactly; no runtime keys saved");
            const auto originalRegistry=w.workspaceRegistry().toJson();
            const auto originalGeneration=canSettings?canSettings->sessionGeneration():0;
            const auto portableHash=QCryptographicHash::hash(readBytes(portablePath),QCryptographicHash::Sha256);
            const auto rootTitle=[&]{
                auto *explorer=w.findChild<QTreeWidget*>("projectTree");
                return explorer&&explorer->topLevelItemCount()?explorer->topLevelItem(0)->text(0):QString();
            };
            const QString originalTitle=rootTitle();
            const QPointer<QDockWidget> originalDock=w.findChild<QDockWidget*>("workspacePrimary_trace2");
            int resets=0,requests=0,stops=0;
            const auto resetProbe=QObject::connect(w.hub(),&rd::EventHub::reset,&w,[&]{++resets;});
            const auto txProbe=QObject::connect(w.hub(),&rd::EventHub::physicalCanTxRequested,&w,
                [&](quint64,const QString &,const rd::CanPacket &){++requests;});
            const auto stopProbe=QObject::connect(w.hub(),&rd::EventHub::physicalTxStopRequested,&w,[&]{++stops;});
            const auto rejectFormat=[&](const QString &id,const QJsonObject &value,const QString &file,const QString &kind){
                auto invalid=portable;auto formats=invalid.value("deviceSettings").toObject();
                formats[id]=value;invalid["deviceSettings"]=formats;
                // A different valid incoming device name would make
                // unintended partial application observable.
                auto incoming=invalid.value("deviceWorkspace").toObject();
                auto profiles=incoming.value("devices").toArray();
                for(int i=0;i<profiles.size();++i){
                    auto profile=profiles.at(i).toObject();
                    if(profile.value("id").toString()==id){
                        profile["label"]=QStringLiteral("Invalid incoming ")+kind;
                        profiles.replace(i,profile);break;
                    }
                }
                incoming["devices"]=profiles;invalid["deviceWorkspace"]=incoming;
                const auto invalidPath=temp.filePath(file+".rdp");
                const bool refused=writeProject(invalidPath,invalid)&&!w.openProject(invalidPath,&error);
                check(refused&&error.contains(QStringLiteral("Invalid incoming ")+kind)&&
                      error.contains(QStringLiteral("未改变当前工程"))&&error.contains(kind)&&
                      w.workspaceRegistry().toJson()==originalRegistry&&resets==0&&requests==0&&stops==0&&
                      originalDock&&originalDock.data()==w.findChild<QDockWidget*>("workspacePrimary_trace2")&&
                      rootTitle()==originalTitle&&canSettings&&canSettings->sessionGeneration()==originalGeneration&&
                      canSettings->workspaceConfig()==requestedCan&&offline(),
                      QStringLiteral("atomic inner-format rejection: ")+file);
            };
            auto wrongCan=requestedCan;auto wrongRows=wrongCan.value("channels").toArray();
            auto wrongChannel=wrongRows.at(1).toObject();wrongChannel["arbitrationBps"]=123456;
            wrongRows.replace(1,wrongChannel);wrongCan["channels"]=wrongRows;
            rejectFormat(can,wrongCan,"unsupported-can-bitrate","CAN");
            wrongChannel=requestedCan.value("channels").toArray().at(1).toObject();wrongChannel["index"]=0;
            wrongRows.replace(1,wrongChannel);wrongCan["channels"]=wrongRows;
            rejectFormat(can,wrongCan,"duplicate-can-index","CAN");
            wrongCan=requestedCan;wrongCan["channels"]=QJsonObject{};
            rejectFormat(can,wrongCan,"malformed-can-array","CAN");
            auto wrongSerial=requestedSerial;wrongSerial["baud"]=4000001;
            rejectFormat(serial,wrongSerial,"invalid-uart-baud","UART");
            wrongSerial=requestedSerial;wrongSerial["schema"]=1.5;
            rejectFormat(serial,wrongSerial,"fractional-uart-schema","UART");
            wrongSerial=requestedSerial;wrongSerial.remove("parity");
            rejectFormat(serial,wrongSerial,"missing-uart-parity","UART");
            QObject::disconnect(resetProbe);QObject::disconnect(txProbe);QObject::disconnect(stopProbe);
            check(w.saveProject(statePath,&error),"save again after refused project loads");
            const auto after=QJsonDocument::fromJson(readBytes(statePath)).object();
            bool unchanged=true;
            for(const QString &field:{QStringLiteral("deviceWorkspace"),QStringLiteral("deviceSettings"),
                    QStringLiteral("workspacePresentation"),QStringLiteral("managedViewSettings"),
                    QStringLiteral("trace"),QStringLiteral("tx"),QStringLiteral("terminals"),QStringLiteral("namedLayouts")})
                unchanged=unchanged&&before.contains(field)&&before.value(field)==after.value(field);
            check(unchanged&&resets==0&&requests==0&&stops==0&&offline()&&
                  QCryptographicHash::hash(readBytes(path),QCryptographicHash::Sha256)==initialHash&&
                  QCryptographicHash::hash(readBytes(portablePath),QCryptographicHash::Sha256)==portableHash,
                  "all controls, layout, bindings, draft and safe device formats survive; original project files untouched");
            auto bad=saved;auto reg=bad["deviceWorkspace"].toObject();auto nodes=reg["views"].toArray();
            for(const auto &node:nodes)if(node.toObject()["kind"].toString()=="tx"){
                auto duplicate=node.toObject();duplicate["id"]="anotherTx";nodes.append(duplicate);break;
            }
            reg["views"]=nodes;bad["deviceWorkspace"]=reg;
            const auto badPath=temp.filePath("invalid.rdp");QFile badFile(badPath);bool invalidWrote=badFile.open(QIODevice::WriteOnly);
            if(invalidWrote){badFile.write(QJsonDocument(bad).toJson());badFile.close();}
            check(invalidWrote&&!w.openProject(badPath,&error)&&w.workspaceRegistry().views().size()==6,"duplicate singleton project rejected without replacing active registry");
            check(w.removeWorkspaceView("consoleDock")&&w.addWorkspaceView(rd::ViewKind::Console,"consoleDock",{},nullptr,&error)&&w.workspaceRegistry().view("consoleDock")->binding.isEmpty(),"remove/re-add fixed console lifecycle does not retain binding");
            // A separate explicit synthetic fixture is written; the normal
            // workspace never activates its Mock producer.
            const auto replay=temp.filePath("isolated-fixture.jsonl");
            rd::EventHub fixture;
            bool fixtureOk=fixture.startRecording(replay,&error);
            if(fixtureOk){
                rd::RawEvent event;event.channel="CAN1";event.can.id=0x123;event.can.data=QByteArray::fromHex("0123");event.data=event.can.data;
                fixture.injectMock(event);settle(80);fixture.stopRecording();
            }
            const bool replayOpened=fixtureOk&&w.openReplayAt(replay,&error);check(replayOpened,"explicit normal-workspace replay opens a recorded synthetic fixture: "+error);
            check(w.bindWorkspaceView("trace","replay:CAN1",&error)&&w.workspaceRegistry().view("trace")->binding==can+"/can0"&&!w.hub()->txArmed(),"recorded-channel selection transient; persisted physical binding unchanged and TX locked");
            check(!w.bindWorkspaceView("tx","replay:CAN1",&error),"TX cannot bind a replay source");
            w.hub()->leaveReplay();settle();
            check(!w.hub()->replayMode()&&w.workspaceRegistry().view("trace")->binding==can+"/can0"&&!w.hub()->txArmed()&&!w.hub()->isMockRunning(),"return from replay keeps physical configuration offline and locked");

            // Legacy v4 migration: view settings exist, but old synthetic aliases are never interpreted as physical.
            QJsonObject legacy{{"version",4},{"primaryView","trace"}};
            const auto legacyPath=temp.filePath("legacy.rdp");QFile old(legacyPath);
            bool wrote=old.open(QIODevice::WriteOnly);if(wrote){old.write(QJsonDocument(legacy).toJson());old.close();}
            error.clear();const bool legacyOpened=wrote&&w.openProject(legacyPath,&error);check(legacyOpened,"legacy project opens through explicit migration: "+error);
            bool allUnbound=true;for(const auto &v:w.workspaceRegistry().views())allUnbound&=v.binding.isEmpty();
            check(w.workspaceRegistry().devices().isEmpty()&&allUnbound&&!w.hub()->isMockRunning()&&!w.hub()->txArmed(),"legacy aliases do not manufacture physical sources or arm TX");
            rd::MainWindow demo(nullptr,true);demo.resize(1366,768);demo.show();settle();
            check(!demo.deviceWorkspaceMode()&&demo.hub()->mockAllowed()&&!w.hub()->mockAllowed()&&w.workspaceRegistry().devices().isEmpty(),"explicit separate synthetic acceptance remains independent");
            if(!shots.isEmpty())check(demo.grab().save(QDir(shots).filePath("05-isolated-acceptance.png")),"capture isolated acceptance");
            demo.close();qInfo().noquote()<<"DEVICE WORKSPACE checks"<<checks<<(ok?"ALL PASS":"FAILED");app.exit(ok?0:1);
        });
        return app.exec();
    }
    if (parser.isSet(replayFileSmoke)) {
        const auto path = parser.value(replayFileSmoke);
        const auto shots = parser.value(captures);
        QTimer::singleShot(200, &w, [&w, &app, path, shots] {
            bool ok = true;
            const auto check = [&](bool result, const QString &label) {
                qInfo().noquote() << (result ? "PASS" : "FAIL") << label;
                ok &= result;
            };
            auto wait = [](int ms) {
                QEventLoop loop;
                QTimer::singleShot(ms, &loop, &QEventLoop::quit);
                loop.exec();
            };
            auto *h = w.hub();
            h->stopMock();
            QString error;
            bool cancelClicked = false;
            if (QFileInfo(path).size() > 64LL * 1024 * 1024) {
                QTimer::singleShot(35, &w, [&] {
                    auto *button = w.findChild<QPushButton *>("cancelIndexedReplay");
                    if (button && button->isVisible()) {
                        cancelClicked = true;
                        button->click();
                    }
                });
                check(!w.openReplayAt(path, &error) && cancelClicked && !h->replayMode() && !h->txArmed(),
                      "Actual native large-file progress Cancel leaves no partial replay or TX authorization");
            }
            error.clear();
            QElapsedTimer elapsed;
            elapsed.start();
            const bool loaded = w.openReplayAt(path, &error);
            const quint64 count = h->totalCount();
            check(loaded && h->replayMode() && h->replayDurationNs() > 0 && !h->txArmed(),
                  "Actual native strict background indexed open: " + error);
            qInfo() << "Long native file" << QFileInfo(path).size() << "bytes" << count << "events"
                    << "open ms" << elapsed.elapsed();
            if (loaded) {
                if (!shots.isEmpty()) {
                    QDir().mkpath(shots);
                    check(w.grab().save(QDir(shots).filePath("CanDesk_V080_Long_Replay_End.png")),
                          "Actual final native long replay EOF screenshot");
                }
                auto *scrub = w.findChild<QSlider *>("replayPosition");
                if (scrub) {
                    elapsed.restart();
                    scrub->setValue(1200);
                    scrub->setValue(8200);
                    scrub->setValue(5000);
                    while (elapsed.elapsed() < 10000 &&
                           qAbs(h->replayPositionNs() - h->replayDurationNs() / 2) > h->replayDurationNs() / 100)
                        wait(30);
                    check(qAbs(h->replayPositionNs() - h->replayDurationNs() / 2) <= h->replayDurationNs() / 100 &&
                              h->totalCount() < count && !h->txArmed(), "Actual rapid seek latest request wins");
                    qInfo() << "Native rapid seek ms" << elapsed.elapsed() << "midpoint events" << h->totalCount();
                    if (!shots.isEmpty())
                        check(w.grab().save(QDir(shots).filePath("CanDesk_V080_Long_Replay_Midpoint.png")),
                              "Actual final native long replay midpoint screenshot");
                } else
                    check(false, "Native replay slider exists");
                h->leaveReplay();
            }
            qInfo().noquote() << (ok ? "CANDESK LONG NATIVE REPLAY PASS" : "CANDESK LONG NATIVE REPLAY FAIL");
            w.close();
            app.exit(ok ? 0 : 1);
        });
        return app.exec();
    }
    if (parser.isSet(canDeviceSmoke)) {
        const QString sdk = parser.value(sdkProbeFile);
        const QString shots = parser.value(captures);
        QTimer::singleShot(210, &w, [&w, &app, sdk, shots] {
            bool ok = true;
            auto check = [&](bool v, const QString &label) {
                qInfo().noquote() << (v ? "PASS" : "FAIL") << label;
                ok &= v;
            };
            auto wait = [](int ms) {
                QEventLoop loop;
                QTimer::singleShot(ms, &loop, &QEventLoop::quit);
                loop.exec();
            };
            auto *launcher = w.findChild<QAction *>("canDeviceLauncher");
            check(launcher != nullptr, "Actual Device menu opens ZLG CAN RX workspace");
            if (launcher)
                launcher->trigger();
            wait(70);
            auto *dock = w.findChild<QDockWidget *>("canDeviceDock");
            auto *panel = w.findChild<rd::drivers::CanDevicePanel *>();
            auto *start = panel ? panel->findChild<QPushButton *>("canStart") : nullptr;
            check(dock && dock->isVisible() && panel && start &&
                  panel->findChild<QCheckBox *>("canChannel0Enabled") && !panel->findChild<QWidget *>("canSdkPath"),
                  "Device panel exposes interface controls without a library picker");
            check(w.hub()->isMockRunning() && !w.hub()->externalCanActive() && start && !start->isEnabled(),
                  "No implicit physical open and Mock blocks real connection");
            auto *measurement = w.findChild<QAction *>("measurementToggle");
            if (measurement)
                measurement->trigger();
            wait(50);
            check(!w.hub()->isMockRunning() && !w.hub()->txArmed() && !w.hub()->externalCanActive(),
                  "Explicit Stop Mock, no hardware active or TX authorization");
            QTemporaryDir temp;
            const QString invalid = temp.filePath("zlgcan.dll");
            QFile bad(invalid);
            bool badMade = bad.open(QIODevice::WriteOnly) &&
                           bad.write("SYNTHETIC NON-DLL TEST") == QByteArray("SYNTHETIC NON-DLL TEST").size();
            bad.close();
            QString probeDetail, probeError;
            check(badMade && !rd::drivers::inspectZlgDeployment(invalid, &probeDetail, &probeError) &&
                  !probeError.isEmpty() && !w.hub()->externalCanActive(),
                  "Invalid deployment rejected without device access");
            if (!sdk.isEmpty()) {
                QString detail, why;
                bool valid = rd::drivers::inspectZlgSdk(sdk, &detail, &why);
                check(valid && !w.hub()->externalCanActive() && !panel->isBusy() && !w.hub()->txArmed(),
                      "Actual explicit official SDK file-only probe passes, never loads a DLL: " +
                          (valid ? detail : why));
                if (!rd::drivers::zlgBackendBuilt())
                    check(start && !start->isEnabled(),
                          "Unavailable platform remains disabled after valid official SDK probe");
            }
            check(!panel->isReceiving() && !w.hub()->externalCanActive() && !w.hub()->txArmed(),
                  "No device or DLL execution in GUI smoke");
            auto *mode = panel->findChild<QComboBox *>("canBusMode");
            auto *arm = panel->findChild<QPushButton *>("canPhysicalArm");
            check(mode && mode->currentIndex() == 0 && !arm && !panel->physicalTxReady(),
                  "Actual device panel defaults to listen-only, no CAN TX switch or offline send path");
            if (!shots.isEmpty()) {
                QDir().mkpath(shots);
                wait(80);
                check(w.grab().save(QDir(shots).filePath("CanDesk_V080_ZLG_Device_RX.png")),
                      "Actual native ZLG read-only configuration screenshot");
                if (auto *secondary = panel->findChild<QCheckBox *>("canChannel1Enabled"))
                    secondary->setChecked(
                        true); // display the explicit dual-channel draft; never click connect
                if (auto *scroll = panel->findChild<QScrollArea *>()) {
                    if (auto *ch0 = panel->findChild<QCheckBox *>("canChannel0Enabled")) {
                        const int y = ch0->mapTo(scroll->widget(), QPoint(0, 0)).y();
                        scroll->verticalScrollBar()->setValue(qMax(0, y - 42));
                    }
                }
                wait(80);
                check(w.grab().save(QDir(shots).filePath("CanDesk_V080_ZLG_Channels.png")),
                      "Actual dual-channel configuration screenshot; no connection");
                if (mode) {
                    mode->setCurrentIndex(1); // draft only; no physical open or authorization
                    if (auto *scroll = panel->findChild<QScrollArea *>()) {
                        const int y = mode->mapTo(scroll->widget(), QPoint(0, 0)).y();
                        scroll->verticalScrollBar()->setValue(qMax(0, y - 70));
                    }
                    wait(70);
                    check(!w.hub()->externalCanActive() && !w.hub()->txArmed() && !panel->physicalTxReady(),
                          "Active-bench draft is not device connection or transmit permission");
                    check(w.grab().save(QDir(shots).filePath("CanDesk_V080_ZLG_Active_Draft.png")),
                          "Actual active-mode draft screenshot, no physical connection");
                    mode->setCurrentIndex(0);
                }
                if (auto *serial = w.findChild<QDockWidget *>("serialRxDock")) {
                    serial->show();
                    serial->raise();
                    wait(80);
                    check(w.grab().save(QDir(shots).filePath("CanDesk_V080_Serial_Disconnected.png")),
                          "Actual serial configuration screenshot, no physical port");
                }
                qInfo() << "Viewport actual" << w.size() << "font" << qApp->font().pointSize();
            }
            qInfo().noquote() << (ok ? "CANDESK ZLG DEVICE UI PASS" : "CANDESK ZLG DEVICE UI FAIL");
            w.close();
            app.exit(ok ? 0 : 1);
        });
        return app.exec();
    }
    if (parser.isSet(settingsSmoke)) {
        const auto shots = parser.value(captures);
        QTimer::singleShot(220, &w, [&w, &app, shots] {
            bool ok = true;
            auto check = [&](bool v, const QString &label) {
                qInfo().noquote() << (v ? "PASS" : "FAIL") << label;
                ok &= v;
            };
            auto wait = [](int ms) {
                QEventLoop loop;
                QTimer::singleShot(ms, &loop, &QEventLoop::quit);
                loop.exec();
            };
            auto *rail = w.findChild<QToolBar *>("activityRail");
            auto *ex = w.findChild<QAction *>("activityExplorer");
            auto *ins = w.findChild<QAction *>("activityInspector");
            auto *project = w.findChild<QDockWidget *>("projectDock");
            auto *prop = w.findChild<QDockWidget *>("propertyDock");
            auto *tabs = w.findChild<QTabWidget *>("primaryTabs");
            check(rail && rail->isVisible() && rail->width() < 52 && rail->width() >= 38 &&
                      w.toolBarArea(rail) == Qt::LeftToolBarArea,
                  "Visible fixed narrow native activity rail");
            check(ex && project && ins && prop && tabs && ex->shortcut() == QKeySequence("Ctrl+B") &&
                      ins->shortcut() == QKeySequence("Ctrl+Shift+I"),
                  "Sidebar toggle actions have keyboard access");
            const bool before = project && project->isVisible();
            if (ex)
                ex->trigger();
            wait(50);
            check(project && project->isVisible() != before, "Explorer collapse/restore via actual Action");
            if (ex)
                ex->trigger();
            wait(50);
            check(project && project->isVisible() == before, "Explorer visibility returns to original");
            const QStringList keys{"trace", "tx", "scope", "dbc", "stats", "sessions"};
            for (int i = 0; i < keys.size(); ++i) {
                auto *a = w.findChild<QAction *>("activityView_" + keys.at(i));
                if (a)
                    a->trigger();
                wait(30);
                check(a && a->isChecked() && tabs && tabs->currentIndex() == i &&
                          a->shortcut() == QKeySequence(QString("Alt+%1").arg(i + 1)),
                      "Native activity navigation " + keys.at(i));
            }
            w.showTrace();
            wait(40);
            if (ins && !ins->isChecked())
                ins->trigger();
            if (ins)
                ins->trigger();
            wait(50);
            check(ins && !ins->isChecked() && prop && !prop->isVisible(),
                  "Collapse entire Inspector sidebar");
            w.showScope();
            wait(40);
            check(ins && !ins->isChecked(), "Focused view honors explicitly collapsed Inspector");
            if (ins)
                ins->trigger();
            wait(40);
            check(ins && ins->isChecked(), "Restore Inspector group from activity rail");
            w.showTrace();
            auto *themeAction = w.findChild<QAction *>("activityTheme");
            const auto initial = rd::theme::currentAppearance();
            const auto sourceBefore = w.hub()->replayMode();
            if (themeAction)
                themeAction->trigger();
            wait(80);
            check(themeAction && rd::theme::currentAppearance() != initial && !w.hub()->txArmed() &&
                      w.hub()->replayMode() == sourceBefore,
                  "Actual theme action changes active Qt palette without TX authorization");
            if (themeAction)
                themeAction->trigger();
            wait(70);
            check(rd::theme::currentAppearance() == initial, "Theme reverts live without project reload");
            if (!shots.isEmpty())
                QDir().mkpath(shots);
            auto *settings = w.findChild<QAction *>("activitySettings");
            bool modalSeen = false;
            QTimer::singleShot(120, &w, [&] {
                for (auto *top : QApplication::topLevelWidgets()) {
                    auto *dialog = qobject_cast<QDialog *>(top);
                    if (!dialog || dialog->objectName() != "workbenchSettingsDialog" || !dialog->isVisible())
                        continue;
                    modalSeen = true;
                    auto *mode = dialog->findChild<QComboBox *>("appearanceChoice");
                    auto *density = dialog->findChild<QComboBox *>("fontDensityChoice");
                    auto *apply = dialog->findChild<QPushButton *>("applyWorkbenchSettings");
                    check(mode && density && apply,
                          "Actual settings dialog provides appearance, font and apply");
                    if (!shots.isEmpty())
                        check(dialog->grab().save(QDir(shots).filePath("CanDesk_V080_Settings.png")),
                              "Native settings screenshot");
                    if (mode)
                        mode->setCurrentIndex(
                            mode->findData(initial == rd::theme::Appearance::Dark ? "light" : "dark"));
                    if (density)
                        density->setCurrentIndex(density->findData(10));
                    if (apply)
                        apply->click();
                    else
                        dialog->reject();
                    return;
                }
            });
            if (settings)
                settings->trigger();
            wait(70);
            check(settings && modalSeen && rd::theme::currentAppearance() != initial &&
                      qApp->font().pointSize() == 10 && !w.hub()->txArmed(),
                  "Actual preference Apply changes theme/font but no TX authorization");
            if (!shots.isEmpty())
                check(w.grab().save(QDir(shots).filePath("CanDesk_V080_Settings_Applied.png")),
                      "Applied native window screenshot");
            if (themeAction)
                themeAction->trigger();
            wait(60);
            check(qApp->font().pointSize() == 10 && !w.hub()->txArmed(),
                  "Theme toggle preserves configured font size and TX lock");

            auto *font10 = w.findChild<QAction *>("workbenchFont10");
            auto *font11 = w.findChild<QAction *>("workbenchFont11");
            check(font10 && font10->isChecked() && font11 && !font11->isChecked(),
                  "Preferences Apply also updates the View density menu");
            if (font11) font11->trigger();
            wait(40);
            auto *inspector = w.findChild<QTextBrowser *>("eventInspector");
            check(font11 && font11->isChecked() && font10 && !font10->isChecked() && inspector &&
                      inspector->document()->defaultFont().pointSize()==11 && qApp->font().pointSize()==11 && !w.hub()->txArmed(),
                  "View menu immediately updates the inspector and keeps TX locked");
            qInfo().noquote() << (ok ? "CANDESK SETTINGS PASS" : "CANDESK SETTINGS FAIL");
            w.close();
            app.exit(ok ? 0 : 1);
        });
        return app.exec();
    }
    if (parser.isSet(bookmarkSmoke)) {
        QTimer::singleShot(200, &w, [&w, &app] {
            bool ok = true;
            auto check = [&](bool v, const QString &label) {
                qInfo().noquote() << (v ? "PASS" : "FAIL") << label;
                ok &= v;
            };
            auto wait = [](int ms) {
                QEventLoop loop;
                QTimer::singleShot(ms, &loop, &QEventLoop::quit);
                loop.exec();
            };
            auto *h = w.hub();
            QTemporaryDir dir;
            QString why;
            const QString file = dir.filePath("early-bookmark-synthetic.jsonl");
            check(dir.isValid() && w.startRecordingAt(file, &why), "Start isolated synthetic raw capture");
            if (!h->recording()) {
                app.exit(1);
                return;
            }
            rd::RawEvent e;
            e.channel = "CAN0";
            e.can.id = 0x321;
            e.can.fd = true;
            e.can.brs = true;
            e.can.data = QByteArray::fromHex("320103E80000000000000000");
            e.data = e.can.data;
            e.note = "SYNTHETIC EARLY BOOKMARK";
            h->injectMock(e);
            wait(50);
            const auto early = h->snapshot().first();
            QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection, Q_ARG(quint64, early.seq));
            w.mark();
            e.channel = "CAN1";
            e.can.data = QByteArray::fromHex("640212340000000000000000");
            e.data = e.can.data;
            e.note = "SYNTHETIC LATER ID MATCH";
            QElapsedTimer run;
            run.start();
            int injected = 0;
            constexpr qint64 bookmarkCaptureDeadlineMs = 15000;
            for (; injected < 26020 && run.elapsed() < bookmarkCaptureDeadlineMs && h->recording();
                 ++injected) {
                h->injectMock(e);
                if (injected % 256 == 255) {
                    wait(3);
                    // This smoke verifies the exact retained file and early
                    // bookmark identity, not overload behavior. Respect the
                    // finite recorder queue even under concurrent test load.
                    while (h->health().recordDepth > 4096 && run.elapsed() < bookmarkCaptureDeadlineMs &&
                           h->recording())
                        wait(10);
                }
            }
            check(injected == 26020, "Synthetic bookmark producer completed within 15s capture deadline");
            wait(150);
            w.stopRecording();
            const auto capturedHealth = h->health();
            const auto retained = h->snapshot().size();
            qInfo().noquote() << "BOOKMARK capture counts injected/accepted/recorded/record-dropped/retained/"
                                 "history-evicted"
                              << injected + 1 << h->totalCount() << capturedHealth.recorded
                              << capturedHealth.recordDropped << retained << capturedHealth.historyEvicted;
            check(h->totalCount() == 26021 && capturedHealth.recorded == 26021 &&
                      capturedHealth.recordDropped == 0 && retained == 25000 &&
                      capturedHealth.historyEvicted >= 1021,
                  "26021 retained in raw file; first bookmark aged out of 25000-event rolling memory");
            auto activateBookmark = [&] {
                auto *tree = w.findChild<QTreeWidget *>("projectTree");
                for (QTreeWidgetItemIterator it(tree); *it; ++it)
                    if ((*it)->data(0, Qt::UserRole).toString() == "mark:" + QString::number(early.seq)) {
                        QMetaObject::invokeMethod(tree, "itemClicked", Qt::DirectConnection,
                                                  Q_ARG(QTreeWidgetItem *, *it), Q_ARG(int, 0));
                        return true;
                    }
                return false;
            };
            check(activateBookmark(), "Actual tree bookmark activation in rolling scene");
            auto *inspector = w.findChild<QTextBrowser *>("eventInspector");
            check(w.selectedSeq() == early.seq && inspector &&
                      inspector->toPlainText().contains(QStringLiteral("不在当前历史")) &&
                      !inspector->toPlainText().contains(QStringLiteral("64021234")),
                  "Aged-out bookmark explicitly displays missing identity; no same-ID substitution");
            check(w.openReplayAt(file, &why) && h->replayMode() && h->totalCount() == 26021,
                  "Strict replay opens complete retained file");
            QElapsedTimer seek;
            seek.start();
            check(activateBookmark(), "Actual tree bookmark activation on strict replay");
            const auto delay = seek.elapsed();
            const auto snap = h->snapshot();
            check(std::any_of(snap.cbegin(), snap.cend(),
                              [&](const rd::RawEvent &x) {
                                  return x.seq == early.seq && x.monoNs == early.monoNs &&
                                         x.channel == early.channel && x.can.id == early.can.id &&
                                         x.can.data == early.can.data;
                              }) &&
                      w.selectedSeq() == early.seq && inspector &&
                      inspector->toPlainText().contains("32 01 03 E8") && !h->txArmed(),
                  "Exact early raw ID/channel/payload/time recovered after strict replay seek");
            qInfo().noquote() << "BOOKMARK capture ms" << run.elapsed() << "exact tree lookup/seek ms"
                              << delay << "escaped history " << 1021;
            qInfo().noquote() << (ok ? "CANDESK BOOKMARK PASS" : "CANDESK BOOKMARK FAIL");
            w.close();
            app.exit(ok ? 0 : 1);
        });
        return app.exec();
    }
    if (guided) {
        const bool verify = parser.isSet(acceptanceSmoke);
        const auto shots = parser.value(acceptanceScreens);
        QTimer::singleShot(160, &w, [&w, &app, acceptanceBase, verify, shots] {
            bool passed = true;
            auto check = [&](bool ok, const QString &label) {
                qInfo().noquote() << (ok ? "PASS" : "FAIL") << label;
                passed &= ok;
            };
            auto wait = [](int ms) {
                QEventLoop loop;
                QTimer::singleShot(ms, &loop, &QEventLoop::quit);
                loop.exec();
            };
            QString why;
            if (!w.startAcceptanceStory(acceptanceBase, &why)) {
                qCritical().noquote() << "ACCEPTANCE START FAILED" << why;
                if (verify)
                    app.exit(1);
                else
                    QMessageBox::warning(&w, QStringLiteral("验收启动失败"), why);
                return;
            }
            if (!verify)
                return;
            QElapsedTimer timer;
            timer.start();
            while (w.acceptanceRunning() && timer.elapsed() < 12000)
                wait(25);
            check(!w.acceptanceRunning() && w.acceptancePassed(),
                  "Actual isolated native story records and independently verifies all RX events");
            if (!w.acceptancePassed()) {
                qInfo() << "CANDESK ACCEPTANCE FAIL";
                app.exit(1);
                return;
            }
            auto *h = w.hub();
            auto *startEvidence = w.findChild<QLabel *>("storyDetail_start");
            check(startEvidence && startEvidence->text().contains("CAN1"),
                  "Independent Trace CAN1 filter actually active during recording; all CAN0/CAN1/UART raw "
                  "events retained");
            const auto r = w.acceptanceResult();
            check(r.valid && r.matched == 18 && r.can0Seq != r.can1Seq && r.warnFinalSeq != r.can0Seq,
                  "18 exact events, same ID independent channels, WARN identity distinct");
            auto rawFile = w.acceptanceRecordPath(), projectFile = w.acceptanceProjectPath();
            auto hash = [](const QString &path) {
                QFile f(path);
                if (!f.open(QIODevice::ReadOnly))
                    return QByteArray();
                return QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256);
            };
            const auto originalHash = hash(rawFile);
            check(QFileInfo(rawFile).size() > 0 && QFileInfo(projectFile).size() > 0 &&
                      !originalHash.isEmpty(),
                  "Independent local recording/project created and original recording hash available");
            check(h->snapshot().size() == 18 && !h->recording() && !h->txArmed() && !h->isMockRunning() &&
                      h->health().txDepth == 0,
                  "Fixture ends idle, zero TX, original capture complete");
            qInfo().noquote() << "ACCEPTANCE actual host WARN to CAN0 delta ms ="
                              << QString::number(double(r.warnToCan0Ns) / 1e6, 'f', 3)
                              << "; target window observed =" << r.near100to200ms;
            if (!shots.isEmpty())
                QDir().mkpath(shots);
            auto capture = [&](const QString &name) {
                if (shots.isEmpty())
                    return;
                wait(100);
                const auto pix = w.grab();
                check(!pix.isNull() && pix.save(QDir(shots).filePath("CanDesk_V080_" + name + ".png")),
                      QStringLiteral("Actual native screenshot: ") + name);
            };
            auto action = [&](const QString &key) {
                auto *button = w.findChild<QPushButton *>("storyAction_" + key);
                check(button && button->isEnabled(), QStringLiteral("Guide action enabled: ") + key);
                if (!button || !button->isEnabled())
                    return false;
                button->click();
                wait(80);
                auto *badge = w.findChild<QLabel *>("storyBadge_" + key);
                const bool success = badge && badge->property("storyState").toString() == "pass";
                auto *detail = w.findChild<QLabel *>("storyDetail_" + key);
                check(success, QStringLiteral("Actual guide action Pass: ") + key +
                                   (detail ? QStringLiteral(" · ") + detail->text() : QString()));
                return success;
            };
            capture("Story_Overview");
            action("uart");
            check(w.selectedSeq() == r.warnFinalSeq,
                  "UART selected exact raw WARN final fragment; not CAN event");
            const auto nearby = w.nearbyCanSequences(r.warnFinalSeq);
            check(nearby.contains(r.can0Seq) && nearby.contains(r.can1Seq),
                  "Explicit host-time CAN candidate list contains independent exact channels");
            capture("Story_UART_WARN");
            // Intentionally restrict display to the other channel; explicit story
            // reveal must adjust display only, not touch raw capture.
            w.trace()->focusFilter("CAN1", 0x321, false, true, false);
            const quint64 acceptedBefore = h->totalCount();
            action("can0");
            check(w.selectedSeq() == r.can0Seq && w.trace()->config()["channel"].toString() == "CAN0",
                  "CAN0 reveal changes only incompatible Trace display filter and selects exact event");
            check(h->totalCount() == acceptedBefore && hash(rawFile) == originalHash,
                  "Display reveal never changes raw recording or event count");
            capture("Story_Nearby_CAN");
            action("can1");
            check(w.selectedSeq() == r.can1Seq && w.trace()->config()["channel"].toString() == "CAN1",
                  "Same ID on CAN1 remains distinct from CAN0");
            action("log");
            auto *log = w.findChild<rd::TerminalPanel *>("logDockPanel");
            rd::TerminalLine logLine;
            check(log && log->currentLine(&logLine) && logLine.complete && !logLine.uncertain &&
                      logLine.lastSeq == r.logFinalSeq,
                  "Independent CAN Log assembled exact recorded source fragments");
            action("console");
            auto *console = w.findChild<rd::TerminalPanel *>("consoleDockPanel");
            rd::TerminalLine consoleLine;
            check(console && console->currentLine(&consoleLine) && consoleLine.complete &&
                      !consoleLine.uncertain && consoleLine.lastSeq == r.consoleFinalSeq,
                  "Independent CAN Console assembled exact recorded source fragments");
            action("scope");
            auto *scope = w.findChild<rd::SignalScope *>();
            check(scope && scope->isVisible() && scope->seriesCount() == 2 &&
                      scope->retainedSampleCount() >= 8 && w.selectedSeq() == r.can0Seq,
                  "Two engineering tracks contain actual observed samples and exact CAN0 selected event");
            capture("Story_Scope");
            action("dbc");
            auto *preview = w.findChild<QLabel *>("txHexPreview");
            auto *channel = w.findChild<QComboBox *>("txChannel");
            check(preview && preview->text().contains("32 01 03 E8 00 00 00 00 00 00 00 00") && channel &&
                      channel->currentText() == "CAN1" && !h->txArmed() && h->health().txDepth == 0,
                  "Actual DBC editor fixture verifies CAN1 12B/DLC9 golden HEX, no hidden TX");
            capture("Story_DBC_Draft");
            action("bookmark");
            check(w.selectedSeq() == r.warnFinalSeq,
                  "Saved accurate UART bookmark navigates same original event");
            const auto viewportBefore = w.size();
            action("reopen");
            check(w.size() == viewportBefore, "Reopen preserves current viewport/monitor; no forced shrink");
            check(h->replayMode() && h->snapshot().size() == 18 &&
                      w.namedWorkspaces().contains(QStringLiteral("五分钟合成验收")) &&
                      w.selectedSeq() == r.warnFinalSeq && hash(rawFile) == originalHash,
                  "Real project/strict replay reopen retains exact original recording, named layout, UART "
                  "bookmark");
            capture("Story_Replay");
            // Replay gate is real, not a visual-only indicator.
            rd::CanPacket p;
            p.id = 0x321;
            p.data = QByteArray::fromHex("320103E80000000000000000");
            h->setTxArmed(true);
            check(!h->txArmed() && !h->enqueueCan("CAN1", p), "Replay cannot arm or enqueue simulated TX");
            action("stop");
            wait(180);
            check(!h->txArmed() && !h->isMockRunning() && !h->recording() && !h->replayPlaying() &&
                      h->health().txDepth == 0 && hash(rawFile) == originalHash,
                  "Final locked idle state, no queued TX and byte-identical recording");
            // Second isolated run is stopped during asynchronous injection. Verify that
            // all later callbacks are cancelled and partial capture cannot claim success.
            QTemporaryDir cancelParent;
            rd::MainWindow cancelled(nullptr, true);
            cancelled.resize(w.size());
            cancelled.show();
            QString cancelWhy;
            check(cancelParent.isValid() && cancelled.startAcceptanceStory(cancelParent.path(), &cancelWhy),
                  "Second isolated acceptance run starts for mid-run cancellation");
            wait(60);
            auto *stopEarly = cancelled.findChild<QPushButton *>("storyAction_stop");
            check(stopEarly && stopEarly->isEnabled(), "Mid-run stop button is available");
            if (stopEarly && stopEarly->isEnabled())
                stopEarly->click();
            const auto cancelledCount = cancelled.hub()->totalCount();
            wait(1400);
            rd::EventHub partialReplay;
            check(cancelledCount < 18 && cancelled.hub()->totalCount() == cancelledCount &&
                      !cancelled.acceptanceRunning() && !cancelled.acceptancePassed() &&
                      !cancelled.hub()->recording() && !cancelled.hub()->txArmed() &&
                      !cancelled.hub()->isMockRunning() && cancelled.hub()->health().txDepth == 0 &&
                      !QFile::exists(cancelled.acceptanceProjectPath()) &&
                      partialReplay.loadReplay(cancelled.acceptanceRecordPath(), &cancelWhy) &&
                      partialReplay.snapshot().size() == int(cancelledCount),
                  "Mid-run cancellation prevents later injection/TX and preserves only truthful partial raw "
                  "recording");
            cancelled.close();
            qInfo().noquote() << "ACCEPTANCE evidence folder" << w.acceptanceFolder();
            qInfo().noquote() << (passed ? "CANDESK ACCEPTANCE PASS" : "CANDESK ACCEPTANCE FAIL");
            w.close();
            app.exit(passed ? 0 : 1);
        });
        return app.exec();
    }
    if (parser.isSet(smoke) || parser.isSet(captures)) {
        const auto target = parser.value(captures);
        QTimer::singleShot(
            target.isEmpty() ? 650 : 4800, &w, [&w, &app, target, doSmoke = parser.isSet(smoke)] {
                bool ok = true;
                auto check = [&ok](bool v, const QString &name) {
                    qInfo().noquote() << (v ? "PASS" : "FAIL") << name;
                    ok &= v;
                };
                auto *h = w.hub();
                auto wait = [](int ms) {
                    QEventLoop loop;
                    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
                    loop.exec();
                };
                check(w.isVisible() && w.findChild<QTabWidget *>("primaryTabs"),
                      "Native window and tabs visible");
                check(h->snapshot().size() > 0, "Mock seed events arrived");
                check(w.findChild<QTableView *>() != nullptr, "Trace uses native model-view QTableView");
                check(w.findChildren<QDockWidget *>().size() >= 7, "Independent native dock widgets");
                if (doSmoke) {
                    auto *timelineAction = w.findChild<QAction *>("toggleTimeline");
                    auto *timelineWidget = w.findChild<QWidget *>("unifiedTimeline");
                    if (timelineAction && timelineWidget) {
                        timelineAction->setChecked(false);
                        check(timelineWidget->isHidden(),
                              "Compact timeline can collapse for more Trace rows");
                        timelineAction->setChecked(true);
                        check(timelineWidget->isVisible(), "Timeline can restore without data reset");
                    } else
                        check(false, "Timeline toggle controls");
                }
                if (doSmoke) {
                    auto *treeSearch = w.findChild<QLineEdit *>("projectSearch");
                    auto *tree = w.findChild<QTreeWidget *>("projectTree");
                    if (treeSearch && tree) {
                        treeSearch->setText("CAN0");
                        bool can0Visible = false, can1Hidden = false;
                        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
                            const auto key = (*it)->data(0, Qt::UserRole).toString();
                            if (key == "can0")
                                can0Visible = !(*it)->isHidden();
                            if (key == "can1")
                                can1Hidden = (*it)->isHidden();
                        }
                        check(can0Visible && can1Hidden,
                              "Explorer search hides unrelated navigation nodes only");
                        treeSearch->clear();
                    } else
                        check(false, "Explorer search controls");
                    w.showStats();
                    wait(300);
                    auto *stats = w.findChild<QTableWidget *>("channelStatsTable");
                    auto *hot = w.findChild<QTableWidget *>("channelStatsTalkers");
                    check(stats && stats->isVisible() && stats->rowCount() >= 2,
                          "Native measurement stats shows independent mock channels");
                    const auto before = w.trace()->config();
                    if (hot && hot->rowCount() > 0 && hot->item(0, 0)) {
                        const auto ch = hot->item(0, 0)->data(Qt::UserRole).toString();
                        QMetaObject::invokeMethod(hot, "cellDoubleClicked", Qt::DirectConnection,
                                                  Q_ARG(int, 0), Q_ARG(int, 0));
                        check(w.trace()->isVisible() && w.trace()->config()["channel"].toString() == ch &&
                                  !w.trace()->config()["id"].toString().isEmpty() && !h->txArmed(),
                              "Stats double-click opens exact CAN ID/channel Trace filter, no sending");
                    } else
                        check(false, "Stats top talker drill-down");
                    w.trace()->applyConfig(before);
                    w.showStats();
                    check(w.saveNamedWorkspace("Bench measurement") &&
                              !w.saveNamedWorkspace("Bench measurement") &&
                              w.namedWorkspaces().contains("Bench measurement"),
                          "Named workspace saves bounded view/layout and prevents accidental overwrite");
                    w.showTrace();
                    check(w.applyNamedWorkspace("Bench measurement") && stats && stats->isVisible() &&
                              !h->txArmed(),
                          "Named workspace restores the primary view without authorization");
                    w.showTrace();
                }
                check(w.findChild<QDockWidget *>("healthDock") && w.findChild<QDockWidget *>("watchDock"),
                      "Health and DBC Signal Watch docks built");
#ifdef RADARDESK_HAVE_SERIALPORT
                check(w.findChild<QWidget *>("realSerialReceiver") != nullptr,
                      "Optional explicit RX/TX serial panel available (not opened)");
#endif
                const auto *preview = w.findChild<QLabel *>("txHexPreview");
                check(preview && preview->text().contains("32 01 03 E8"),
                      "Native DBC physical-value preview");
                auto *mode = w.findChild<QComboBox *>("txMode");
                auto *raw = w.findChild<QLineEdit *>("txRawHex");
                auto *rawId = w.findChild<QLineEdit *>("txId");
                auto *rawIdFormat = w.findChild<QComboBox *>("txIdFormat");
                auto *rawFrame = w.findChild<QComboBox *>("txFrameFormat");
                auto *save = w.findChild<QPushButton *>("txAddJob");
                if (doSmoke)
                    check(mode && raw && rawId && rawIdFormat && rawFrame && save,
                          "Native RAW editor identity and format controls exist");
                if (doSmoke && mode && raw && rawId && rawIdFormat && rawFrame && save) {
                    mode->setCurrentIndex(1);
                    check(rawId->text().isEmpty() && !save->isEnabled(),
                          "Native RAW source does not inherit DBC identity");
                    rawIdFormat->setCurrentIndex(0);
                    rawFrame->setCurrentText(QStringLiteral("CAN FD"));
                    check(rawFrame->currentIndex() == 0 && rawIdFormat->currentIndex() == 0,
                          "Native input explicitly selects a standard CAN FD frame");
                    rawId->setText("0x456");
                    raw->setText("00 01 02 03 04 05 06 07 08");
                    check(!save->isEnabled(), "Native invalid FD length rejected");
                    raw->setText("01 02 03 04");
                    check(save->isEnabled(), "Native valid raw frame accepted");
                    auto *jobTable = w.findChild<QTableWidget *>("txJobs");
                    const int n = jobTable ? jobTable->rowCount() : 0;
                    const auto count = h->totalCount();
                    save->click();
                    check(jobTable && jobTable->rowCount() == n + 1 && h->totalCount() == count,
                          "Native Save draft creates job without sending");
                    mode->setCurrentIndex(0);
                }
                if (!target.isEmpty()) {
                    QDir().mkpath(target);
                    w.showTrace();
                    QCoreApplication::processEvents();
                    auto capture = [&](const QString &name) {
                        QCoreApplication::processEvents();
                        auto pix = w.grab();
                        check(!pix.isNull() && pix.save(QDir(target).filePath(name)), name);
                    };
                    if (!doSmoke) {
                        const auto events = h->snapshot();
                        for (auto it = events.crbegin(); it != events.crend(); ++it)
                            if (!it->serial && it->can.id == 0x100 && it->can.data.contains("WARN")) {
                                QMetaObject::invokeMethod(&w, "chooseEvent", Qt::DirectConnection,
                                                          Q_ARG(quint64, it->seq));
                                break;
                            }
                    }
                    if (auto *props = w.findChild<QDockWidget *>("propertyDock")) {
                        props->show();
                        props->raise();
                    }
                    capture("CanDesk_V080_Native_Workbench.png");
                    if (!doSmoke) {
                        auto before = w.trace()->config();
                        w.trace()->showAggregate(true);
                        wait(120);
                        capture("CanDesk_V080_Native_Trace_Period.png");
                        w.trace()->applyConfig(before);
                    }
                    w.showTx();
                    wait(80);
                    capture("CanDesk_V080_Native_CAN_TX.png");
                    w.showTrace();
                    wait(80);
                    if (!doSmoke) {
                        if (auto *follow = w.findChild<QCheckBox *>("traceFollow"))
                            follow->setChecked(true);
                        QTemporaryDir captureSession;
                        QString e;
                        const auto rec = captureSession.filePath("synthetic.jsonl");
                        auto *hd = w.findChild<QDockWidget *>("healthDock");
                        if (hd) {
                            hd->show();
                            hd->raise();
                        }
                        if (auto *rate = w.findChild<QSpinBox *>("mockRateControl"))
                            rate->setValue(1200);
                        h->setMockRate(1200);
                        check(w.startRecordingAt(rec, &e), "Synthetic capture session opened");
                        wait(1350);
                        capture("CanDesk_V080_Native_Health.png");
                        check(w.addWatch("CAN0", 0x321, false, "DemoLevel"), "Scope DemoLevel");
                        check(w.addWatch("CAN0", 0x321, false, "DemoValue"), "Scope DemoValue");
                        check(w.addWatch("CAN0", 0x321, false, "Mode"), "Scope Mode");
                        w.showScope();
                        auto *scope = w.findChild<rd::SignalScope *>();
                        if (scope) {
                            scope->setWindowSeconds(10);
                            scope->setFollow(true);
                        }
                        wait(1800);
                        check(scope && scope->retainedSampleCount() > 12, "Scope plots synthetic RX history");
                        capture("CanDesk_V080_Native_Signal_Scope.png");
                        w.showDbcBrowser();
                        if (auto *m = w.findChild<QTableView *>("dbcMessages"))
                            if (m->model()->rowCount())
                                m->selectRow(0);
                        if (auto *v = w.findChild<QTableView *>("dbcSignals"))
                            if (v->model()->rowCount())
                                v->selectRow(0);
                        wait(80);
                        capture("CanDesk_V080_Native_DBC_Dictionary.png");
                        w.showStats();
                        wait(450);
                        capture("CanDesk_V080_Native_Measurement_Stats.png");
                        w.showTrace();
                        if (auto *d = w.findChild<QDockWidget *>("faultTriggerDock")) {
                            d->show();
                            d->raise();
                        }
                        if (auto *b = w.findChild<QPushButton *>("faultTriggerArm"))
                            b->click();
                        wait(1800);
                        capture("CanDesk_V080_Native_Fault_Bookmarks.png");
                        h->stopMock();
                        w.stopRecording();
                        wait(90);
                        check(w.openReplayAt(rec, &e), "Synthetic capture session replayed");
                        w.showSessions();
                        if (auto *v = w.findChild<QTableView *>("sessionTable"))
                            if (v->model()->rowCount())
                                v->selectRow(0);
                        wait(80);
                        capture("CanDesk_V080_Native_Session_Center.png");
                        w.showTrace();
                        if (auto *props = w.findChild<QDockWidget *>("propertyDock")) {
                            props->show();
                            props->raise();
                        }
                        h->seekReplay(h->replayDurationNs() * 2 / 3);
                        h->pauseReplay();
                        wait(100);
                        w.mark();
                        capture("CanDesk_V080_Native_Replay.png");
                        h->leaveReplay();
                    }
                }
                if (doSmoke) {
                    h->stopMock();
                    wait(120);
                    auto *routingLogPanel = w.findChild<rd::TerminalPanel *>("logDockPanel");
                    auto *timelineWidget = w.findChild<QWidget *>("unifiedTimeline");
                    if (routingLogPanel && timelineWidget) {
                        const auto old = routingLogPanel->config();
                        auto cfg = old;
                        cfg["channel"] = "CAN1";
                        cfg["rx"] = "0x312";
                        cfg["rxIdFormat"] = 2;    // extended
                        cfg["rxFrameFormat"] = 2; // CAN FD
                        routingLogPanel->applyConfig(cfg);
                        rd::RawEvent event;
                        event.channel = "CAN1";
                        event.can.id = 0x312;
                        event.can.data = "A";
                        event.can.extended = false;
                        event.can.fd = true;
                        h->injectMock(event);
                        auto standardSeq = h->snapshot().last().seq;
                        event.can.extended = true;
                        h->injectMock(event);
                        auto extendedSeq = h->snapshot().last().seq;
                        event.can.fd = false;
                        h->injectMock(event);
                        auto classicSeq = h->snapshot().last().seq;
                        wait(100);
                        auto lane = [&](quint64 seq) {
                            int result = -1;
                            QMetaObject::invokeMethod(timelineWidget, "lanesForSequence",
                                                      Qt::DirectConnection, Q_RETURN_ARG(int, result),
                                                      Q_ARG(quint64, seq));
                            return result;
                        };
                        check(
                            lane(standardSeq) == 1 && lane(extendedSeq) == 3 && lane(classicSeq) == 1,
                            "Timeline raw CAN always visible; Log lane follows independent RX subscription");
                        routingLogPanel->applyConfig(old);
                        check(lane(extendedSeq) == 1,
                              "Timeline updates existing events when Log subscription changes");
                    } else
                        check(false, "Timeline subscription controls");
                    auto *nativeTrace = w.trace()->findChild<QTableView *>("traceTable");
                    bool decoded = false;
                    if (nativeTrace && nativeTrace->model()) {
                        for (int i = 0; i < nativeTrace->model()->rowCount(); ++i) {
                            auto *m = nativeTrace->model();
                            if (m->index(i, 1).data().toString() == "CAN0" &&
                                m->index(i, 3).data().toString() == "0x321") {
                                nativeTrace->setCurrentIndex(m->index(i, 0));
                                decoded = true;
                                break;
                            }
                        }
                    }
                    auto *inspector = w.findChild<QTextBrowser *>("eventInspector");
                    check(decoded && inspector && inspector->toPlainText().contains("DemoLevel"),
                          "Native DBC inspector decodes selected frame");
                    if (decoded) {
                        auto *pin = w.findChild<QPushButton *>("pinSignalWatch");
                        if (pin) {
                            QTimer::singleShot(60, [] {
                                for (auto *q : QApplication::topLevelWidgets())
                                    if (auto *d = qobject_cast<QInputDialog *>(q)) {
                                        if (d->isVisible()) {
                                            d->setTextValue("DemoLevel");
                                            d->accept();
                                        }
                                    }
                            });
                            pin->click();
                        }
                        auto *watch = w.findChild<QTableWidget *>("signalWatchTable");
                        check(watch && watch->rowCount() == 1, "Native pin signal watch");
                        rd::RawEvent watchEvent;
                        watchEvent.channel = "CAN0";
                        watchEvent.can.id = 0x321;
                        watchEvent.can.fd = true;
                        watchEvent.can.data = QByteArray::fromHex("3C0103E80000000000000000");
                        watchEvent.data = watchEvent.can.data;
                        h->injectMock(watchEvent);
                        // The view updates on a coalesced timer. Wait for the
                        // specific engineering value rather than assume a
                        // fixed GUI scheduling interval under CPU contention.
                        auto hasExpectedValue = [&] {
                            return watch && watch->item(0, 1) &&
                                   watch->item(0, 1)->text() == QStringLiteral("30 %");
                        };
                        for (int attempt = 0; attempt < 12 && !hasExpectedValue(); ++attempt)
                            wait(80);
                        check(hasExpectedValue(),
                              "Native Signal Watch updates engineering value from raw frame");
                    }
                    auto *scope = w.findChild<rd::SignalScope *>();
                    check(scope && scope->seriesCount() == 1 && scope->retainedSampleCount() > 0,
                          "Watch automatically creates native plotted RX series");
                    if (scope) {
                        const auto count = scope->retainedSampleCount();
                        for (int i = 0; i < 3; ++i) {
                            rd::RawEvent sample;
                            sample.channel = "CAN0";
                            sample.can.id = 0x321;
                            sample.can.fd = true;
                            sample.can.data = QByteArray::fromHex("3C0103E80000000000000000");
                            sample.data = sample.can.data;
                            h->injectMock(sample);
                        }
                        wait(100);
                        const auto last = h->snapshot().last();
                        check(scope->retainedSampleCount() >= count + 3,
                              "Scope consumes every accepted signal sample in a batch");
                        w.showScope();
                        check(scope->isVisible() && !w.findChild<QDockWidget *>("logDock")->isVisible(),
                              "Scope focus provides full central workspace");
                        check(scope->selectNearest(last.monoNs, "CAN0", "DemoLevel") == last.seq,
                              "Scope cursor maps to exact raw event");
                        w.showTrace();
                        check(w.findChild<QDockWidget *>("logDock")->isVisible(),
                              "Returning to trace restores terminal dock layout");
                        w.showDbcBrowser();
                        auto *dict = w.findChild<rd::DbcBrowser *>();
                        check(dict && dict->isVisible() &&
                                  w.findChild<QTableView *>("dbcMessages")->model()->rowCount() > 0,
                              "DBC dictionary shows channel-specific mapping");
                        w.showTrace();
                    }
                    auto *logDock = w.findChild<QDockWidget *>("logDock");
                    auto *logPanel = logDock ? qobject_cast<rd::TerminalPanel *>(logDock->widget()) : nullptr;
                    auto *logList = logPanel ? logPanel->findChild<QListWidget *>("terminalLines") : nullptr;
                    bool fragmentLinked = false;
                    if (logList && logPanel)
                        for (int i = 0; i < logList->count(); ++i) {
                            auto *item = logList->item(i);
                            if (item->text().contains("cycle overrun")) {
                                const auto refs = item->data(Qt::UserRole + 1).toList();
                                if (refs.size() >= 2) {
                                    logPanel->selectSeq(refs.first().toULongLong());
                                    fragmentLinked = logList->currentItem() == item;
                                }
                                break;
                            }
                        }
                    check(fragmentLinked, "Reassembled CAN Log line linked to original fragment sequences");
                    // Rebuild a just-created view while its raw event is still pending in the hub.
                    if (logPanel && logList) {
                        rd::RawEvent pending;
                        pending.channel = "CAN0";
                        pending.can.id = 0x100;
                        pending.can.data = QByteArray("DEDUP\r\n");
                        pending.data = pending.can.data;
                        h->injectMock(pending);
                        logPanel->applyConfig(logPanel->config());
                        w.trace()->setFrozen(true);
                        w.trace()->setFrozen(false);
                        auto *table = w.trace()->findChild<QTableView *>("traceTable");
                        const int rows = table && table->model() ? table->model()->rowCount() : -1;
                        QEventLoop wait;
                        QTimer::singleShot(90, &wait, &QEventLoop::quit);
                        wait.exec();
                        int count = 0;
                        for (int i = 0; i < logList->count(); ++i)
                            if (logList->item(i)->text().contains("DEDUP"))
                                ++count;
                        check(count == 1 && rows >= 0 && table->model()->rowCount() == rows,
                              "Pending events not duplicated after rebuilding independent views");
                    }
                    rd::CanPacket p;
                    p.id = 0x321;
                    p.fd = true;
                    p.data = QByteArray::fromHex("320103e80000000000000000");
                    QString err;
                    h->setTxArmed(false);
                    check(!h->enqueueCan("CAN0", p, &err), "TX denied while locked");
                    h->startMock();
                    h->setTxArmed(true);
                    check(h->enqueueCan("CAN0", p, &err), "Explicitly allowed mock TX enqueue");
                    w.showTx();
                    QCoreApplication::processEvents();
                    auto *jobs = w.findChild<QTableWidget *>("txJobs");
                    check(jobs && jobs->rowCount() >= 2, "Native TX task table");
                    if (jobs && jobs->rowCount() >= 2) {
                        auto *cell = jobs->cellWidget(1, 7);
                        auto *start = cell ? cell->findChild<QPushButton *>("txStartJob") : nullptr;
                        if (start && start->isEnabled()) {
                            // This confirmation is deliberately accepted only by the synthetic smoke harness.
                            QTimer::singleShot(60, [] {
                                for (auto *q : QApplication::topLevelWidgets())
                                    if (auto *b = qobject_cast<QMessageBox *>(q)) {
                                        if (auto *yes = b->button(QMessageBox::Yes))
                                            yes->click();
                                    }
                            });
                            start->click();
                            QEventLoop run;
                            QTimer::singleShot(380, &run, &QEventLoop::quit);
                            run.exec();
                            const auto n = jobs->item(1, 5)
                                               ? jobs->item(1, 5)->text().section('/', 0, 0).trimmed().toInt()
                                               : 0;
                            qInfo() << "Periodic GUI queued frames:" << n
                                    << ", status:" << jobs->item(1, 6)->text();
                            check(n >= 2, "Native periodic task enqueues repeatedly");
                            w.txPanel()->stopAll();
                            const auto before = h->snapshot();
                            QEventLoop stop;
                            QTimer::singleShot(250, &stop, &QEventLoop::quit);
                            stop.exec();
                            const auto after = h->snapshot();
                            int txBefore = 0, txAfter = 0;
                            for (const auto &e : before)
                                if (e.tx)
                                    ++txBefore;
                            for (const auto &e : after)
                                if (e.tx)
                                    ++txAfter;
                            check(txBefore == txAfter && !h->txArmed(),
                                  "Global TX stop cancels periodic scheduling");
                        } else
                            check(false, "Native periodic start control enabled when authorized");
                    }
                    w.showTrace();
                    h->stopAllTx();
                    h->setTxArmed(false);
                    h->stopMock();
                    w.addLogWindow();
                    w.addConsoleWindow();
                    check(w.findChildren<QDockWidget *>().size() >= 9,
                          "Multiple independent terminal windows");
                    if (auto *custom = w.findChild<QDockWidget *>("logDock2"))
                        custom->setWindowTitle("Synthetic named log");
                    QTemporaryDir tmp;
                    check(tmp.isValid(), "Test temporary directory");
                    const QString rec = tmp.filePath("demo.jsonl"), project = tmp.filePath("demo.rdp");
                    if (auto *rate = w.findChild<QSpinBox *>("mockRateControl"))
                        rate->setValue(1200);
                    if (auto *apply = w.findChild<QPushButton *>("applyMockRate"))
                        apply->click();
                    check(h->mockRate() == 1200, "Native mock health rate control");
                    h->startMock();
                    check(w.startRecordingAt(rec, &err), "Raw recording starts through session workflow");
                    rd::RawEvent e;
                    e.channel = "CAN0";
                    e.can.id = 0x100;
                    e.can.data = QByteArray("DEMO\r\n");
                    e.data = e.can.data;
                    h->injectMock(e);
                    auto *armTrigger = w.findChild<QPushButton *>("faultTriggerArm");
                    auto *hitTable = w.findChild<QTableWidget *>("faultHitsTable");
                    if (armTrigger)
                        armTrigger->click();
                    rd::RawEvent warn;
                    warn.channel = "CAN0";
                    warn.can.id = 0x100;
                    warn.can.fd = true;
                    warn.can.data = "[WARN]!\r";
                    warn.data = warn.can.data;
                    h->injectMock(warn);
                    warn.can.data = "\n";
                    warn.data = warn.can.data;
                    h->injectMock(warn);
                    wait(100);
                    check(hitTable && hitTable->rowCount() == 1,
                          "Passive trigger matches complete RX Log text, deduplicates overlapping windows");
                    const auto acceptedStart = h->health().accepted;
                    QElapsedTimer sample;
                    sample.start();
                    qint64 lastMs = 0;
                    QVector<qint64> delays;
                    QTimer probe;
                    probe.setInterval(20);
                    QObject::connect(&probe, &QTimer::timeout, &w, [&] {
                        auto n = sample.elapsed();
                        delays.append(n - lastMs);
                        lastMs = n;
                    });
                    probe.start();
                    wait(1000);
                    probe.stop();
                    const auto acceptedDelta = h->health().accepted - acceptedStart;
                    std::sort(delays.begin(), delays.end());
                    qInfo() << "Full GUI Mock rate target" << h->mockRate() << ", accepted delta"
                            << acceptedDelta << ", probe ticks" << delays.size()
                            << ", approximate p95 timer ms"
                            << (delays.isEmpty()
                                    ? 0
                                    : delays.at(qMin(int(delays.size() - 1), int(delays.size() * 0.95))));
                    check(acceptedDelta > 300 && delays.size() >= 10,
                          "Native GUI remains responsive during synthetic load");
                    h->stopMock();
                    w.stopRecording();
                    check(QFileInfo(rec).size() > 0, "Raw recording file populated");
                    check(w.openReplayAt(rec, &err) && h->replayMode() && h->replayDurationNs() > 0,
                          "Replay file opened with duration through session workflow");
                    check(!h->replayConfig().value("workspace").toString().isEmpty(),
                          "Replay restores recorded workspace metadata without activation");
                    w.showSessions();
                    auto *sessionView = w.findChild<QTableView *>("sessionTable");
                    check(sessionView && sessionView->isVisible() && sessionView->model()->rowCount() >= 1,
                          "Session center lists verified recording");
                    w.showTrace();
                    check(armTrigger && armTrigger->text().contains(QStringLiteral("开启")),
                          "Replay automatically disarms passive text rules");
                    h->setTxArmed(true);
                    check(!h->txArmed() && !h->enqueueCan("CAN0", p, &err), "Replay denies TX");
                    auto *play = w.findChild<QPushButton *>("replayPlayPause");
                    auto *scrub = w.findChild<QSlider *>("replayPosition");
                    check(play && scrub && play->isVisible(), "Native replay transport visible");
                    if (play && scrub) {
                        scrub->setValue(1800);
                        scrub->setValue(6900);
                        scrub->setValue(3000);
                        const auto sought = [&] {
                            return h->replayPositionNs() >= h->replayDurationNs() * 29 / 100 &&
                                   h->replayPositionNs() <= h->replayDurationNs() * 31 / 100;
                        };
                        QElapsedTimer seekWait;
                        seekWait.start();
                        while (!sought() && seekWait.elapsed() < 3500)
                            wait(30);
                        check(sought() && play->isEnabled() && !h->txArmed(),
                              "Native replay slider coalesces rapid requests and seeks latest relative time");
                        play->click();
                        wait(160);
                        if (h->replayPlaying())
                            play->click();
                        check(!h->replayPlaying() && h->replayPositionNs() > h->replayDurationNs() * 3 / 10,
                              "Native replay play/pause advances time");
                    }
                    check(h->exportCsv(tmp.filePath("demo.csv"), &err) &&
                              QFileInfo(tmp.filePath("demo.csv")).size() > 0,
                          "Replay exports CSV without TX");
                    const auto playback = h->snapshot();
                    check(!playback.isEmpty() &&
                              h->exportWindow(tmp.filePath("fault.jsonl"), playback.first().monoNs,
                                              5000000000LL, 3000000000LL, &err) &&
                              QFileInfo(tmp.filePath("fault.jsonl")).size() > 0,
                          "Fault window exports raw replay data");
                    h->leaveReplay();
                    check(!h->replayMode(), "Leave replay");
                    w.trace()->setChannelFilter("CAN1");
                    w.trace()->showAggregate(true);
                    check(w.saveProject(project, &err), "Project layout and filters saved");
                    w.trace()->setChannelFilter("CAN0");
                    w.trace()->showAggregate(false);
                    check(w.openProject(project, &err), "Project layout loaded, no implicit TX");
                    check(w.namedWorkspaces().contains("Bench measurement"),
                          "Project v4 restores named layouts");
                    check(w.trace()->config().value("channel").toString() == "CAN1" &&
                              w.trace()->config().value("aggregate").toBool() && !h->txArmed(),
                          "Project filter restored, authorization not restored");
                    auto *savedWatch = w.findChild<QTableWidget *>("signalWatchTable");
                    check(savedWatch && savedWatch->rowCount() == 1, "Project restores signal watch");
                    const auto *custom = w.findChild<QDockWidget *>("logDock2");
                    check(custom && custom->windowTitle() == "Synthetic named log",
                          "Project restores custom panel title");
                }
                qInfo().noquote() << (ok ? "CANDESK SMOKE PASS" : "CANDESK SMOKE FAIL");
                w.close();
                app.exit(ok ? 0 : 1);
            });
    }
    const int result = app.exec();
#if defined(Q_OS_WIN) && QT_POINTER_SIZE == 8
    if (result == 0 && !testMode) rd::updates::launchPendingInstaller();
#endif
    return result;
}
