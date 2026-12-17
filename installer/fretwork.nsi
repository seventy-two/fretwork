; Fretwork's Windows installer, for one user (no administrator needed):
; the exe in %LOCALAPPDATA%\Programs\fretwork, a Start Menu shortcut, "open
; with" for Guitar Pro files (and the default for those no other app has
; claimed), and an entry in Installed apps to remove it. Settings in
; %APPDATA%\fretwork are left alone, installing or removing.
;
; Built by tools/release.sh: makensis -DVERSION=1.0.0 -DEXE=path\fretwork.exe
; -DOUT=fretwork-1.0.0-setup.exe installer/fretwork.nsi

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef EXE
  !define EXE "..\build\fretwork.exe"
!endif
!ifndef OUT
  !define OUT "fretwork-${VERSION}-setup.exe"
!endif

!include "MUI2.nsh"

Name "Fretwork"
OutFile "${OUT}"
Unicode True
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\fretwork"
SetCompressor /SOLID lzma
BrandingText "Fretwork ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "Fretwork"
VIAddVersionKey "FileDescription" "Fretwork installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"

!define MUI_ICON "..\src\app.ico"
!define MUI_UNICON "..\src\app.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\fretwork.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Fretwork"

!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!define CLASSES "Software\Classes"
!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fretwork"

; Guitar Pro files open with Fretwork; it's their default only where
; nothing else is.
!macro Associate EXT
  WriteRegBin HKCU "${CLASSES}\${EXT}\OpenWithProgids" "Fretwork.Tab" ""
  WriteRegStr HKCU "${CLASSES}\Applications\fretwork.exe\SupportedTypes" "${EXT}" ""
  ReadRegStr $0 HKCU "${CLASSES}\${EXT}" ""
  StrCmp $0 "" 0 +2
    WriteRegStr HKCU "${CLASSES}\${EXT}" "" "Fretwork.Tab"
!macroend

!macro Unassociate EXT
  DeleteRegValue HKCU "${CLASSES}\${EXT}\OpenWithProgids" "Fretwork.Tab"
  ReadRegStr $0 HKCU "${CLASSES}\${EXT}" ""
  StrCmp $0 "Fretwork.Tab" 0 +2
    DeleteRegValue HKCU "${CLASSES}\${EXT}" ""
  DeleteRegKey /ifempty HKCU "${CLASSES}\${EXT}\OpenWithProgids"
  DeleteRegKey /ifempty HKCU "${CLASSES}\${EXT}"
!macroend

Section "Fretwork"
  SetOutPath "$INSTDIR"
  ; A running Fretwork holds its exe: File asks to retry until it's closed.
  File "/oname=fretwork.exe" "${EXE}"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateShortcut "$SMPROGRAMS\Fretwork.lnk" "$INSTDIR\fretwork.exe" "" "$INSTDIR\fretwork.exe" 0 SW_SHOWNORMAL "" "Guitar Pro tab player"

  WriteRegStr HKCU "${CLASSES}\Fretwork.Tab" "" "Guitar Pro tab"
  WriteRegStr HKCU "${CLASSES}\Fretwork.Tab\DefaultIcon" "" '"$INSTDIR\fretwork.exe",0'
  WriteRegStr HKCU "${CLASSES}\Fretwork.Tab\shell\open\command" "" '"$INSTDIR\fretwork.exe" "%1"'
  WriteRegStr HKCU "${CLASSES}\Applications\fretwork.exe" "FriendlyAppName" "Fretwork"
  WriteRegStr HKCU "${CLASSES}\Applications\fretwork.exe\shell\open\command" "" '"$INSTDIR\fretwork.exe" "%1"'
  !insertmacro Associate ".gp"
  !insertmacro Associate ".gp3"
  !insertmacro Associate ".gp4"
  !insertmacro Associate ".gp5"
  !insertmacro Associate ".gpx"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'

  WriteRegStr HKCU "${UNINST}" "DisplayName" "Fretwork"
  WriteRegStr HKCU "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST}" "Publisher" "seventy-two"
  WriteRegStr HKCU "${UNINST}" "DisplayIcon" '"$INSTDIR\fretwork.exe",0'
  WriteRegStr HKCU "${UNINST}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINST}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegStr HKCU "${UNINST}" "URLInfoAbout" "https://github.com/seventy-two/fretwork"
  WriteRegDWORD HKCU "${UNINST}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  Delete "$INSTDIR\fretwork.exe"
  Delete "$INSTDIR\fretwork.exe.old"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Fretwork.lnk"
  !insertmacro Unassociate ".gp"
  !insertmacro Unassociate ".gp3"
  !insertmacro Unassociate ".gp4"
  !insertmacro Unassociate ".gp5"
  !insertmacro Unassociate ".gpx"
  DeleteRegKey HKCU "${CLASSES}\Fretwork.Tab"
  DeleteRegKey HKCU "${CLASSES}\Applications\fretwork.exe"
  DeleteRegKey HKCU "${UNINST}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
