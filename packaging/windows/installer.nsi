; SPDX-FileCopyrightText: 2026 HomeLabineer and contributors
; SPDX-License-Identifier: GPL-3.0-or-later
; The Windows installer, made by build.sh. For the person who runs it, without administrator rights.
; reostation-...-setup.exe /S installs without asking anything.
Unicode true
Target amd64-unicode
ManifestDPIAware true
RequestExecutionLevel user
SetCompressor /SOLID lzma
!include MUI2.nsh
!include LogicLib.nsh
!include WinVer.nsh
!include FileFunc.nsh

!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\ReoStation"
!define RUN "Software\Microsoft\Windows\CurrentVersion\Run"
Name "ReoStation"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\ReoStation"
BrandingText "ReoStation ${VERSION}"
VIProductVersion "${VERSION}.0"
VIAddVersionKey ProductName "ReoStation"
VIAddVersionKey FileDescription "ReoStation Setup"
VIAddVersionKey CompanyName "HomeLabineer"
VIAddVersionKey LegalCopyright "Copyright 2026 HomeLabineer and contributors. GPL 3.0 or later"
VIAddVersionKey ProductVersion "${VERSION}"
VIAddVersionKey FileVersion "${VERSION}"

!define MUI_ICON "reostation.ico"
!define MUI_UNICON "reostation.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "side.bmp"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Install ReoStation ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "ReoStation shows your Reolink cameras and recorders.$\r$\n$\r$\nIt's installed for you only and needs no administrator rights. If you already have it, this updates it, and your settings stay.$\r$\n$\r$\nReoStation is free software under the GNU General Public License. It comes without any warranty, and it's not affiliated with Reolink."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "ReoStation is installed"
!define MUI_FINISHPAGE_TEXT "You'll find it in the Start menu."
!define MUI_FINISHPAGE_RUN "$INSTDIR\reostation.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Open ReoStation"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; While it runs, also in the tray, Windows lets nobody replace it.
!macro WaitUntilClosed
  ${Do}
    ${IfNot} ${FileExists} "$INSTDIR\reostation.exe"
      ${ExitDo}
    ${EndIf}
    ClearErrors
    FileOpen $0 "$INSTDIR\reostation.exe" a
    ${IfNot} ${Errors}
      FileClose $0
      ${ExitDo}
    ${EndIf}
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "ReoStation is still open. Quit it with Ctrl+Q, or with its icon near the clock, then click Retry." /SD IDCANCEL IDRETRY +3
    SetErrorLevel 2
    Abort
  ${Loop}
!macroend

Function .onInit
  ${IfNot} ${AtLeastWin10}
    MessageBox MB_OK|MB_ICONSTOP "ReoStation needs Windows 10 or 11." /SD IDOK
    SetErrorLevel 3
    Abort
  ${EndIf}
FunctionEnd

Section
  !insertmacro WaitUntilClosed
  ; The version before may have had files that this one doesn't.
  ${If} ${FileExists} "$INSTDIR\uninstall.exe"
    ExecWait '"$INSTDIR\uninstall.exe" /S /UPDATE _?=$INSTDIR'
  ${EndIf}
  SetOutPath "$INSTDIR"
  File /r "${APP}\*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortcut "$SMPROGRAMS\ReoStation.lnk" "$INSTDIR\reostation.exe"
  WriteRegStr HKCU "${KEY}" DisplayName "ReoStation"
  WriteRegStr HKCU "${KEY}" DisplayVersion "${VERSION}"
  WriteRegStr HKCU "${KEY}" DisplayIcon "$INSTDIR\reostation.exe"
  WriteRegStr HKCU "${KEY}" Publisher "HomeLabineer"
  WriteRegStr HKCU "${KEY}" URLInfoAbout "https://github.com/HomeLabineer/reostation"
  WriteRegStr HKCU "${KEY}" InstallLocation "$INSTDIR"
  WriteRegStr HKCU "${KEY}" UninstallString '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${KEY}" QuietUninstallString '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${KEY}" EstimatedSize ${SIZE}
  WriteRegDWORD HKCU "${KEY}" NoModify 1
  WriteRegDWORD HKCU "${KEY}" NoRepair 1
SectionEnd

Section Uninstall
  !insertmacro WaitUntilClosed
  !include "${REMOVE}"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  ${GetParameters} $1
  ClearErrors
  ${GetOptions} $1 "/UPDATE" $2
  ${If} ${Errors} ; gone for good: no start at sign-in either. Settings and clips stay
    Delete "$SMPROGRAMS\ReoStation.lnk"
    DeleteRegKey HKCU "${KEY}"
    ReadRegStr $3 HKCU "${RUN}" "ReoStation"
    ${If} $3 == '"$INSTDIR\reostation.exe" --hidden'
      DeleteRegValue HKCU "${RUN}" "ReoStation"
    ${EndIf}
  ${EndIf}
SectionEnd
