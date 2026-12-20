# ui/shell

Shared Qt 6 application host owning the main window lifecycle, shared viewport container, and the live Desktop <-> Tablet mode switch button.

- **Boundary**: Qt 6 host layer composing `/ui/desktop`, `/ui/tablet`, `/viewport`, and `/services/*`.
- **Policy**: Zero Qt leakage back into `/core`.
