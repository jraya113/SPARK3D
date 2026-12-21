# services/cloud

Cloud and remote execution services covering:

- **Dockerized Linux Solver Worker** ([Dockerfile](Dockerfile), [worker_server.py](worker_server.py), [requirements.txt](requirements.txt)): Runs stock `calculix-ccx` and `openfoam2512-default` with REST job submission/artifact download (`POST /jobs`, `GET /jobs/{id}`, `POST /jobs/{id}/cancel`, `GET /jobs/{id}/artifacts/{filename}`) and WebSocket live log streaming (`WS /ws/jobs/{id}/logs`).
- Build & run:
  ```bash
  docker build -t spark3d-solver-worker services/cloud
  docker run --rm -p 8080:8080 spark3d-solver-worker
  ```
- **Boundary**: Zero credentials, certificates, or solver binaries committed to Git.
