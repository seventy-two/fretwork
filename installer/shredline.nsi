; Shredline's Windows installer, for one user (no administrator needed):
; the exe in %LOCALAPPDATA%\Programs\shredline, a Start Menu shortcut, "open
; with" for Guitar Pro files (and the default for those no other app has
; claimed), and an entry in Installed apps to remove it. Settings in
; %APPDATA%\shredline are left alone, installing or removing.
;
; Built by tools/release.sh: makensis -DVERSION=1.0.0 -DEXE=path\shredline.exe
; -DOUT=shredline-1.0.0-setup.exe installer/shredline.nsi

!ifndef VERSION
  !define VERSION "0.0.0"
!endif
!ifndef EXE
  !define EXE "..\build\shredline.exe"
!endif
!ifndef OUT
  !define OUT "shredline-${VERSION}-setup.exe"
!endif

!include "MUI2.nsh"

Name "Shredline"
OutFile "${OUT}"
Unicode True
RequestExecutionLevel user
InstallDir "$LOCALAPPDATA\Programs\shredline"
SetCompressor /SOLID lzma
BrandingText "Shredline ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "Shredline"
VIAddVersionKey "FileDescription" "Shredline installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"

!define MUI_ICON "..\src\app.ico"
!define MUI_UNICON "..\src\app.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\shredline.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Shredline"

!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!define CLASSES "Software\Classes"
!define UNINST "Software\Microsoft\Windows\CurrentVersion\Uninstall\Shredline"

; Guitar Pro files open with Shredline; it's their default only where
; nothing else is.
!macro Associate EXT
  WriteRegBin HKCU "${CLASSES}\${EXT}\OpenWithProgids" "Shredline.Tab" ""
  WriteRegStr HKCU "${CLASSES}\Applications\shredline.exe\SupportedTypes" "${EXT}" ""
  ReadRegStr $0 HKCU "${CLASSES}\${EXT}" ""
  StrCmp $0 "" 0 +2
    WriteRegStr HKCU "${CLASSES}\${EXT}" "" "Shredline.Tab"
!macroend

!macro Unassociate EXT
  DeleteRegValue HKCU "${CLASSES}\${EXT}\OpenWithProgids" "Shredline.Tab"
  ReadRegStr $0 HKCU "${CLASSES}\${EXT}" ""
  StrCmp $0 "Shredline.Tab" 0 +2
    DeleteRegValue HKCU "${CLASSES}\${EXT}" ""
  DeleteRegKey /ifempty HKCU "${CLASSES}\${EXT}\OpenWithProgids"
  DeleteRegKey /ifempty HKCU "${CLASSES}\${EXT}"
!macroend

; Shredline was called Fretwork: an install under that name goes, and
; the file types it had pass to Shredline.
!macro UnassociateOld EXT
  DeleteRegValue HKCU "${CLASSES}\${EXT}\OpenWithProgids" "Fretwork.Tab"
  ReadRegStr $0 HKCU "${CLASSES}\${EXT}" ""
  StrCmp $0 "Fretwork.Tab" 0 +2
    DeleteRegValue HKCU "${CLASSES}\${EXT}" ""
!macroend

Function RemoveFretwork
  StrCpy $1 "$LOCALAPPDATA\Programs\fretwork"
  Delete "$1\fretwork.exe"
  Delete "$1\fretwork.exe.old"
  Delete "$1\uninstall.exe"
  RMDir "$1"
  Delete "$SMPROGRAMS\Fretwork.lnk"
  !insertmacro UnassociateOld ".gp"
  !insertmacro UnassociateOld ".gp3"
  !insertmacro UnassociateOld ".gp4"
  !insertmacro UnassociateOld ".gp5"
  !insertmacro UnassociateOld ".gpx"
  DeleteRegKey HKCU "${CLASSES}\Fretwork.Tab"
  DeleteRegKey HKCU "${CLASSES}\Applications\fretwork.exe"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Fretwork"
FunctionEnd

Section "Shredline"
  Call RemoveFretwork
  SetOutPath "$INSTDIR"
  ; A running Shredline holds its exe: File asks to retry until it's closed.
  File "/oname=shredline.exe" "${EXE}"
  ; The licences of the fonts and the Wwise codebooks built into it.
  File "/oname=bravura-OFL.txt" "..\res\bravura-OFL.txt"
  File "/oname=chakrapetch-OFL.txt" "..\res\chakrapetch-OFL.txt"
  File "/oname=ww2ogg-COPYING.txt" "..\res\ww2ogg-COPYING"
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateShortcut "$SMPROGRAMS\Shredline.lnk" "$INSTDIR\shredline.exe" "" "$INSTDIR\shredline.exe" 0 SW_SHOWNORMAL "" "All-in-one music reader for learning songs"

  WriteRegStr HKCU "${CLASSES}\Shredline.Tab" "" "Guitar Pro tab"
  WriteRegStr HKCU "${CLASSES}\Shredline.Tab\DefaultIcon" "" '"$INSTDIR\shredline.exe",0'
  WriteRegStr HKCU "${CLASSES}\Shredline.Tab\shell\open\command" "" '"$INSTDIR\shredline.exe" "%1"'
  WriteRegStr HKCU "${CLASSES}\Applications\shredline.exe" "FriendlyAppName" "Shredline"
  WriteRegStr HKCU "${CLASSES}\Applications\shredline.exe\shell\open\command" "" '"$INSTDIR\shredline.exe" "%1"'
  !insertmacro Associate ".gp"
  !insertmacro Associate ".gp3"
  !insertmacro Associate ".gp4"
  !insertmacro Associate ".gp5"
  !insertmacro Associate ".gpx"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'

  WriteRegStr HKCU "${UNINST}" "DisplayName" "Shredline"
  WriteRegStr HKCU "${UNINST}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNINST}" "Publisher" "seventy-two"
  WriteRegStr HKCU "${UNINST}" "DisplayIcon" '"$INSTDIR\shredline.exe",0'
  WriteRegStr HKCU "${UNINST}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${UNINST}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegStr HKCU "${UNINST}" "URLInfoAbout" "https://github.com/seventy-two/shredline"
  WriteRegDWORD HKCU "${UNINST}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST}" "NoRepair" 1
SectionEnd

Section "Uninstall"
  Delete "$INSTDIR\shredline.exe"
  Delete "$INSTDIR\shredline.exe.old"
  Delete "$INSTDIR\uninstall.exe"
  Delete "$INSTDIR\bravura-OFL.txt"
  Delete "$INSTDIR\chakrapetch-OFL.txt"
  Delete "$INSTDIR\ww2ogg-COPYING.txt"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Shredline.lnk"
  !insertmacro Unassociate ".gp"
  !insertmacro Unassociate ".gp3"
  !insertmacro Unassociate ".gp4"
  !insertmacro Unassociate ".gp5"
  !insertmacro Unassociate ".gpx"
  DeleteRegKey HKCU "${CLASSES}\Shredline.Tab"
  DeleteRegKey HKCU "${CLASSES}\Applications\shredline.exe"
  DeleteRegKey HKCU "${UNINST}"
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
