# ui/tablet

Touch and pen interface: the model fills the screen, floating panels hold the tools, and the menu follows the selection.

- **Boundary**: Qt 6 UI layer hosted by `/ui/shell`; depends on `/viewport`, `/ui/icons` and `/core`, never on `/ui/desktop`.
- **Commands**: `TabletBridge` runs the desktop's own commands through `WorkspaceHost` (in `/ui/shell`). A new desktop command shows up in the "More" menu by itself; add it to the table in `src/command_menu.cpp` to give it a better place and an icon.
- **Direct modeling**: `LiveEdit` keeps one feature in step with the arrow or the keypad while it is dragged.
- **Sketches**: `SketchView` paints the desktop's sketch canvas and passes touches to it, so both interfaces draw and constrain the same way.
- **Two views, one interface**: `TabletInterface.qml` lies over the desktop's viewport widget (`TabletOverlay.qml`), or over a Qt Quick view on Android (`TabletAndroidView.qml`).
- **Language**: QML describes the layout only. Logic belongs in C++.
