# services/cloud

Cloud and remote execution services covering S3/MinIO object storage, `QtKeychain` credential management, and Docker remote solver client integration.

- **Boundary**: Isolate `QtKeychain` and network/storage dependencies here; never leak them into `/core`.
- **Policy**: Never commit credentials, certificates, or local container artifacts.
