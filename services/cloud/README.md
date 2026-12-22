# services/cloud

**Status: experimental.** The app does not use this yet; only the tests do.

- **File storage** ([storage_provider.hpp](include/spark3d/services/cloud/storage_provider.hpp)): one interface for a local folder, S3 or MinIO, and WebDAV. Keys that would leave the folder or bucket are refused.
- **Key storage**: passwords and access keys go to the key store of the operating system, through QtKeychain or the Windows Credential Manager.
- **Boundary**: Credentials are only sent over https or to this computer, and are never committed to Git.

Simulations do not belong here. `/core/solvers` runs CalculiX and OpenFOAM as separate programs on the same computer.
