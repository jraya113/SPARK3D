# ui/desktop

Autodesk Inventor-style desktop interface featuring ribbon toolbars, hierarchical model browser, property panels, and dockable workspaces.

- **Boundary**: Qt 6 UI layer hosted by `/ui/shell`; depends on `/viewport` and `/core`.
- **Policy**: Keep business logic and geometry operations out of UI widgets; delegate to `/core`.
