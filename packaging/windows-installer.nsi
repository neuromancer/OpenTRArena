Unicode true
RequestExecutionLevel user
Name "OpenTRArena"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\OpenTRArena"
InstallDirRegKey HKCU "Software\OpenTRArena" "InstallDir"
Icon "${ICON}"
SetCompressor /SOLID lzma
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "OpenTRArena"
VIAddVersionKey "FileDescription" "OpenTRArena Installer"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "OpenTRArena contributors"

!include "MUI2.nsh"
!define MUI_ICON "${ICON}"
!define MUI_ABORTWARNING
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenTRArena"

Section
    SetOutPath "$INSTDIR"
    File /r "${PACKAGE_DIR}/payload/*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateShortcut "$SMPROGRAMS\OpenTRArena.lnk" "$INSTDIR\rampage.exe"
    WriteRegStr HKCU "Software\OpenTRArena" "InstallDir" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "OpenTRArena"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\rampage.exe"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
SectionEnd

Section "Uninstall"
    !include "${PACKAGE_DIR}/uninstall-files.nsh"
    Delete "$SMPROGRAMS\OpenTRArena.lnk"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
    DeleteRegKey HKCU "Software\OpenTRArena"
SectionEnd
