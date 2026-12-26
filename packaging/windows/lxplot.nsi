; Windows installer for LXPlot, built on Linux with makensis (NSIS 3).
; bin/build-windows passes: -DVERSION=x.y.z -DSRCDIR=<deployed app folder> -DOUTFILE=<setup.exe>
Unicode true
SetCompressor /SOLID lzma

!ifndef VERSION | SRCDIR | OUTFILE
  !error "Run through bin/build-windows (VERSION, SRCDIR and OUTFILE are required)"
!endif

!define APPNAME   "LXPlot"
!define APPEXE    "LXPlot.exe"
!define UNINSTKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\LXPlot"

Name "${APPNAME}"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES64\${APPNAME}"
InstallDirRegKey HKLM "${UNINSTKEY}" "InstallLocation"
RequestExecutionLevel admin
BrandingText "${APPNAME} ${VERSION}"

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APPNAME}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "${APPNAME} Setup"
VIAddVersionKey "LegalCopyright" "See LICENSE"

!include "MUI2.nsh"
!include "x64.nsh"
!include "LogicLib.nsh"

!define MUI_ICON   "${__FILEDIR__}\lxplot.ico"
!define MUI_UNICON "${__FILEDIR__}\lxplot.ico"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APPEXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Start ${APPNAME}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_ICONSTOP "${APPNAME} requires 64-bit Windows."
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext all
FunctionEnd

Function un.onInit
  SetRegView 64
  SetShellVarContext all
FunctionEnd

Section "${APPNAME}" SecApp
  SectionIn RO
  ; Replace an older version cleanly (Qt plugin and QML files change between releases).
  ${If} ${FileExists} "$INSTDIR\${APPEXE}"
    RMDir /r "$INSTDIR"
  ${EndIf}
  SetOutPath "$INSTDIR"
  File /r "${SRCDIR}\*.*"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateShortCut "$SMPROGRAMS\${APPNAME}.lnk" "$INSTDIR\${APPEXE}"

  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayName" "${APPNAME}"
  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr   HKLM "${UNINSTKEY}" "DisplayIcon" "$INSTDIR\${APPEXE}"
  WriteRegStr   HKLM "${UNINSTKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr   HKLM "${UNINSTKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr   HKLM "${UNINSTKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoModify" 1
  WriteRegDWORD HKLM "${UNINSTKEY}" "NoRepair" 1
SectionEnd

Section "Open .lxplot plans with LXPlot" SecAssoc
  WriteRegStr HKLM "Software\Classes\.lxplot" "" "LXPlot.Plan"
  ; Plans from when the app was called LXCAD.
  WriteRegStr HKLM "Software\Classes\.lxcad" "" "LXPlot.Plan"
  WriteRegStr HKLM "Software\Classes\LXPlot.Plan" "" "LXPlot plan"
  WriteRegStr HKLM "Software\Classes\LXPlot.Plan\DefaultIcon" "" "$INSTDIR\${APPEXE},0"
  WriteRegStr HKLM "Software\Classes\LXPlot.Plan\shell\open\command" "" '"$INSTDIR\${APPEXE}" "%1"'
SectionEnd

Section "Desktop shortcut" SecDesktop
  CreateShortCut "$DESKTOP\${APPNAME}.lnk" "$INSTDIR\${APPEXE}"
SectionEnd

Section "Uninstall"
  Delete "$SMPROGRAMS\${APPNAME}.lnk"
  Delete "$DESKTOP\${APPNAME}.lnk"
  ReadRegStr $0 HKLM "Software\Classes\.lxplot" ""
  ${If} $0 == "LXPlot.Plan"
    DeleteRegKey HKLM "Software\Classes\.lxplot"
  ${EndIf}
  ReadRegStr $0 HKLM "Software\Classes\.lxcad" ""
  ${If} $0 == "LXPlot.Plan"
    DeleteRegKey HKLM "Software\Classes\.lxcad"
  ${EndIf}
  DeleteRegKey HKLM "Software\Classes\LXPlot.Plan"
  DeleteRegKey HKLM "${UNINSTKEY}"
  ; Only wipe the folder if it really is ours.
  ${If} ${FileExists} "$INSTDIR\${APPEXE}"
    RMDir /r "$INSTDIR"
  ${EndIf}
SectionEnd
