# viewport

Unified VTK + Open CASCADE (`IVtk`) rendering pipeline, interactive selection/picking, camera control, and ParaView post-processing filters.

- **Boundary**: Depends on `/core`; must not depend on `/ui/desktop` or `/ui/tablet`.
- **Policy**: Never vendor or modify VTK or OCCT sources; consume via pinned `vcpkg.json` baseline.
