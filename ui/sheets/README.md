# ui/sheets

Shows drawing sheets. The desktop, the tablet and the phone draw them with the same code, so a sheet looks the same everywhere.

- **Boundary**: Qt 6 Core and Gui, `/viewport` and `/core`. It never depends on `/ui/desktop`, `/ui/tablet` or `/ui/phone`.
- **`sheet_painter`**: Paints a sheet, and writes sheets to a PDF file.
- **`drawn_document`**: What a drawing shows of an open document: its bodies, threads, flat patterns, parts list and properties.
- **`drawing_reader`**: Reads the drawing of a file together with the models that it shows, without a window. Nothing here changes a file.
