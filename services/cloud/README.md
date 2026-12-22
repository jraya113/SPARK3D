# services/cloud

**Status: experimental.** The app does not use this yet; only the tests do.

Cloud and remote execution services covering:

- **Dockerized Linux Solver Worker** ([Dockerfile](Dockerfile), [worker_server.py](worker_server.py), [requirements.txt](requirements.txt)): Runs stock `calculix-ccx` and `openfoam2512-default` with REST job submission/artifact download (`POST /jobs`, `GET /jobs/{id}`, `POST /jobs/{id}/cancel`, `GET /jobs/{id}/artifacts/{filename}`) and WebSocket live log streaming (`WS /ws/jobs/{id}/logs`).
- Build & run:
  ```bash
  docker build -t spark3d-solver-worker services/cloud
  export SPARK3D_WORKER_TOKEN="$(openssl rand -hex 32)"
  docker run --rm -p 127.0.0.1:8080:8080 -e SPARK3D_WORKER_TOKEN \
    --cap-drop ALL --security-opt no-new-privileges spark3d-solver-worker
  ```
- **Authentication**: Every route, including `/health` and the log WebSocket, needs `Authorization: Bearer <token>`. Pass the same token to `RemoteSolverClient`. The worker refuses to start if `SPARK3D_WORKER_TOKEN` is missing or shorter than 32 characters.
- **Network**: The command above listens on this machine only. To reach the worker from other machines, put a TLS reverse proxy in front of it, because a token sent over plain HTTP can be read on the network.
- **Jobs**: Results are always named `job.*` (for example `job.frd`), whatever `job_name` is. Input decks must be self-contained, so keywords that name other files (`*INCLUDE`, `INPUT=`, `FILE=`) are rejected. OpenFOAM jobs return 501 until whole cases can be uploaded and isolated safely.
- **Boundary**: Zero credentials, certificates, or solver binaries committed to Git.
