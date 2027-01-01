; The Windows installer of Spark Designer. See common.nsh.

!define APP "Spark Designer"
!define PROGRAM "SparkDesigner.exe"
; What it was called until v0.8.0-review.15. The setup replaces it.
!define OLD_APP "SPARK3D"
!define OLD_PROGRAM "SPARK3D.exe"
!define ABOUT "Spark Designer is a program for 3D design, simulation and drawings."
!ifdef WITH_KICAD
    !define PACKED_ONE_BY_ONE
    !define APART '/x "kicad" /x "kicad-libraries"' ; toolchains\kicad, licenses\kicad, toolchains\kicad-libraries
!endif
!include "common.nsh"

!macro WaitUntilClosed FOLDER
    !insertmacro WaitForProgram "${FOLDER}" "SparkDesigner.exe" MB_RETRYCANCEL \
        "Spark Designer is open. Save your work, close it, and choose Retry." IDCANCEL IDRETRY
    !insertmacro WaitForProgram "${FOLDER}" "${OLD_PROGRAM}" MB_RETRYCANCEL \
        "${OLD_APP} is open. Save your work, close it, and choose Retry." IDCANCEL IDRETRY
    ; The programs that Spark Designer starts for its calculations.
    !define /redef HELPER_TEXT "Spark Designer is still calculating. Wait until it is done and choose Retry."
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
    ; It goes on for a while after Spark Designer is closed, or all the time when other computers use it.
    !insertmacro WaitForProgram "${FOLDER}" "spark3d-pdm-server.exe" MB_YESNO \
        "The server of a Spark Designer vault is running on this computer. Stop it now?$\r$\n$\r$\nThe files in the vault stay. If other computers use this vault, they lose the connection until the server is started again." IDNO IDYES
!macroend

Section "Spark Designer" SectionProgram
    SectionIn RO
    SetShellVarContext current

    !insertmacro PutFiles

    ; A double-click on a Spark Designer document or presentation opens it.
    !macro AddFileType EXTENSION CLASS NAME
        WriteRegStr HKCU "${CLASSES}\${CLASS}" "" "${NAME}"
        WriteRegStr HKCU "${CLASSES}\${CLASS}\DefaultIcon" "" "$INSTDIR\SparkDesigner.exe,0"
        WriteRegStr HKCU "${CLASSES}\${CLASS}\shell\open\command" "" '"$INSTDIR\SparkDesigner.exe" "%1"'
        WriteRegStr HKCU "${CLASSES}\.${EXTENSION}" "" "${CLASS}"
        WriteRegStr HKCU "${CLASSES}\.${EXTENSION}\OpenWithProgids" "${CLASS}" ""
    !macroend
    !insertmacro AddFileType "SPARK" "SPARK3D.Document" "Spark Designer Document"
    ; The endings of older versions
    !insertmacro AddFileType "SPARKS" "SPARK3D.Assembly" "Spark Designer Assembly"
    !insertmacro AddFileType "SPARKD" "SPARK3D.Drawing" "Spark Designer Drawing"
    !insertmacro AddFileType "SPARKP" "SPARK3D.Presentation" "Spark Designer Presentation"
    !insertmacro AddFileType "spark3d" "SPARK3D.Document" "Spark Designer Document"
    !insertmacro AddFileType "spark3dshow" "SPARK3D.Presentation" "Spark Designer Presentation"
    !insertmacro AddFileType "spark3ddraw" "SPARK3D.Drawing" "Spark Designer Drawing"
    ; "Open with" offers Spark Designer for the files of other programs, which keep their own program.
    WriteRegStr HKCU "${CLASSES}\Applications\SparkDesigner.exe" "FriendlyAppName" "Spark Designer"
    WriteRegStr HKCU "${CLASSES}\Applications\SparkDesigner.exe\shell\open\command" "" '"$INSTDIR\SparkDesigner.exe" "%1"'
    ; Other programs look for it under its old name. "Open with" does not show that one.
    WriteRegStr HKCU "${CLASSES}\Applications\${OLD_PROGRAM}" "NoOpenWith" ""
    WriteRegStr HKCU "${CLASSES}\Applications\${OLD_PROGRAM}\shell\open\command" "" '"$INSTDIR\${PROGRAM}" "%1"'
    !macro OfferFor EXTENSION
        WriteRegStr HKCU "${CLASSES}\Applications\SparkDesigner.exe\SupportedTypes" ".${EXTENSION}" ""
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
    ${If} $0 == ""
        ReadRegDWORD $0 HKCU "${OLD_UNINSTALL_KEY}" "WithKicad"
    ${EndIf}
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

    DeleteRegKey HKCU "${CLASSES}\Applications\SparkDesigner.exe"
    DeleteRegKey HKCU "${CLASSES}\Applications\${OLD_PROGRAM}"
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
