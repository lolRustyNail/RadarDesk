; SPDX-License-Identifier: MIT
; Per-user and version-isolated Windows installer; no elevation, no network,
; no automatic application launch, no in-place overwrite of an earlier build.
Unicode true
RequestExecutionLevel user
ManifestSupportedOS Win10
SetCompressor /SOLID zlib
Name "RadarDesk ${PRODUCT_VERSION}"
OutFile "${SETUP_FILE}"
InstallDir "$LOCALAPPDATA\Programs\RadarDesk\${PRODUCT_VERSION}"
SilentInstall normal
SilentUnInstall normal
ShowInstDetails show
ShowUninstDetails show
VIProductVersion "${PRODUCT_VERSION_NUM}.0"
VIAddVersionKey "ProductName" "RadarDesk"
VIAddVersionKey "ProductVersion" "${PRODUCT_VERSION}"
VIAddVersionKey "FileDescription" "RadarDesk Windows x64 Setup"
VIAddVersionKey "CompanyName" "RadarDesk contributors"
VIAddVersionKey "OriginalFilename" "RadarDesk-${PRODUCT_VERSION}-windows-x64-setup.exe"
VIAddVersionKey "InternalName" "RadarDesk Setup"
VIAddVersionKey "FileVersion" "${PRODUCT_VERSION_NUM}.0"
VIAddVersionKey "LegalCopyright" "RadarDesk contributors"

!include "MUI2.nsh"
!include "x64.nsh"
!include "WinVer.nsh"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "RadarDesk ${PRODUCT_VERSION}"
!define MUI_WELCOMEPAGE_TEXT "Install this version for the current Windows user only. Previous versions, project files and settings are retained. No administrator permission is required."
!define MUI_FINISHPAGE_TEXT "RadarDesk is installed. Use the Start menu to open this version. Its uninstall entry is available in Windows Settings. Other versions and your project files are unchanged."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${PORTABLE_NOTICE}"
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "SimpChinese"

!define RD_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\RadarDesk-${PRODUCT_VERSION}"
!define RD_SHORTCUT "$SMPROGRAMS\RadarDesk\RadarDesk ${PRODUCT_VERSION}.lnk"
!define RD_INSTALL "$LOCALAPPDATA\Programs\RadarDesk\${PRODUCT_VERSION}"

; Only enumerate the explicit ordinary executable by name, using the system's
; tasklist. No arbitrary user process is terminated, ever. Any unexpected
; enumeration failure is a retry/cancel error, not permission to proceed.
!macro DefineStoppedCheck NAME
Function ${NAME}
  check:
    nsExec::ExecToStack /TIMEOUT=5000 '"$SYSDIR\tasklist.exe" /FI "IMAGENAME eq RadarDesk.exe" /FO CSV /NH'
    Pop $0
    Pop $1
    StrCmp $0 "0" 0 blocked
    StrCmp $1 "" blocked
    ; The filtered CSV output begins with the process image field when there
    ; is a match. No-match output is a localized informational message.
    StrCpy $2 $1 15
    StrCmp $2 '"RadarDesk.exe"' blocked
    Return
  blocked:
    IfSilent refused
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Close all running RadarDesk windows before continuing. If process checking failed, cancel and retry later." IDRETRY check
  refused:
    SetErrorLevel 2
    Abort
FunctionEnd
!macroend
!insertmacro DefineStoppedCheck CheckRadarDeskStopped
!insertmacro DefineStoppedCheck un.CheckRadarDeskStopped

; A version-specific directory is never reused. Reject non-ordinary parents
; (file or reparse point) rather than following a link outside our own paths.
!macro DefinePathCheck NAME
Function ${NAME}
  Exch $0
  System::Call 'kernel32::GetFileAttributesW(w r0) i .r1'
  IntCmp $1 -1 parent_ok
  IntOp $2 $1 & 0x400
  IntCmp $2 0 0 parent_bad parent_bad
  IntOp $2 $1 & 0x10
  IntCmp $2 0 parent_bad
  parent_ok:
    Pop $0
    Return
  parent_bad:
    Pop $0
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "The install path has a non-ordinary parent. Nothing was installed."
    SetErrorLevel 3
    Abort
FunctionEnd
!macroend
!insertmacro DefinePathCheck CheckOrdinaryParent
!insertmacro DefinePathCheck un.CheckOrdinaryParent

Function .onInit
  SetShellVarContext current
  SetRegView 64
  ${IfNot} ${RunningX64}
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "RadarDesk requires 64-bit Windows."
    SetErrorLevel 3
    Abort
  ${EndIf}
  ${IfNot} ${AtLeastWin10}
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "RadarDesk requires Windows 10 or newer."
    SetErrorLevel 3
    Abort
  ${EndIf}
  ; Ignore an external /D= argument: never install into arbitrary locations.
  StrCpy $INSTDIR "${RD_INSTALL}"
  Push "$LOCALAPPDATA"
  Call CheckOrdinaryParent
  Push "$LOCALAPPDATA\Programs"
  Call CheckOrdinaryParent
  Push "$LOCALAPPDATA\Programs\RadarDesk"
  Call CheckOrdinaryParent
  System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i .r0'
  IntCmp $0 -1 0 already_installed already_installed
  ReadRegStr $0 HKCU "${RD_KEY}" "InstallLocation"
  StrCmp $0 "" 0 already_installed
  IfFileExists "${RD_SHORTCUT}" already_installed
  Call CheckRadarDeskStopped
  Return
  already_installed:
    IfSilent +2
    MessageBox MB_OK|MB_ICONEXCLAMATION "This version's directory or uninstall entry already exists. Uninstall that version first or choose the separate portable ZIP. Existing files were not overwritten."
    SetErrorLevel 3
    Abort
FunctionEnd

Section "RadarDesk" SEC_MAIN
  SetOverwrite off
  ; Recheck immediately before the only writes to the version directory.
  Call CheckRadarDeskStopped
  Push "$LOCALAPPDATA"
  Call CheckOrdinaryParent
  Push "$LOCALAPPDATA\Programs"
  Call CheckOrdinaryParent
  Push "$LOCALAPPDATA\Programs\RadarDesk"
  Call CheckOrdinaryParent
  Push "$SMPROGRAMS\RadarDesk"
  Call CheckOrdinaryParent
  System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i .r0'
  IntCmp $0 -1 0 payload_failed payload_failed
  IfFileExists "${RD_SHORTCUT}" payload_failed
  ClearErrors
  CreateDirectory "$INSTDIR"
  IfErrors payload_failed
  !include "${INSTALL_INCLUDE}"
  SetOutPath "$INSTDIR"
  ClearErrors
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  IfErrors payload_failed
  CreateDirectory "$SMPROGRAMS\RadarDesk"
  CreateShortcut "${RD_SHORTCUT}" "$INSTDIR\RadarDesk.exe" "" "$INSTDIR\RadarDesk.exe" 0
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "DisplayName" "RadarDesk ${PRODUCT_VERSION}"
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "DisplayVersion" "${PRODUCT_VERSION}"
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "Publisher" "RadarDesk contributors"
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "InstallLocation" "$INSTDIR"
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "DisplayIcon" "$INSTDIR\RadarDesk.exe"
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  IfErrors payload_failed
  WriteRegDWORD HKCU "${RD_KEY}" "NoModify" 1
  IfErrors payload_failed
  WriteRegDWORD HKCU "${RD_KEY}" "NoRepair" 1
  IfErrors payload_failed
  WriteRegDWORD HKCU "${RD_KEY}" "EstimatedSize" ${ESTIMATED_KIB}
  IfErrors payload_failed
  IfFileExists "$INSTDIR\installed.marker" payload_failed
  FileOpen $0 "$INSTDIR\installed.marker" w
  IfErrors payload_failed
  FileWrite $0 "RadarDesk windows-x64 installed$\n"
  IfErrors marker_failed
  FileClose $0
  IfErrors payload_failed
  Goto completed
  marker_failed:
    FileClose $0
  payload_failed:
    ; Never recursively clean or delete user files on a failed install. Leave
    ; the new folder for explicit correction, not a false success.
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "Installation failed. Existing user files and other versions were not removed. Review the new version folder before retrying."
    SetErrorLevel 4
    Abort
  completed:
SectionEnd

Function un.onInit
  SetShellVarContext current
  SetRegView 64
  StrCmp $INSTDIR "${RD_INSTALL}" 0 bad_uninstall
  Push "$LOCALAPPDATA"
  Call un.CheckOrdinaryParent
  Push "$LOCALAPPDATA\Programs"
  Call un.CheckOrdinaryParent
  Push "$LOCALAPPDATA\Programs\RadarDesk"
  Call un.CheckOrdinaryParent
  Push "$INSTDIR"
  Call un.CheckOrdinaryParent
  Push "$SMPROGRAMS\RadarDesk"
  Call un.CheckOrdinaryParent
  !include "${UNINSTALL_CHECK_INCLUDE}"
  ReadRegStr $0 HKCU "${RD_KEY}" "InstallLocation"
  StrCmp $0 $INSTDIR 0 bad_uninstall
  ClearErrors
  FileOpen $0 "$INSTDIR\installed.marker" r
  IfErrors bad_uninstall
  FileRead $0 $1
  FileClose $0
  StrCmp $1 "RadarDesk windows-x64 installed$\n" marker_ok
  StrCmp $1 "RadarDesk windows-x64 installed" 0 bad_uninstall
  marker_ok:
  Call un.CheckRadarDeskStopped
  Return
  bad_uninstall:
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "This is not the registered RadarDesk version directory. Nothing was removed."
    SetErrorLevel 5
    Abort
FunctionEnd

Section "Uninstall"
  Call un.CheckRadarDeskStopped
  ; Exactly the generated owned files, no recursive delete of any directory.
  !include "${UNINSTALL_INCLUDE}"
  ClearErrors
  Delete "$INSTDIR\installed.marker"
  IfErrors uninstall_failed
  Delete "$INSTDIR\Uninstall.exe"
  Delete "${RD_SHORTCUT}"
  DeleteRegKey HKCU "${RD_KEY}"
  RMDir "$SMPROGRAMS\RadarDesk"
  RMDir "$INSTDIR"
  RMDir "$LOCALAPPDATA\Programs\RadarDesk"
  ; Unknown files, non-empty directories, app settings, prior versions and
  ; project files stay untouched; absence of a directory is not required.
  Goto uninstall_done
  uninstall_failed:
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "A RadarDesk installation file could not be removed. Close the app and retry. Other files and versions were not deleted."
    SetErrorLevel 6
    Abort
  uninstall_done:
SectionEnd
