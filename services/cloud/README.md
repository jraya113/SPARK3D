# services/cloud

**Status: experimental.** The app does not use this yet; only the tests do.

Cloud and remote execution services covering:

- **Dockerized Linux Solver Worker** ([Dockerfile](Dockerfile), [worker_server.py](worker_server.py), [requirements.txt](requirements.txt)): Runs stock `calculix-ccx` with REST job submission/artifact download (`POST /jobs`, `GET /jobs/{id}`, `POST /jobs/{id}/cancel`, `GET /jobs/{id}/artifacts/{filename}`) and WebSocket live log streaming (`WS /ws/jobs/{id}/logs`).
- Build & run:
  ```bash
  cd services/cloud
  docker compose up --build -d   # stop with: docker compose down
  ```
- **Access**: There is no login. [compose.yaml](compose.yaml) publishes the port on `127.0.0.1`, so only programs on the same computer can use the worker. It also refuses requests from web pages and requests addressed to any name other than `localhost`, `127.0.0.1` or `[::1]`.
- **Do not publish the port on the network** (for example with `-p 8080:8080`). The checks above do not replace a login, because another machine can fake its headers.
- **Jobs**: Results are always named `job.*` (for example `job.frd`), whatever `job_name` is. Input decks must be self-contained, so keywords that name other files (`*INCLUDE`, `INPUT=`, `FILE=`) are rejected. OpenFOAM jobs return 501, and the image does not contain OpenFOAM: SPARK3D is to run it directly on Windows instead.
- **Limits**: An upload may be 256 MB, two jobs may run at once, and a job is stopped after 24 hours. Change these with `SPARK3D_MAX_UPLOAD_MB`, `SPARK3D_MAX_RUNNING_JOBS` and `SPARK3D_JOB_TIMEOUT_S`. A job over the time limit ends as `failed` with the reason in `error`.
- **Clean-up**: Only the 20 newest finished jobs are kept (`SPARK3D_KEEP_FINISHED_JOBS`), and a restart deletes the jobs of the earlier run. Download results you want to keep.
- **Boundary**: Zero credentials, certificates, or solver binaries committed to Git.
