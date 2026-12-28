; SPDX-License-Identifier: MIT
; Per-user and version-isolated Windows installer; no elevation, no network,
; no automatic application launch, no in-place overwrite of an earlier build.
Unicode true
RequestExecutionLevel user
ManifestSupportedOS Win10
SetCompressor /SOLID zlib
Name "RadarDesk ${PRODUCT_VERSION}"
OutFile "${SETUP_FILE}"
; /D= selects the base directory, not an unversioned payload target.
InstallDir "$LOCALAPPDATA\Programs"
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
!include "FileFunc.nsh"
!include "nsDialogs.nsh"
Var BaseDir
Var BaseEdit
Var BaseLabel
Var DesktopBox
Var WantDesktop
Var WalkPath
Var PathError
Var WalkFailure
Var WalkProgramData
Var ShortcutFolder
Var ShortcutPath
Var ShortcutRegisteredPath
Var ShortcutHash
Var ShortcutRetries
Var ShortcutReason
Var ShortcutMismatchCount
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "RadarDesk ${PRODUCT_VERSION}"
!define MUI_WELCOMEPAGE_TEXT "Install this version for the current Windows user only. Previous versions, project files and settings are retained. No administrator permission is required."
!define MUI_FINISHPAGE_TEXT "RadarDesk is installed. Open this version from the Start menu, or use its desktop shortcut if selected. Its uninstall entry is available in Windows Settings. Other versions and your project files are unchanged."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${PORTABLE_NOTICE}"
Page custom DirectoryOptions ReadDirectoryOptions
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "SimpChinese"

!define RD_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\RadarDesk-${PRODUCT_VERSION}"
!define RD_SHORTCUT "$SMPROGRAMS\RadarDesk\RadarDesk ${PRODUCT_VERSION}.lnk"
!define RD_DESKTOP "$DESKTOP\RadarDesk ${PRODUCT_VERSION}.lnk"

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


; BaseDir is deliberately separate from INSTDIR: the latter is always a fresh
; RadarDesk\<version> leaf, even if a user types an existing workspace.
LangString OptionsTitle ${LANG_ENGLISH} "Installation options"
LangString OptionsTitle ${LANG_SIMPCHINESE} "安装选项"
LangString OptionsSubtitle ${LANG_ENGLISH} "Choose a location and shortcuts for this version."
LangString OptionsSubtitle ${LANG_SIMPCHINESE} "选择本版本的安装位置和快捷方式。"
LangString OptionsRoot ${LANG_ENGLISH} "Install under this folder:"
LangString OptionsRoot ${LANG_SIMPCHINESE} "安装到此文件夹下："
LangString OptionsBrowse ${LANG_ENGLISH} "Browse..."
LangString OptionsBrowse ${LANG_SIMPCHINESE} "浏览..."
LangString OptionsFinal ${LANG_ENGLISH} "Version folder:"
LangString OptionsFinal ${LANG_SIMPCHINESE} "本版本的实际安装目录："
LangString OptionsDesktop ${LANG_ENGLISH} "Create a desktop shortcut (current user)"
LangString OptionsDesktop ${LANG_SIMPCHINESE} "创建桌面快捷方式（当前用户）"
LangString OptionsInvalid ${LANG_ENGLISH} "Choose a normal folder on a local fixed disk, outside system folders. Do not use a drive root, link, or existing RadarDesk version folder."
LangString OptionsInvalid ${LANG_SIMPCHINESE} "请选择本地固定磁盘上的普通文件夹，不能使用盘符根目录、系统目录、链接或已有 RadarDesk 版本目录。"

Function PreviewDirectory
  ${NSD_GetText} $BaseEdit $BaseDir
  ${NSD_SetText} $BaseLabel "$(OptionsFinal)$\r$\n$BaseDir\RadarDesk\${PRODUCT_VERSION}"
FunctionEnd

Function DirectoryChanged
  Pop $0 ; nsDialogs callback control HWND
  Call PreviewDirectory
FunctionEnd

Function BrowseDirectory
  Pop $0 ; nsDialogs callback control HWND
  nsDialogs::SelectFolderDialog "$(OptionsRoot)" "$BaseDir"
  Pop $0
  ${If} $0 != error
    ${NSD_SetText} $BaseEdit $0
  ${EndIf}
FunctionEnd

Function DirectoryOptions
  !insertmacro MUI_HEADER_TEXT "$(OptionsTitle)" "$(OptionsSubtitle)"
  nsDialogs::Create 1018
  Pop $0
  StrCmp $0 error 0 +2
  Abort
  ${NSD_CreateLabel} 0 4u 100% 13u "$(OptionsRoot)"
  Pop $0
  ${NSD_CreateDirRequest} 0 19u 74% 14u "$BaseDir"
  Pop $BaseEdit
  ${NSD_OnChange} $BaseEdit DirectoryChanged
  ${NSD_CreateBrowseButton} 76% 18u 24% 16u "$(OptionsBrowse)"
  Pop $0
  ${NSD_OnClick} $0 BrowseDirectory
  ${NSD_CreateLabel} 0 44u 100% 45u ""
  Pop $BaseLabel
  Call PreviewDirectory
  ${NSD_CreateCheckbox} 0 97u 100% 16u "$(OptionsDesktop)"
  Pop $DesktopBox
  ${NSD_SetState} $DesktopBox $WantDesktop
  nsDialogs::Show
FunctionEnd

Function ReadDirectoryOptions
  ${NSD_GetText} $BaseEdit $BaseDir
  ${NSD_GetState} $DesktopBox $WantDesktop
  Call ValidateSelection
  StrCmp $PathError "" done
  MessageBox MB_OK|MB_ICONEXCLAMATION "$PathError$\r$\n$WalkFailure"
  Abort ; stay on the options page so the user can fix it
  done:
FunctionEnd

; Check every component before creating or trusting a path. Only absence
; (FILE/PATH_NOT_FOUND) is acceptable; permission/other errors fail closed.
; Never follow a junction or accept 8.3 aliases as another name for a parent.
!macro DefineWalk PREFIX
Function ${PREFIX}ValidateWalk
  StrCpy $PathError "$(OptionsInvalid)"
  StrCpy $WalkFailure "not an absolute non-root path [$WalkPath]"
  StrLen $0 $WalkPath
  IntCmp $0 3 bad bad +1
  StrCpy $1 $WalkPath 2 1
  StrCmp $1 ":\" 0 bad
  StrCpy $1 $WalkPath 3
  System::Call 'kernel32::GetDriveTypeW(w r1)i .r2'
  StrCpy $WalkFailure "drive [$1] is not fixed: type $2"
  StrCmp $2 3 0 bad
  StrCpy $1 $WalkPath "" 3
  StrCpy $2 0
  check_chars:
    StrCpy $3 $1 1 $2
    StrCmp $3 "" chars_done
    StrCpy $WalkFailure "invalid path character at index $2 in [$WalkPath]"
    StrCmp $3 "/" bad
    StrCmp $3 ":" bad
    StrCmp $3 "*" bad
    StrCmp $3 "?" bad
    StrCmp $3 '"' bad
    StrCmp $3 "<" bad
    StrCmp $3 ">" bad
    StrCmp $3 "|" bad
    ; Test the UTF-16 code unit directly. Win32 GetStringTypeW writes a
    ; WORD and proved unreliable in repeated NSIS System calls; avoid locale
    ; classification and pointer-sized output-adapter ambiguity entirely.
    System::Call '*(&w2 r3)p .r6'
    StrCpy $WalkFailure "could not encode path code unit at index $2"
    StrCmp $6 0 bad
    System::Call '*$6(&i2 .r4)'
    System::Free $6
    IntOp $4 $4 & 0xffff
    StrCpy $WalkFailure "control code unit $4 at index $2"
    IntCmp $4 32 printable bad printable
  printable:
    IntCmp $4 127 bad char_ok +1
    IntCmp $4 159 bad bad char_ok
  char_ok:
    IntOp $2 $2 + 1
    Goto check_chars
  chars_done:
  System::Call 'kernel32::GetFullPathNameW(w "$WalkPath",i ${NSIS_MAX_STRLEN},w .r2,p 0)i .r3 ?e'
  Pop $4
  StrCpy $WalkFailure "GetFullPathNameW result $3 error $4: [$WalkPath] -> [$2]"
  StrCmp $3 0 bad
  IntCmp $3 ${NSIS_MAX_STRLEN} bad +1 bad
  StrCmp $2 $WalkPath 0 bad
  ; Resolve the protected ProgramData path once per process, never re-read
  ; shell context between separate shortcut cleanup checks.
  StrCmp $WalkProgramData "" 0 walk_start
  System::Call 'shell32::SHGetFolderPathW(p 0,i 0x23,p 0,i 0,w .r8)i .r3'
  StrCpy $WalkFailure "common application data lookup failed: HR $3, [$8]"
  StrCmp $3 0 0 bad
  StrCmp $8 "" bad
  StrCpy $WalkProgramData $8
  walk_start:
  StrCpy $1 $WalkPath
  loop:
    StrLen $0 $1
    StrCpy $WalkFailure "unexpected ancestor length [$1]"
    IntCmp $0 3 good bad +1
    StrCpy $WalkFailure "protected system directory [$1]"
    StrCmp $1 $WINDIR bad
    StrCmp $1 $PROGRAMFILES32 bad
    StrCmp $1 $PROGRAMFILES64 bad
    StrCmp $1 $WalkProgramData bad
    ${GetFileName} "$1" $3
    StrCpy $WalkFailure "invalid ancestor component [$1] basename [$3]"
    StrCmp $3 "" bad
    StrCpy $4 $3 1 -1
    StrCmp $4 " " bad
    StrCmp $4 "." bad
    StrCmp $3 "System Volume Information" bad
    StrCmp $3 "$$Recycle.Bin" bad
    System::Call 'ntdll::RtlIsDosDeviceName_U(w r3)i .r4'
    StrCpy $WalkFailure "DOS device alias [$1] result $4"
    StrCmp $4 0 0 bad
    ; FindFirstFileW returns attributes and the actual long filename in one
    ; lookup. Compare this component to its on-disk name rather than asking
    ; GetLongPathNameW to traverse the entire ancestor chain each time.
    System::Alloc 592
    Pop $7
    StrCpy $WalkFailure "could not allocate WIN32_FIND_DATAW for [$1]"
    StrCmp $7 0 bad
    System::Call 'kernel32::FindFirstFileW(w r1,p r7)p .r4 ?e'
    Pop $5
    StrCmp $4 -1 absent
    StrCmp $4 4294967295 absent
    System::Call '*$7(i .r5,i,i,i,i,i,i,i,i,i,i,&w260 .r6,&w14)'
    System::Call 'kernel32::FindClose(p r4)i .r4'
    System::Free $7
    StrCpy $WalkFailure "ancestor not an ordinary directory [$1], attributes $5"
    IntOp $5 $5 & 0x410
    IntCmp $5 0x10 0 bad bad
    StrCpy $WalkFailure "ancestor alias [$1] on-disk name [$6], requested [$3]"
    StrCmp $6 $3 0 bad
    Goto ascend
  absent:
    System::Free $7
    StrCpy $WalkFailure "FindFirstFileW failed for [$1]: Win32 $5"
    StrCmp $5 2 ascend
    StrCmp $5 3 0 bad
  ascend:
    ${GetParent} "$1" $4
    StrLen $5 $4
    StrCmp $5 2 good
    StrCpy $WalkFailure "failed to ascend [$1] to [$4]"
    StrCmp $4 $1 bad
    StrCpy $1 $4
    Goto loop
  good:
    StrCpy $PathError ""
    StrCpy $WalkFailure ""
  bad:
FunctionEnd
!macroend
!insertmacro DefineWalk ""
!insertmacro DefineWalk "un."

!macro DefineSelection PREFIX
Function ${PREFIX}ValidateSelection
  StrCpy $WalkPath $BaseDir
  Call ${PREFIX}ValidateWalk
  StrCmp $PathError "" 0 done
  StrCpy $PathError "$(OptionsInvalid)"
  ; Leave enough Win32 path space for approved payload descendants.
  StrLen $0 $BaseDir
  IntCmp $0 ${MAX_BASE_CHARS} +1 +1 done
  ; A user cannot install directly in the profile container (C:\Users).
  ${GetParent} "$PROFILE" $0
  StrCmp $BaseDir $0 done
  ; No installing inside any previous RadarDesk installation. This checks
  ; ancestor markers, not their contents, and performs no writes.
  StrCpy $0 $BaseDir
  marker_loop:
    IfFileExists "$0\installed.marker" done
    ${GetParent} "$0" $1
    StrLen $2 $1
    IntCmp $2 3 marker_end marker_end +1
    StrCpy $0 $1
    Goto marker_loop
  marker_end:
  StrCpy $WalkPath "$BaseDir\RadarDesk\${PRODUCT_VERSION}"
  Call ${PREFIX}ValidateWalk
  done:
FunctionEnd
!macroend
!insertmacro DefineSelection ""
!insertmacro DefineSelection "un."

; Windows Installer's file fingerprint is used only to recognize our own
; shortcut, never as a security or authenticity check. Changed or recreated
; links with different bytes must be left alone on uninstall.
!macro DefineFingerprint PREFIX
Function ${PREFIX}ShortcutFingerprint
  Exch $0
  System::Call 'kernel32::GetFileAttributesW(w r0)i .r1'
  StrCmp $1 -1 invalid
  IntOp $2 $1 & 0x410
  StrCmp $2 0 0 invalid
  System::Call '*(i 20,i 0,i 0,i 0,i 0)p .r4'
  StrCmp $4 0 invalid
  System::Call '"$SYSDIR\msi.dll"::MsiGetFileHashW(w r0,i 0,p r4)i .r5'
  StrCmp $5 0 readhash
  System::Free $4
  Goto invalid
  readhash:
    System::Call '*$4(i,i .r1,i .r2,i .r3,i .r5)'
    System::Free $4
    StrCpy $0 "$1:$2:$3:$5"
    Goto finish
  invalid:
    StrCpy $0 ""
  finish:
    Exch $0
FunctionEnd
!macroend
!insertmacro DefineFingerprint ""
!insertmacro DefineFingerprint "un."


; NSIS 3.10 validates /D= before .onInit, discards it from $CMDLINE,
; and silently substitutes InstallDir for an invalid destination. This
; installer must instead reject the actual path supplied. Read the original
; process command line and preserve the documented last, unquoted /D= value.
Function ReadRequestedBase
  StrCpy $BaseDir "$LOCALAPPDATA\Programs"
  StrCpy $WantDesktop ${BST_CHECKED}
  System::Call 'kernel32::GetCommandLineW()p .r1'
  StrCmp $1 0 invalid
  System::Call 'kernel32::lstrlenW(p r1)i .r2'
  IntCmp $2 ${NSIS_MAX_STRLEN} invalid +1 invalid
  System::Call 'kernel32::lstrcpynW(w .r0,p r1,i ${NSIS_MAX_STRLEN})p'
  StrCpy $2 0
  StrCpy $3 0
  scan:
    StrCpy $4 $0 1 $2
    StrCmp $4 "" done
    StrCmp $4 '"' quoted
    StrCmp $3 0 0 next
    StrCpy $4 $0 4 $2
    StrCmp $4 " /D=" selected
    ; Parse the exact complete switch before the last /D= value. Never let
    ; text inside the requested directory accidentally toggle this option.
    StrCpy $4 $0 11 $2
    StrCmp $4 " /NODESKTOP" 0 next
    IntOp $5 $2 + 11
    StrCpy $4 $0 1 $5
    StrCmp $4 "" disable_desktop
    StrCmp $4 " " disable_desktop next
  disable_desktop:
    StrCpy $WantDesktop ${BST_UNCHECKED}
    Goto next
  quoted:
    IntOp $3 $3 ^ 1
  next:
    IntOp $2 $2 + 1
    Goto scan
  selected:
    IntOp $2 $2 + 4
    StrCpy $BaseDir $0 "" $2
    ; A CLI request must be checked as supplied, not fixed via an
    ; interactive page nor silently redirected into a default folder.
    Call ValidateSelection
    StrCmp $PathError "" done
  invalid:
    IfSilent +2
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(OptionsInvalid)"
    SetErrorLevel 3
    Abort
  done:
FunctionEnd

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
  ; Serialize this user-session/version while the options page is open.
  System::Call 'kernel32::CreateMutexW(p 0,i 0,w "Local\RadarDesk-Setup-${PRODUCT_VERSION}")p .r1 ?e'
  Pop $0
  StrCmp $1 0 already_installed
  StrCmp $0 183 already_installed
  Call ReadRequestedBase
  ; Reject even a partial pre-existing registration, not only a nonempty
  ; InstallLocation value. A different base cannot replace this version.
  System::Call 'advapi32::RegOpenKeyExW(p 0x80000001,w "${RD_KEY}",i 0,i 0x101,*p .r1)i .r0'
  StrCmp $0 2 registration_free
  StrCmp $0 0 0 already_installed
  System::Call 'advapi32::RegCloseKey(p r1)'
  Goto already_installed
  registration_free:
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
  Call ValidateSelection
  StrCmp $PathError "" 0 invalid_path
  StrCpy $INSTDIR "$BaseDir\RadarDesk\${PRODUCT_VERSION}"
  StrCpy $WalkPath "$SMPROGRAMS\RadarDesk"
  Call ValidateWalk
  StrCmp $PathError "" 0 invalid_path
  StrCmp $WantDesktop ${BST_CHECKED} 0 checked_paths
  StrCpy $WalkPath $DESKTOP
  Call ValidateWalk
  StrCmp $PathError "" 0 invalid_path
  checked_paths:
  System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR") i .r0'
  StrCmp $0 -1 0 existing_target
  System::Call 'kernel32::GetFileAttributesW(w "${RD_SHORTCUT}")i .r0'
  StrCmp $0 -1 0 existing_target
  StrCmp $WantDesktop ${BST_CHECKED} 0 create_parent
  System::Call 'kernel32::GetFileAttributesW(w "${RD_DESKTOP}")i .r0'
  StrCmp $0 -1 0 existing_target
  create_parent:
  ClearErrors
  CreateDirectory "$BaseDir\RadarDesk"
  IfErrors payload_failed
  ; Atomically claim a brand new leaf; never adopt even an empty old folder.
  System::Call 'kernel32::CreateDirectoryW(w "$INSTDIR",p 0)i .r0'
  StrCmp $0 0 existing_target
  !include "${INSTALL_INCLUDE}"
  SetOutPath "$INSTDIR"
  ClearErrors
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  IfErrors payload_failed
  CreateDirectory "$SMPROGRAMS\RadarDesk"
  IfErrors payload_failed
  InitPluginsDir
  CreateShortcut "$PLUGINSDIR\RadarDesk.lnk" "$INSTDIR\RadarDesk.exe" "" "$INSTDIR\RadarDesk.exe" 0
  IfErrors payload_failed
  ; CopyFile's fail-if-exists flag protects even a concurrent shortcut creator.
  System::Call 'kernel32::CopyFileW(w "$PLUGINSDIR\RadarDesk.lnk",w "${RD_SHORTCUT}",i 1)i .r0'
  StrCmp $0 0 payload_failed
  ; Fingerprint the destination file, rather than the temporary source.
  Push "${RD_SHORTCUT}"
  Call ShortcutFingerprint
  Pop $7
  StrCmp $7 "" payload_failed
  WriteRegStr HKCU "${RD_KEY}" "StartShortcutPath" "${RD_SHORTCUT}"
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "StartShortcutHash" "$7"
  IfErrors payload_failed
  StrCmp $WantDesktop ${BST_CHECKED} 0 shortcuts_done
  CreateDirectory "$DESKTOP"
  IfErrors payload_failed
  System::Call 'kernel32::CopyFileW(w "$PLUGINSDIR\RadarDesk.lnk",w "${RD_DESKTOP}",i 1)i .r0'
  StrCmp $0 0 payload_failed
  Push "${RD_DESKTOP}"
  Call ShortcutFingerprint
  Pop $7
  StrCmp $7 "" payload_failed
  WriteRegStr HKCU "${RD_KEY}" "DesktopShortcutPath" "${RD_DESKTOP}"
  IfErrors payload_failed
  WriteRegStr HKCU "${RD_KEY}" "DesktopShortcutHash" "$7"
  IfErrors payload_failed
  shortcuts_done:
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
  invalid_path:
    IfSilent +2
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(OptionsInvalid)$\r$\n$WalkFailure"
    SetErrorLevel 3
    Abort
  existing_target:
    IfSilent +2
    MessageBox MB_OK|MB_ICONEXCLAMATION "A folder or shortcut for this version already exists. Nothing was overwritten."
    SetErrorLevel 3
    Abort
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
  Call un.ValidateRegisteredTarget
  Call un.CheckRadarDeskStopped
FunctionEnd

Function un.ValidateRegisteredTarget
  StrCpy $WalkPath $INSTDIR
  Call un.ValidateWalk
  StrCmp $PathError "" 0 bad_uninstall
  ${GetParent} "$INSTDIR" $0
  ${GetParent} "$0" $BaseDir
  StrCmp $INSTDIR "$BaseDir\RadarDesk\${PRODUCT_VERSION}" 0 bad_uninstall
  Call un.ValidateSelection
  StrCmp $PathError "" 0 bad_uninstall
  System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR\installed.marker")i .r0'
  StrCmp $0 -1 bad_uninstall
  IntOp $0 $0 & 0x410
  StrCmp $0 0 0 bad_uninstall
  !include "${UNINSTALL_CHECK_INCLUDE}"
  ReadRegStr $0 HKCU "${RD_KEY}" "InstallLocation"
  StrCmp $0 $INSTDIR 0 bad_uninstall
  ClearErrors
  FileOpen $0 "$INSTDIR\installed.marker" r
  IfErrors bad_uninstall
  FileRead $0 $1
  ClearErrors
  FileReadByte $0 $2
  IfErrors marker_eof
  FileClose $0
  Goto bad_uninstall
  marker_eof:
  FileClose $0
  StrCmp $1 "RadarDesk windows-x64 installed$\n" marker_ok
  StrCmp $1 "RadarDesk windows-x64 installed" 0 bad_uninstall
  marker_ok:
  Return
  bad_uninstall:
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "This is not the registered RadarDesk version directory. Nothing was removed."
    SetErrorLevel 5
    Abort
FunctionEnd


; A shell/indexer can temporarily lock a .lnk or make its metadata
; unavailable. Inspect only our own registered location and unchanged bytes,
; retry transient failures for a bounded period, and keep the uninstall
; registration/payload if an unchanged owned link cannot be removed.
Function un.RemoveOwnedShortcut
  StrCmp $ShortcutRegisteredPath $ShortcutPath 0 done
  StrCmp $ShortcutHash "" done
  StrCpy $ShortcutRetries 0
  StrCpy $ShortcutMismatchCount 0
  retry:
    IntOp $ShortcutRetries $ShortcutRetries + 1
    StrCpy $WalkPath $ShortcutFolder
    Call un.ValidateWalk
    StrCpy $ShortcutReason "shortcut parent could not be verified: $WalkFailure"
    StrCmp $PathError "" 0 wait_retry
    System::Call 'kernel32::GetFileAttributesW(w "$ShortcutPath") i .r0 ?e'
    Pop $1
    StrCmp $0 -1 missing_or_blocked
    IntOp $1 $0 & 0x410
    StrCmp $1 0 0 changed
    Push "$ShortcutPath"
    Call un.ShortcutFingerprint
    Pop $0
    StrCpy $ShortcutReason "shortcut bytes could not be read"
    StrCmp $0 "" wait_retry
    StrCmp $0 $ShortcutHash 0 mismatch
    StrCpy $ShortcutMismatchCount 0
    System::Call 'kernel32::DeleteFileW(w "$ShortcutPath") i .r0 ?e'
    Pop $1
    StrCpy $ShortcutReason "DeleteFileW error $1"
    StrCmp $0 0 wait_retry
    ; Check observed absence instead of assuming DeleteFileW has completed
    ; while Windows still holds a handle. Every retry checks the hash again.
    StrCpy $ShortcutReason "shortcut deletion still pending"
    System::Call 'kernel32::GetFileAttributesW(w "$ShortcutPath") i .r0 ?e'
    Pop $1
    StrCmp $0 -1 missing_or_blocked
    Goto wait_retry
  missing_or_blocked:
    StrCmp $1 2 removed
    StrCmp $1 3 removed
    StrCpy $ShortcutReason "shortcut attributes unavailable: Win32 $1"
  wait_retry:
    DetailPrint "$ShortcutPath: $ShortcutReason (attempt $ShortcutRetries)"
    IntCmp $ShortcutRetries 30 blocked +1 blocked
    Sleep 200
    Goto retry
  mismatch:
    ; Do not treat a momentary shell rewrite as a permanent user edit.
    ; Persistent differing bytes always remain untouched.
    IntOp $ShortcutMismatchCount $ShortcutMismatchCount + 1
    IntCmp $ShortcutMismatchCount 3 changed +1 changed
    StrCpy $ShortcutReason "shortcut fingerprint differs; checking again"
    Goto wait_retry
  changed:
    DetailPrint "Preserving modified or replaced shortcut: $ShortcutPath"
    Goto done
  removed:
    DetailPrint "Owned shortcut removed: $ShortcutPath"
    Goto done
  blocked:
    ; Fixed per-version registry diagnostic, not a caller-controlled log
    ; path. Hosted tests can retrieve this even for a silent uninstaller.
    WriteRegStr HKCU "${RD_KEY}" "ShortcutCleanupFailure" "$ShortcutPath: $ShortcutReason after $ShortcutRetries attempts"
    IfSilent +2
    MessageBox MB_OK|MB_ICONSTOP "Could not safely remove the registered RadarDesk shortcut. Close Explorer windows and retry. The installed version and its registration were retained."
    SetErrorLevel 7
    Abort
  done:
FunctionEnd

!macro DeleteOwnedShortcut FOLDER PATH FIELD
  StrCpy $ShortcutPath "${PATH}"
  ; Derive the parent from the exact full path checked against registration.
  ${GetParent} "$ShortcutPath" $ShortcutFolder
  ReadRegStr $ShortcutRegisteredPath HKCU "${RD_KEY}" "${FIELD}Path"
  ReadRegStr $ShortcutHash HKCU "${RD_KEY}" "${FIELD}Hash"
  Call un.RemoveOwnedShortcut
!macroend

Section "Uninstall"
  ; The confirmation page can be left open. Recheck ownership and ancestry
  ; again immediately before touching any payload, not only during startup.
  Call un.ValidateRegisteredTarget
  Call un.CheckRadarDeskStopped
  ; Inspect the exact registered links while their target executable still
  ; exists, before the shell can update tracking for a missing target.
  !insertmacro DeleteOwnedShortcut "$SMPROGRAMS\RadarDesk" "${RD_SHORTCUT}" StartShortcut
  !insertmacro DeleteOwnedShortcut "$DESKTOP" "${RD_DESKTOP}" DesktopShortcut
  ; Exactly the generated owned files, no recursive delete of any directory.
  !include "${UNINSTALL_INCLUDE}"
  ClearErrors
  Delete "$INSTDIR\installed.marker"
  IfErrors uninstall_failed
  Delete "$INSTDIR\Uninstall.exe"
  DeleteRegKey HKCU "${RD_KEY}"
  ; Leave the shared Start menu group intact for older versions.
  RMDir "$INSTDIR"
  ; Never remove a user-selected base or its possibly pre-existing container.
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
