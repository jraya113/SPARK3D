; The Windows installer. scripts/make_installer.py passes the definitions and runs NSIS.
;
; It installs for the person who starts it, so it needs no administrator rights. Microsoft's Visual
; C++ runtime is not inside, because the GPL may not allow shipping it with the program. When it is
; missing, the installer offers to get it from Microsoft.
;
; Without windows, for example for tests: setup.exe /S /D=C:\some\folder

Unicode true
ManifestDPIAware true
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 32

!include "MUI2.nsh"
!include "Sections.nsh"
!include "WinVer.nsh"
!include "x64.nsh"

!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\SPARK3D"
!define CLASSES "Software\Classes"
!define RUNTIME_KEY "SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64"
!define RUNTIME_URL "https://aka.ms/vc14/vc_redist.x64.exe"
!define RUNTIME_PAGE "https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist"

Name "SPARK3D"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\SPARK3D"
InstallDirRegKey HKCU "${UNINSTALL_KEY}" "InstallLocation"
BrandingText "SPARK3D ${VERSION}"
ShowInstDetails nevershow
ShowUninstDetails nevershow

VIProductVersion "${FILE_VERSION}"
VIAddVersionKey "ProductName" "SPARK3D"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "FileDescription" "SPARK3D Setup"
VIAddVersionKey "LegalCopyright" "GPL-3.0-only"

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_WELCOMEFINISHPAGE_BITMAP "${SIDE_PICTURE}"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Install SPARK3D ${VERSION}"
!define MUI_WELCOMEPAGE_TEXT "SPARK3D is a program for 3D design, simulation and drawings. It is free software under the GNU General Public License, version 3.$\r$\n$\r$\nAn earlier version is replaced. Your own files and settings stay.$\r$\n$\r$\nClose SPARK3D before you go on."
!define MUI_COMPONENTSPAGE_NODESC
!define MUI_FINISHPAGE_NOAUTOCLOSE
!define MUI_FINISHPAGE_RUN "$INSTDIR\SPARK3D.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start SPARK3D"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!define MUI_PAGE_CUSTOMFUNCTION_LEAVE CheckFolder
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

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
        MessageBox ${TYPE}|MB_ICONEXCLAMATION "${TEXT}" /SD ${DEFAULT} ${GO_ON} +3
        SetErrorLevel 2
        Quit
        ${If} ${GO_ON} == IDYES
            ; It has no window that could be closed. Its database survives being stopped at any time.
            nsExec::Exec '"$SYSDIR\taskkill.exe" /F /IM "${PROGRAM}"'
            Pop $0
            Sleep 1000
        ${EndIf}
    ${Loop}
!macroend

!macro WaitUntilClosed FOLDER
    !insertmacro WaitForProgram "${FOLDER}" "SPARK3D.exe" MB_RETRYCANCEL \
        "SPARK3D is open. Save your work, close it, and choose Retry." IDCANCEL IDRETRY
    ; The programs that SPARK3D starts for its calculations.
    !define /redef HELPER_TEXT "SPARK3D is still calculating. Wait until it is done and choose Retry."
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-circuit.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-aerodynamics.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-dwg.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-bim.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    ; It goes on for a while after SPARK3D is closed, or all the time when other computers use it.
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-pdm-server.exe" MB_YESNO \
        "The server of a SPARK3D vault is running on this computer. Stop it now?$\r$\n$\r$\nThe files in the vault stay. If other computers use this vault, they lose the connection until the server is started again." IDNO IDYES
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

Section "SPARK3D" SectionProgram
    SectionIn RO
    SetShellVarContext current

    ReadRegStr $1 HKCU "${UNINSTALL_KEY}" "InstallLocation"
    ${If} $1 != ""
    ${AndIf} ${FileExists} "$1\Uninstall.exe"
        !insertmacro WaitUntilClosed "$1"
        DetailPrint "Removing the earlier version"
        ExecWait '"$1\Uninstall.exe" /S _?=$1' $2
        ${If} $2 != 0
            MessageBox MB_OK|MB_ICONSTOP "The earlier version in $1 could not be removed. Uninstall it in the Windows settings, then start this setup again." /SD IDOK
            SetErrorLevel 2
            Quit
        ${EndIf}
        Delete "$1\Uninstall.exe" ; It cannot delete itself when it runs in its own folder.
        RMDir "$1"
    ${EndIf}
    !insertmacro WaitUntilClosed "$INSTDIR"

    SetOutPath "$INSTDIR"
    File /r "${SOURCE}\*"
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateShortCut "$SMPROGRAMS\SPARK3D.lnk" "$INSTDIR\SPARK3D.exe"

    ; A double-click on a SPARK3D document or presentation opens it.
    !macro AddFileType EXTENSION CLASS NAME
        WriteRegStr HKCU "${CLASSES}\${CLASS}" "" "${NAME}"
        WriteRegStr HKCU "${CLASSES}\${CLASS}\DefaultIcon" "" "$INSTDIR\SPARK3D.exe,0"
        WriteRegStr HKCU "${CLASSES}\${CLASS}\shell\open\command" "" '"$INSTDIR\SPARK3D.exe" "%1"'
        WriteRegStr HKCU "${CLASSES}\.${EXTENSION}" "" "${CLASS}"
        WriteRegStr HKCU "${CLASSES}\.${EXTENSION}\OpenWithProgids" "${CLASS}" ""
    !macroend
    !insertmacro AddFileType "SPARK" "SPARK3D.Document" "SPARK3D Document"
    ; The endings of older versions
    !insertmacro AddFileType "SPARKS" "SPARK3D.Assembly" "SPARK3D Assembly"
    !insertmacro AddFileType "SPARKD" "SPARK3D.Drawing" "SPARK3D Drawing"
    !insertmacro AddFileType "SPARKP" "SPARK3D.Presentation" "SPARK3D Presentation"
    !insertmacro AddFileType "spark3d" "SPARK3D.Document" "SPARK3D Document"
    !insertmacro AddFileType "spark3dshow" "SPARK3D.Presentation" "SPARK3D Presentation"
    !insertmacro AddFileType "spark3ddraw" "SPARK3D.Drawing" "SPARK3D Drawing"
    ; "Open with" offers SPARK3D for the files of other programs, which keep their own program.
    WriteRegStr HKCU "${CLASSES}\Applications\SPARK3D.exe" "FriendlyAppName" "SPARK3D"
    WriteRegStr HKCU "${CLASSES}\Applications\SPARK3D.exe\shell\open\command" "" '"$INSTDIR\SPARK3D.exe" "%1"'
    !macro OfferFor EXTENSION
        WriteRegStr HKCU "${CLASSES}\Applications\SPARK3D.exe\SupportedTypes" ".${EXTENSION}" ""
    !macroend
    !insertmacro OfferFor "SPARK"
    !insertmacro OfferFor "SPARKS"
    !insertmacro OfferFor "SPARKD"
    !insertmacro OfferFor "SPARKP"
    !insertmacro OfferFor "spark3d"
    !insertmacro OfferFor "spark3dshow"
    !insertmacro OfferFor "spark3ddraw"
    !insertmacro OfferFor "step"
    !insertmacro OfferFor "stp"
    !insertmacro OfferFor "iges"
    !insertmacro OfferFor "igs"
    !insertmacro OfferFor "brep"
    !insertmacro OfferFor "stl"
    !insertmacro OfferFor "3mf"
    !insertmacro OfferFor "obj"
    !insertmacro OfferFor "ply"
    !insertmacro OfferFor "gltf"
    !insertmacro OfferFor "glb"
    !insertmacro OfferFor "ork"

    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "SPARK3D"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\SPARK3D.exe,0"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "SPARK3D"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" ${SIZE_KB}
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1
    Call TellWindows
    Call GetRuntime
SectionEnd

Section "Shortcut on the desktop" SectionDesktop
    SetShellVarContext current
    CreateShortCut "$DESKTOP\SPARK3D.lnk" "$INSTDIR\SPARK3D.exe"
SectionEnd

Function .onInit
    ${IfNot} ${RunningX64}
    ${OrIfNot} ${AtLeastWin10}
        MessageBox MB_OK|MB_ICONSTOP "SPARK3D needs a 64-bit version of Windows 10 or 11." /SD IDOK
        SetErrorLevel 3
        Quit
    ${EndIf}
    ; An update keeps the choice about the desktop shortcut.
    ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "InstallLocation"
    ${If} $0 != ""
    ${AndIfNot} ${FileExists} "$DESKTOP\SPARK3D.lnk"
        !insertmacro UnselectSection ${SectionDesktop}
    ${EndIf}
FunctionEnd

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
    MessageBox MB_YESNO|MB_ICONQUESTION "SPARK3D needs the free Visual C++ runtime from Microsoft, which is missing or too old on this computer.$\r$\n$\r$\nDownload it from Microsoft (about 20 MB) and install it now? Windows will ask for permission." /SD IDNO IDYES download
    ${IfNot} ${Silent}
        MessageBox MB_OK|MB_ICONINFORMATION "SPARK3D will not start until the runtime is installed. You can get it later from this page:$\r$\n$\r$\n${RUNTIME_PAGE}"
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
        MessageBox MB_YESNO|MB_ICONEXCLAMATION "The runtime was not installed, so SPARK3D will not start yet.$\r$\n$\r$\nOpen Microsoft's page to install it yourself? Choose the X64 file there." /SD IDNO IDNO +2
        ExecShell "open" "${RUNTIME_PAGE}"
    ${ElseIf} $1 == 3010
        SetRebootFlag true
    ${EndIf}
FunctionEnd

Section "Uninstall"
    SetShellVarContext current
    !insertmacro WaitUntilClosed "$INSTDIR"

    ; Only the files that came with this version, so nothing of the user is lost.
    !include "${UNINSTALL_LIST}"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"

    Delete "$SMPROGRAMS\SPARK3D.lnk"
    Delete "$DESKTOP\SPARK3D.lnk"

    DeleteRegKey HKCU "${CLASSES}\Applications\SPARK3D.exe"
    !macro RemoveFileType EXTENSION CLASS
        DeleteRegKey HKCU "${CLASSES}\${CLASS}"
        DeleteRegValue HKCU "${CLASSES}\.${EXTENSION}\OpenWithProgids" "${CLASS}"
        ReadRegStr $0 HKCU "${CLASSES}\.${EXTENSION}" ""
        ${If} $0 == "${CLASS}"
            DeleteRegValue HKCU "${CLASSES}\.${EXTENSION}" ""
        ${EndIf}
        DeleteRegKey /ifempty HKCU "${CLASSES}\.${EXTENSION}\OpenWithProgids"
        DeleteRegKey /ifempty HKCU "${CLASSES}\.${EXTENSION}"
    !macroend
    !insertmacro RemoveFileType "SPARK" "SPARK3D.Document"
    !insertmacro RemoveFileType "SPARKS" "SPARK3D.Assembly"
    !insertmacro RemoveFileType "SPARKD" "SPARK3D.Drawing"
    !insertmacro RemoveFileType "SPARKP" "SPARK3D.Presentation"
    !insertmacro RemoveFileType "spark3d" "SPARK3D.Document"
    !insertmacro RemoveFileType "spark3dshow" "SPARK3D.Presentation"
    !insertmacro RemoveFileType "spark3ddraw" "SPARK3D.Drawing"
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
    Call un.TellWindows
SectionEnd
