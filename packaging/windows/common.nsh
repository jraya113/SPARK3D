; What the installers of Spark Designer and of Spark Vault share. Before this file, they define
;   APP      the name of the program
;   PROGRAM  its file
;   OLD_APP, OLD_PROGRAM  only for a program that had another name before
;   ABOUT    a sentence that says what it is
;   PUBLISHER  who made it, for the list of installed apps, when that is somebody else than for Spark Designer
;   PACKED_ONE_BY_ONE  only for a program with more than 2 GB of files
;   APART    only for files that have a section of their own: what File needs to leave them out
; and the macro WaitUntilClosed, and OnStart if there is something to do before the first page. scripts/make_installer.py passes the other definitions and runs NSIS.
;
; They install for the person who starts them, so they need no administrator rights. Microsoft's Visual
; C++ runtime is not inside, because the GPL may not allow shipping it with the program. When it is
; missing, the installer offers to get it from Microsoft.
;
; Without windows, for example for tests: setup.exe /S /D=C:\some\folder
; With /S /UPDATE, it waits until the program has ended, and starts the new one. The program updates itself with that.

Unicode true
ManifestDPIAware true
RequestExecutionLevel user
!ifdef PACKED_ONE_BY_ONE
    SetCompressor lzma ; NSIS cannot keep more than 2 GB in one piece.
!else
    SetCompressor /SOLID lzma
!endif
!ifndef PUBLISHER
    !define PUBLISHER "Spark Designer contributors"
!endif
!ifndef APART
    !define APART ""
!endif
SetCompressorDictSize 32

!include "FileFunc.nsh"
!include "MUI2.nsh"
!include "Sections.nsh"
!include "WinVer.nsh"
!include "x64.nsh"

!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP}"
!ifdef OLD_APP
    !define OLD_UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${OLD_APP}"
!endif
!define CLASSES "Software\Classes"
!define RUNTIME_KEY "SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64"
!define RUNTIME_URL "https://aka.ms/vc14/vc_redist.x64.exe"
!define RUNTIME_PAGE "https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist"

Name "${APP}"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\${APP}"
InstallDirRegKey HKCU "${UNINSTALL_KEY}" "InstallLocation"
Var IsUpdate ; 1 with /UPDATE

BrandingText "${APP} ${VERSION}"
ShowInstDetails nevershow
ShowUninstDetails nevershow

VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "${APP}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "${APP} Setup for Windows on Intel or AMD, 64-bit (x64)"
VIAddVersionKey "LegalCopyright" "GPL-3.0-only"

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${SIDE_PICTURE}"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Install ${APP} ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "${ABOUT} It is free software under the GNU General Public License, version 3.$\r$\n$\r$\nThis setup is for Windows 10 or 11 on a computer with a 64-bit processor from Intel or AMD (x64).$\r$\n$\r$\nAn earlier version is replaced. Your own files and settings stay.$\r$\n$\r$\nClose ${APP} before you go on."
!define MUI_COMPONENTSPAGE_NODESC
!define MUI_FINISHPAGE_NOAUTOCLOSE
!define MUI_FINISHPAGE_RUN "$INSTDIR\${PROGRAM}"
!define MUI_FINISHPAGE_RUN_TEXT "Start ${APP}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CheckFolder
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; Whatever happened, the person gets the program back. It says itself whether it is the new one.
!macro StartAfterUpdate
    !ifndef __UNINSTALL__
        ${If} $IsUpdate == 1
        ${AndIf} ${FileExists} "$INSTDIR\${PROGRAM}"
            Exec '"$INSTDIR\${PROGRAM}"'
        !ifdef OLD_APP
        ${ElseIf} $IsUpdate == 1
        ${AndIf} ${FileExists} "$INSTDIR\${OLD_PROGRAM}"
            Exec '"$INSTDIR\${OLD_PROGRAM}"'
        !endif
        ${EndIf}
    !endif
!macroend

; Goes on only when no program in this folder is running: Windows does not let anyone write to a
; running program.
!macro WaitForProgram FOLDER PROGRAM TYPE TEXT DEFAULT GO_ON
    ${Do}
        ${IfNot} ${FileExists} "${FOLDER}\${PROGRAM}"
            ${ExitDo}
        ${EndIf}
        ClearErrors
        FileOpen $0 "${FOLDER}\${PROGRAM}" a
        ${IfNot} ${Errors}
            FileClose $0
            ${ExitDo}
        ${EndIf}
        !define /redef GO_ON_LABEL go_on_${__COUNTER__}
        MessageBox ${TYPE}|MB_ICONEXCLAMATION "${TEXT}" /SD ${DEFAULT} ${GO_ON} ${GO_ON_LABEL}
        !insertmacro StartAfterUpdate
        SetErrorLevel 2
        Quit
        ${GO_ON_LABEL}:
        ${If} ${GO_ON} == IDYES
            ; It has no window that could be closed. Its database survives being stopped at any time.
            nsExec::Exec '"$SYSDIR\taskkill.exe" /F /IM "${PROGRAM}"'
            Pop $0
            Sleep 1000
        ${EndIf}
    ${Loop}
!macroend

Function CheckFolder
    ClearErrors
    CreateDirectory "$INSTDIR"
    GetTempFileName $0 "$INSTDIR"
    ${If} ${Errors}
        MessageBox MB_OK|MB_ICONEXCLAMATION "You are not allowed to write to this folder. Choose another one, for example in your own user folder."
        Abort
    ${EndIf}
    Delete $0
    RMDir "$INSTDIR" ; Only when it is empty.
FunctionEnd

!macro RemoveEarlier KEY
    ReadRegStr $1 HKCU "${KEY}" "InstallLocation"
    ${If} $1 != ""
    ${AndIf} ${FileExists} "$1\Uninstall.exe"
        !insertmacro WaitUntilClosed "$1"
        DetailPrint "Removing the earlier version"
        ExecWait '"$1\Uninstall.exe" /S _?=$1' $2
        ${If} $2 != 0
            MessageBox MB_OK|MB_ICONSTOP "The earlier version in $1 could not be removed. Uninstall it in the Windows settings, then start this setup again." /SD IDOK
            !insertmacro StartAfterUpdate
            SetErrorLevel 2
            Quit
        ${EndIf}
        Delete "$1\Uninstall.exe" ; It cannot delete itself when it runs in its own folder.
        RMDir "$1"
    ${EndIf}
!macroend

; In the section with the program: removes an earlier version and puts this one in its place.
!macro PutFiles
    !insertmacro RemoveEarlier "${UNINSTALL_KEY}"
    !ifdef OLD_APP
        !insertmacro RemoveEarlier "${OLD_UNINSTALL_KEY}"
        DeleteRegKey HKCU "${OLD_UNINSTALL_KEY}" ; Also when its files were gone already.
    !endif
    !insertmacro WaitUntilClosed "$INSTDIR"

    SetOutPath "$INSTDIR"
    File /r ${APART} "${SOURCE}\*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateShortCut "$SMPROGRAMS\${APP}.lnk" "$INSTDIR\${PROGRAM}"
!macroend

; "Installed apps" in the Windows settings
!macro ListForUninstalling
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${APP}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${PROGRAM},0"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "${PUBLISHER}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" ${SIZE_KB}
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
!macroend

; In the section "Uninstall"
!macro RemoveFiles
    ; Only the files that came with this version, so nothing of the user is lost.
    !include "${UNINSTALL_LIST}"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"

    Delete "$SMPROGRAMS\${APP}.lnk"
    Delete "$DESKTOP\${APP}.lnk"
!macroend

!macro WaitForEnd PROGRAM
    ${For} $2 1 120
        ${IfNot} ${FileExists} "$INSTDIR\${PROGRAM}"
            ${Break}
        ${EndIf}
        ClearErrors
        FileOpen $1 "$INSTDIR\${PROGRAM}" a
        ${IfNot} ${Errors}
            FileClose $1
            ${Break}
        ${EndIf}
        Sleep 500
    ${Next}
!macroend

; After the section with the program
!macro DesktopShortcutAndStart
Section "Shortcut on the desktop" SectionDesktop
    SetShellVarContext current
    CreateShortCut "$DESKTOP\${APP}.lnk" "$INSTDIR\${PROGRAM}"
SectionEnd

Function .onInit
    ${IfNot} ${RunningX64}
    ${OrIfNot} ${AtLeastWin10}
        MessageBox MB_OK|MB_ICONSTOP "${APP} needs a 64-bit version of Windows 10 or 11 and a 64-bit processor from Intel or AMD (x64)." /SD IDOK
        SetErrorLevel 3
        Quit
    ${EndIf}
    ; An update keeps the choice about the desktop shortcut.
    ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "InstallLocation"
    ${If} $0 != ""
    ${AndIfNot} ${FileExists} "$DESKTOP\${APP}.lnk"
        !insertmacro UnselectSection ${SectionDesktop}
    ${EndIf}
    !ifdef OLD_APP
        ReadRegStr $1 HKCU "${OLD_UNINSTALL_KEY}" "InstallLocation"
        ${If} $0 == ""
        ${AndIf} $1 != ""
            ${IfNot} ${FileExists} "$DESKTOP\${OLD_APP}.lnk"
                !insertmacro UnselectSection ${SectionDesktop}
            ${EndIf}
            ; It stays in its folder, because tasks of Windows may start the server of a vault from there.
            ${If} $INSTDIR == "$LOCALAPPDATA\Programs\${APP}"
                StrCpy $INSTDIR $1
            ${EndIf}
        ${EndIf}
    !endif
    !ifmacrodef OnStart
        !insertmacro OnStart
    !endif

    StrCpy $IsUpdate 0
    ${GetParameters} $0
    ClearErrors
    ${GetOptions} $0 "/UPDATE" $1
    ${IfNot} ${Errors}
        StrCpy $IsUpdate 1
        ; Up to a minute, because saving the settings and ending the calculations can take a while.
        !insertmacro WaitForEnd "${PROGRAM}"
        !ifdef OLD_APP
            !insertmacro WaitForEnd "${OLD_PROGRAM}"
        !endif
    ${EndIf}
FunctionEnd

Function .onInstSuccess
    !insertmacro StartAfterUpdate
FunctionEnd
!macroend

; Shows new and removed file types at once.
!macro TellWindowsFunction PREFIX
Function ${PREFIX}TellWindows
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
FunctionEnd
!macroend
!insertmacro TellWindowsFunction ""
!insertmacro TellWindowsFunction "un."

; Sets $0 to 1 when a runtime is installed that is as new as the compiler, otherwise to 0.
Function HasRuntime
    SetRegView 64
    ReadRegDWORD $1 HKLM "${RUNTIME_KEY}" "Installed"
    ReadRegDWORD $2 HKLM "${RUNTIME_KEY}" "Minor"
    SetRegView 32
    StrCpy $0 0
    ${If} $1 == 1
    ${AndIf} $2 >= ${RUNTIME_MINOR}
        StrCpy $0 1
    ${EndIf}
FunctionEnd

Function GetRuntime
    Call HasRuntime
    ${If} $0 == 1
        Return
    ${EndIf}
    MessageBox MB_YESNO|MB_ICONQUESTION "${APP} needs the free Visual C++ runtime from Microsoft, which is missing or too old on this computer.$\r$\n$\r$\nDownload it from Microsoft (about 20 MB) and install it now? Windows will ask for permission." /SD IDNO IDYES download
    ${IfNot} ${Silent}
        MessageBox MB_OK|MB_ICONINFORMATION "${APP} will not start until the runtime is installed. You can get it later from this page:$\r$\n$\r$\n${RUNTIME_PAGE}"
    ${EndIf}
    Return

download:
    DetailPrint "Downloading the Visual C++ runtime from Microsoft"
    ; Part of Windows since 2018. Only encrypted connections, also when Microsoft forwards it.
    ${DisableX64FSRedirection}
    nsExec::ExecToLog '"$WINDIR\System32\curl.exe" --fail --silent --show-error --location --proto =https --proto-redir =https --connect-timeout 30 --output "$PLUGINSDIR\vc_redist.x64.exe" "${RUNTIME_URL}"'
    Pop $1
    ${EnableX64FSRedirection}
    ${If} $1 == 0
        DetailPrint "Installing the Visual C++ runtime"
        ClearErrors
        ExecWait '"$PLUGINSDIR\vc_redist.x64.exe" /install /passive /norestart' $1
        ${If} ${Errors}
            StrCpy $1 1
        ${EndIf}
    ${EndIf}
    ; 3010: installed, Windows wants a restart. 1638: a newer one is there already.
    ${If} $1 != 0
    ${AndIf} $1 != 3010
    ${AndIf} $1 != 1638
        MessageBox MB_YESNO|MB_ICONEXCLAMATION "The runtime was not installed, so ${APP} will not start yet.$\r$\n$\r$\nOpen Microsoft's page to install it yourself? Choose the X64 file there." /SD IDNO IDNO +2
        ExecShell "open" "${RUNTIME_PAGE}"
    ${ElseIf} $1 == 3010
        SetRebootFlag true
    ${EndIf}
FunctionEnd
