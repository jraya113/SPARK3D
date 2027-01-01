; The Windows installer of SPARK3D. See common.nsh.

!define APP "SPARK3D"
!define PROGRAM "SPARK3D.exe"
!define ABOUT "SPARK3D is a program for 3D design, simulation and drawings."
!ifdef WITH_KICAD
    !define PACKED_ONE_BY_ONE
    !define APART '/x "kicad" /x "kicad-libraries"' ; toolchains\kicad, licenses\kicad, toolchains\kicad-libraries
!endif
!include "common.nsh"

!macro WaitUntilClosed FOLDER
    !insertmacro WaitForProgram "${FOLDER}" "SPARK3D.exe" MB_RETRYCANCEL \
        "SPARK3D is open. Save your work, close it, and choose Retry." IDCANCEL IDRETRY
    ; The programs that SPARK3D starts for its calculations.
    !define /redef HELPER_TEXT "SPARK3D is still calculating. Wait until it is done and choose Retry."
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-circuit.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-aerodynamics.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-dwg.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-bim.exe" MB_RETRYCANCEL "${HELPER_TEXT}" IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}\toolchains\kicad\bin" "kicad.exe" MB_RETRYCANCEL \
        "KiCad is open. Save your work, close it, and choose Retry." IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}\toolchains\kicad\bin" "eeschema.exe" MB_RETRYCANCEL \
        "KiCad is open. Save your work, close it, and choose Retry." IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}\toolchains\kicad\bin" "pcbnew.exe" MB_RETRYCANCEL \
        "KiCad is open. Save your work, close it, and choose Retry." IDCANCEL IDRETRY
    ; It goes on for a while after SPARK3D is closed, or all the time when other computers use it.
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-pdm-server.exe" MB_YESNO \
        "The server of a SPARK3D vault is running on this computer. Stop it now?$\r$\n$\r$\nThe files in the vault stay. If other computers use this vault, they lose the connection until the server is started again." IDNO IDYES
!macroend

Section "SPARK3D" SectionProgram
    SectionIn RO
    SetShellVarContext current

    !insertmacro PutFiles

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

    !insertmacro ListForUninstalling
    !ifdef WITH_KICAD
        WriteRegDWORD HKCU "${UNINSTALL_KEY}" "WithKicad" 0 ; Its section comes later.
    !endif
    Call TellWindows
    Call GetRuntime
SectionEnd

!ifdef WITH_KICAD
Section "KiCad, for circuits and boards" SectionKicad
    SetOutPath "$INSTDIR\toolchains\kicad"
    File /r "${SOURCE}\toolchains\kicad\*"
    !ifdef WITH_KICAD_LIBRARIES
        SetOutPath "$INSTDIR\toolchains\kicad-libraries"
        File /r "${SOURCE}\toolchains\kicad-libraries\*"
    !endif
    SetOutPath "$INSTDIR\licenses\kicad"
    File /r "${SOURCE}\licenses\kicad\*"
    SetOutPath "$INSTDIR"
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "WithKicad" 1
    ReadRegDWORD $0 HKCU "${UNINSTALL_KEY}" "EstimatedSize"
    IntOp $0 $0 + ${KICAD_KB}
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" $0
SectionEnd

; An update keeps the choice about KiCad. Versions before it did not write one down, and get it.
!macro OnStart
    ReadRegDWORD $0 HKCU "${UNINSTALL_KEY}" "WithKicad"
    ${If} $0 == "0"
        !insertmacro UnselectSection ${SectionKicad}
    ${EndIf}
!macroend
!endif

!insertmacro DesktopShortcutAndStart

Section "Uninstall"
    SetShellVarContext current
    !insertmacro WaitUntilClosed "$INSTDIR"

    !insertmacro RemoveFiles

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
