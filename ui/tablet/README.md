# ui/tablet

Touch and pen interface: the model fills the screen, floating panels hold the tools, and the menu follows the selection.

- **Boundary**: Qt 6 UI layer hosted by `/ui/shell`; depends on `/viewport`, `/ui/icons` and `/core`, never on `/ui/desktop`.
- **Commands**: `TabletBridge` runs the desktop's own commands through `WorkspaceHost` (in `/ui/shell`). A new desktop command shows up in the "More" menu by itself; add it to the table in `src/command_menu.cpp` to give it a better place and an icon.
- **Direct modeling**: `LiveEdit` keeps the features of one edit in step with its arrows, turning knobs or the keypad while they are dragged, as one undo step. To add an edit, give it an `EditKind`, its handles and an entry in `kEditActions` of `src/context_actions.cpp`.
- **Selection**: `TabletBridge::Picked` gets every tap from either view. It adds to the selection, passes the item to an open panel, or measures it.
- **Measure and Section View**: Both only look at the model, so they never change the document. The numbers come from `/viewport` (`measurement.hpp`, `section_cut.hpp`), which the desktop uses as well.
- **Sketches and drawings**: `PageView` paints the desktop's sketch canvas over the 3D view, or its drawing sheet, and passes touches to it, so both interfaces draw, constrain and annotate the same way.
- **Two views, one interface**: `TabletInterface.qml` lies over the desktop's viewport widget (`TabletOverlay.qml`), or over a Qt Quick view on Android (`TabletAndroidView.qml`).
- **Language**: QML describes the layout only. Logic belongs in C++.
