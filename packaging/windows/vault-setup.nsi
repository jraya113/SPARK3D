; The Windows installer of Spark Vault, the program of its own. See common.nsh.

!define APP "Spark Vault"
!define PROGRAM "SparkVault.exe"
!define ABOUT "Spark Vault keeps the files of Spark Designer and work instructions in a vault, with every version."
!include "common.nsh"

!macro WaitUntilClosed FOLDER
    !insertmacro WaitForProgram "${FOLDER}" "${PROGRAM}" MB_RETRYCANCEL \
        "Spark Vault is open. Close it and choose Retry." IDCANCEL IDRETRY
    ; It goes on for a while after Spark Vault is closed, or all the time when other computers use it.
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-pdm-server.exe" MB_YESNO \
        "The server of a vault is running on this computer. Stop it now?$\r$\n$\r$\nThe files in the vault stay. If other computers use this vault, they lose the connection until the server is started again." IDNO IDYES
!macroend

Section "Spark Vault" SectionProgram
    SectionIn RO
    SetShellVarContext current
    !insertmacro PutFiles
    !insertmacro ListForUninstalling
    Call TellWindows
    Call GetRuntime
SectionEnd

!insertmacro DesktopShortcutAndStart

Section "Uninstall"
    SetShellVarContext current
    !insertmacro WaitUntilClosed "$INSTDIR"
    !insertmacro RemoveFiles
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
    Call un.TellWindows
SectionEnd
