"""SPARK3D remote FEA/CFD worker server (FastAPI REST + WebSocket log streaming).

Runs stock CalculiX (ccx) jobs inside a Linux Docker container on the user's own computer.

The worker has no login, so it is for programs on the same computer only. Publish its port
on 127.0.0.1, as compose.yaml does. It also refuses requests that come from web pages or
that address it by any name other than localhost.
"""

from __future__ import annotations

import asyncio
import os
import re
import shutil
import subprocess
import uuid
from pathlib import Path
from typing import Dict, Optional

from fastapi import FastAPI, File, Form, HTTPException, UploadFile, WebSocket, WebSocketDisconnect
from fastapi.responses import FileResponse, JSONResponse

app = FastAPI(title="SPARK3D Remote Solver Worker", version="0.1.0")

MAX_JOB_NAME_LENGTH = 200
# Files on disk never use a client-supplied name.
CALCULIX_JOB = "job"
LOCAL_HOSTS = {b"localhost", b"127.0.0.1", b"[::1]"}


class LocalOnlyMiddleware:
    """Refuses web pages and non-local addresses before any route or body parsing.

    Without this, any page open in a browser could send jobs to 127.0.0.1. Browsers add
    Origin to cross-site POST and WebSocket requests and Sec-Fetch-Site to the rest. The
    Host check stops DNS rebinding, where a site's own name is pointed at 127.0.0.1.
    """

    def __init__(self, app) -> None:
        self._app = app

    @staticmethod
    def _is_local_program(scope) -> bool:
        headers = scope["headers"]
        hosts = [v for k, v in headers if k == b"host"]
        if len(hosts) != 1:
            return False
        if re.sub(rb":\d+$", b"", hosts[0].strip().lower()) not in LOCAL_HOSTS:
            return False
        return not any(
            k == b"origin" or (k == b"sec-fetch-site" and v != b"none") for k, v in headers
        )

    async def __call__(self, scope, receive, send) -> None:
        if scope["type"] == "lifespan" or self._is_local_program(scope):
            await self._app(scope, receive, send)
        elif scope["type"] == "websocket":
            # Closing before accept makes the server answer the handshake with 403.
            await send({"type": "websocket.close", "code": 1008})
        else:
            response = JSONResponse(
                {"detail": "Only programs on this computer can use the worker"}, status_code=403
            )
            await response(scope, receive, send)


app.add_middleware(LocalOnlyMiddleware)

JOBS_ROOT = Path(os.environ.get("SPARK3D_JOBS_DIR", "/tmp/spark3d_jobs"))
JOBS_ROOT.mkdir(parents=True, exist_ok=True)

_job_state: Dict[str, dict] = {}
_job_procs: Dict[str, subprocess.Popen] = {}


# CalculiX keywords and parameters that read or write a file named in the deck.
# OUTPUT=2D and OUTPUT=3D are ordinary result options.
_FILE_REFERENCE = re.compile(
    rb"\*INCLUDE|INPUT=|FILE=|FILENAME=|GETJOBNAME=|OUTPUT=(?!2D|3D)"
)


def _references_other_files(deck: bytes) -> bool:
    """True if a CalculiX deck names another file to read or write.

    A job is a single uploaded deck, so such a reference could only reach files that
    belong to the server. Like ccx, this ignores case, blanks and quotes.
    """
    lines = [line for line in deck.split(b"\n") if not line.startswith(b"**")]
    compact = b"".join(b"".join(lines).split())
    compact = compact.replace(b'"', b"").replace(b"'", b"").upper()
    return _FILE_REFERENCE.search(compact) is not None


@app.get("/health")
def health() -> dict:
    return {
        "status": "ok",
        "ccx": shutil.which("ccx") is not None,
        "simpleFoam": shutil.which("simpleFoam") is not None,
    }


@app.post("/jobs")
async def submit_job(
    solver: str = Form(...),
    job_name: str = Form("job"),
    input_file: UploadFile = File(...),
) -> dict:
    if solver not in {"calculix", "openfoam"}:
        raise HTTPException(status_code=400, detail="Unsupported solver")
    if solver == "openfoam":
        # A case is a directory tree, which this single-file upload cannot carry, and
        # OpenFOAM dictionaries can run code (codeStream).
        raise HTTPException(
            status_code=501, detail="OpenFOAM jobs are not supported by this worker yet"
        )
    if len(job_name) > MAX_JOB_NAME_LENGTH:
        raise HTTPException(status_code=400, detail="job_name is too long")

    deck = await input_file.read()
    if b"\0" in deck:
        raise HTTPException(status_code=400, detail="Input deck must be a text file")
    if _references_other_files(deck):
        raise HTTPException(
            status_code=400,
            detail="Input deck must be self-contained: it may not name other files (*INCLUDE, INPUT=, FILE=)",
        )

    job_id = str(uuid.uuid4())
    work_dir = JOBS_ROOT / job_id
    work_dir.mkdir(parents=True, exist_ok=True)

    (work_dir / f"{CALCULIX_JOB}.inp").write_bytes(deck)

    log_path = work_dir / "solver.log"
    _job_state[job_id] = {
        "id": job_id,
        "solver": solver,
        "job_name": job_name,
        "status": "running",
        "exit_code": None,
        "log_path": str(log_path),
        "work_dir": str(work_dir),
    }

    log_fh = open(log_path, "w", encoding="utf-8", buffering=1)
    proc = subprocess.Popen(
        ["ccx", "-i", CALCULIX_JOB],
        cwd=work_dir,
        stdout=log_fh,
        stderr=subprocess.STDOUT,
        text=True,
    )
    _job_procs[job_id] = proc

    async def _watch() -> None:
        code = await asyncio.to_thread(proc.wait)
        log_fh.close()
        _job_state[job_id]["exit_code"] = code
        _job_state[job_id]["status"] = "completed" if code == 0 else "failed"
        _job_procs.pop(job_id, None)

    asyncio.create_task(_watch())
    return {"job_id": job_id, "status": "running"}


@app.get("/jobs/{job_id}")
def get_job(job_id: str) -> dict:
    if job_id not in _job_state:
        raise HTTPException(status_code=404, detail="Job not found")
    return _job_state[job_id]


@app.post("/jobs/{job_id}/cancel")
def cancel_job(job_id: str) -> dict:
    proc: Optional[subprocess.Popen] = _job_procs.get(job_id)
    if proc is None:
        raise HTTPException(status_code=404, detail="Running job not found")
    proc.terminate()
    _job_state[job_id]["status"] = "cancelled"
    return {"job_id": job_id, "status": "cancelled"}


@app.get("/jobs/{job_id}/artifacts/{filename}")
def download_artifact(job_id: str, filename: str) -> FileResponse:
    if job_id not in _job_state:
        raise HTTPException(status_code=404, detail="Job not found")
    path = Path(_job_state[job_id]["work_dir"]) / Path(filename).name
    if not path.is_file():
        raise HTTPException(status_code=404, detail="Artifact not found")
    return FileResponse(path)


@app.websocket("/ws/jobs/{job_id}/logs")
async def stream_logs(websocket: WebSocket, job_id: str) -> None:
    await websocket.accept()
    if job_id not in _job_state:
        await websocket.send_text("ERROR: job not found")
        await websocket.close()
        return
    log_path = Path(_job_state[job_id]["log_path"])
    pos = 0
    try:
        while True:
            if log_path.exists():
                with open(log_path, "r", encoding="utf-8", errors="replace") as fh:
                    fh.seek(pos)
                    chunk = fh.read()
                    if chunk:
                        pos = fh.tell()
                        await websocket.send_text(chunk)
            if _job_state[job_id]["status"] != "running":
                await websocket.send_text(f"[STATUS] {_job_state[job_id]['status']}")
                await websocket.close()
                break
            await asyncio.sleep(0.25)
    except WebSocketDisconnect:
        return
