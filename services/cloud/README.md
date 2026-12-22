# services/cloud

Cloud and remote execution services covering:

- **Dockerized Linux Solver Worker** ([Dockerfile](Dockerfile), [worker_server.py](worker_server.py), [requirements.txt](requirements.txt)): Runs stock `calculix-ccx` and `openfoam2512-default` with REST job submission/artifact download (`POST /jobs`, `GET /jobs/{id}`, `POST /jobs/{id}/cancel`, `GET /jobs/{id}/artifacts/{filename}`) and WebSocket live log streaming (`WS /ws/jobs/{id}/logs`).
- Build & run:
  ```bash
  cd services/cloud
  docker compose up --build -d   # stop with: docker compose down
  ```
- **Access**: There is no login. [compose.yaml](compose.yaml) publishes the port on `127.0.0.1`, so only programs on the same computer can use the worker. It also refuses requests from web pages and requests addressed to any name other than `localhost`, `127.0.0.1` or `[::1]`.
- **Do not publish the port on the network** (for example with `-p 8080:8080`). The checks above do not replace a login, because another machine can fake its headers.
- **Jobs**: Results are always named `job.*` (for example `job.frd`), whatever `job_name` is. Input decks must be self-contained, so keywords that name other files (`*INCLUDE`, `INPUT=`, `FILE=`) are rejected. OpenFOAM jobs return 501 until whole cases can be uploaded and isolated safely.
- **Boundary**: Zero credentials, certificates, or solver binaries committed to Git.
