# ui/phone

The interface on phones and foldables: a viewer for models, assemblies and drawings. It has no modeling, sketches or simulation.

- **Boundary**: Depends on `/ui/tablet` (3D view, gestures and small QML parts), `/ui/sheets` (drawings), `/viewport` and `/core`. It never depends on `/ui/desktop`.
- **`PhoneWindow`**: The app on a phone. `/ui/shell` starts it instead of `SparkShellWindow` when the smallest screen width is below 600 dp or the device has a hinge. On a computer, `Spark Designer --phone` shows it.
- **`PhoneModel`**: Which model is open. Files load on another thread, so the interface never stops.
- **`ModelShelf`**: Copies of the last opened files. Android gives a picked file to Qt only, and an assembly needs its part files beside it. Missing ones are copied to where the assembly looks for them, never outside the entry.
- **`model_loader`**: Reads documents and files of other programs, without Qt Quick.
- **`SheetView`**: Shows a sheet of a drawing, which `/ui/sheets` reads and paints. A file that is a drawing shows its sheets at once. A document that holds a drawing gets a button for it.
- **`PhoneWindow::SetVault`**: Lets the app add "Open from Spark Vault" with a page of its own. This folder knows nothing about the Spark Vault.
- **`TabletBridge::SetViewOnly`**: Turns off everything that changes the document.

## Layouts

`qml/PhoneInterface.qml` chooses by the size of the window, at any moment:

| Window | Layout |
| --- | --- |
| Upright | Tools at the bottom, panels over the lower part of the model |
| On its side | Tools at the right, panels beside them |
| At least 600 × 480, as an open foldable | The parts list stays at the left |

`spark3d_phone_tests` checks eight screen sizes. Set `SPARK3D_SHOTS` to a folder to get pictures. `scripts/android_phone_check.sh` checks the app on an emulator.

QML files here may import only what `/ui/tablet/qml` imports too, because Qt's Android tools look for imports in that folder alone.
