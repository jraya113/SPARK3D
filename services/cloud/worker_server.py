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
import signal
import subprocess
import uuid
from contextlib import asynccontextmanager
from pathlib import Path
from typing import AsyncIterator, Dict, Set

from fastapi import FastAPI, File, Form, HTTPException, UploadFile, WebSocket, WebSocketDisconnect
from fastapi.responses import FileResponse, JSONResponse



def _positive_setting(name: str, default: int) -> int:
    """Reads a whole number above zero from the environment, or stops the worker."""
    text = os.environ.get(name, "").strip() or str(default)
    if not text.isascii() or not text.isdigit() or int(text) == 0:
        raise RuntimeError(f"{name} must be a whole number above 0, not {text!r}")
    return int(text)


MAX_UPLOAD_BYTES = _positive_setting("SPARK3D_MAX_UPLOAD_MB", 256) * 1024 * 1024
MAX_RUNNING_JOBS = _positive_setting("SPARK3D_MAX_RUNNING_JOBS", 2)
JOB_TIMEOUT_S = _positive_setting("SPARK3D_JOB_TIMEOUT_S", 24 * 60 * 60)
# Finished jobs beyond this number are deleted, oldest first.
KEEP_FINISHED_JOBS = _positive_setting("SPARK3D_KEEP_FINISHED_JOBS", 20)
# How long a solver gets to exit after a polite stop request.
STOP_GRACE_S = 5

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


class UploadLimitMiddleware:
    """Refuses oversized bodies up front, before the form parser writes them to disk.

    The server never passes on more than Content-Length bytes, so checking the header is
    enough. Bodies without one (chunked) are refused.
    """

    def __init__(self, app) -> None:
        self._app = app

    async def __call__(self, scope, receive, send) -> None:
        if scope["type"] == "http":
            headers = dict(scope["headers"])
            error = None
            if b"transfer-encoding" in headers:
                error = JSONResponse({"detail": "Content-Length is required"}, status_code=411)
            elif int(headers.get(b"content-length", b"0")) > MAX_UPLOAD_BYTES:
                error = JSONResponse(
                    {"detail": f"Upload is larger than {MAX_UPLOAD_BYTES // (1024 * 1024)} MB"},
                    status_code=413,
                )
            if error is not None:
                await error(scope, receive, send)
                return
        await self._app(scope, receive, send)


JOBS_ROOT = Path(os.environ.get("SPARK3D_JOBS_DIR", "/tmp/spark3d_jobs"))
JOBS_ROOT.mkdir(parents=True, exist_ok=True)

# Both are changed only on the event loop, so no lock is needed.
_job_state: Dict[str, dict] = {}  # oldest first
_job_procs: Dict[str, subprocess.Popen] = {}
# The event loop keeps only weak references to tasks.
_watchers: Set[asyncio.Task] = set()


def _signal_job(proc: subprocess.Popen, force: bool) -> None:
    """Stops a solver together with any processes it started."""
    if proc.poll() is not None:
        return
    if os.name == "nt":
        proc.kill() if force else proc.terminate()
        return
    try:
        os.killpg(proc.pid, signal.SIGKILL if force else signal.SIGTERM)
    except ProcessLookupError:
        pass


async def _wait(proc: subprocess.Popen, timeout: float) -> bool:
    """True once the process has ended, False if it is still running after the timeout."""
    try:
        await asyncio.to_thread(proc.wait, timeout)
        return True
    except subprocess.TimeoutExpired:
        return False


async def _watch(job: dict, proc: subprocess.Popen) -> None:
    """Follows one solver until it ends, enforcing the time limit and cancel requests."""
    loop = asyncio.get_running_loop()
    deadline = loop.time() + JOB_TIMEOUT_S
    while not await _wait(proc, min(1.0, max(0.0, deadline - loop.time()))):
        timed_out = loop.time() >= deadline
        if timed_out and job["status"] == "running":
            job["error"] = f"Stopped after the time limit of {JOB_TIMEOUT_S} seconds"
        if timed_out or job["status"] == "cancelled":
            _signal_job(proc, force=False)
            if not await _wait(proc, STOP_GRACE_S):
                _signal_job(proc, force=True)
                await _wait(proc, STOP_GRACE_S)
            break
    job["exit_code"] = proc.poll()
    if job["status"] == "running":  # A cancelled job stays cancelled.
        ok = job["exit_code"] == 0 and job["error"] is None
        job["status"] = "completed" if ok else "failed"
    _job_procs.pop(job["id"], None)
    _delete_old_jobs()


def _delete_old_jobs() -> None:
    finished = [job_id for job_id in _job_state if job_id not in _job_procs]
    for job_id in finished[: max(0, len(finished) - KEEP_FINISHED_JOBS)]:
        shutil.rmtree(_job_state.pop(job_id)["work_dir"], ignore_errors=True)


def _delete_leftover_jobs() -> None:
    """Removes jobs of an earlier run, which can no longer be reached through the API."""
    for path in JOBS_ROOT.iterdir():
        try:
            is_job = str(uuid.UUID(path.name)) == path.name and not path.is_symlink()
        except ValueError:
            continue
        if is_job:
            shutil.rmtree(path, ignore_errors=True)


@asynccontextmanager
async def _lifespan(_app: FastAPI) -> AsyncIterator[None]:
    _delete_leftover_jobs()
    yield
    for proc in list(_job_procs.values()):
        _signal_job(proc, force=True)


app = FastAPI(title="SPARK3D Remote Solver Worker", version="0.1.0", lifespan=_lifespan)
# The one added last runs first.
app.add_middleware(UploadLimitMiddleware)
app.add_middleware(LocalOnlyMiddleware)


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

    ccx = shutil.which("ccx")
    if ccx is None:
        raise HTTPException(status_code=503, detail="CalculiX (ccx) is not installed on this worker")
    if len(_job_procs) >= MAX_RUNNING_JOBS:
        raise HTTPException(
            status_code=429, detail=f"The worker is already running {len(_job_procs)} jobs"
        )

    # No await from here on, so two requests cannot both take the last free slot.
    job_id = str(uuid.uuid4())
    work_dir = JOBS_ROOT / job_id
    try:
        work_dir.mkdir(parents=True)
        (work_dir / f"{CALCULIX_JOB}.inp").write_bytes(deck)
        with open(work_dir / "solver.log", "wb") as log:
            proc = subprocess.Popen(
                [ccx, "-i", CALCULIX_JOB],
                cwd=work_dir,
                stdin=subprocess.DEVNULL,
                stdout=log,
                stderr=subprocess.STDOUT,
                start_new_session=True,
            )
    except OSError as err:
        shutil.rmtree(work_dir, ignore_errors=True)
        raise HTTPException(status_code=500, detail=f"Could not start the job: {err.strerror}") from err

    job = {
        "id": job_id,
        "solver": solver,
        "job_name": job_name,
        "status": "running",
        "exit_code": None,
        "error": None,
        "work_dir": work_dir,
    }
    _job_state[job_id] = job
    _job_procs[job_id] = proc
    watcher = asyncio.create_task(_watch(job, proc))
    _watchers.add(watcher)
    watcher.add_done_callback(_watchers.discard)
    return {"job_id": job_id, "status": "running"}


def _find_job(job_id: str) -> dict:
    job = _job_state.get(job_id)
    if job is None:
        raise HTTPException(status_code=404, detail="Job not found")
    return job


@app.get("/jobs/{job_id}")
async def get_job(job_id: str) -> dict:
    return {key: value for key, value in _find_job(job_id).items() if key != "work_dir"}


@app.post("/jobs/{job_id}/cancel")
async def cancel_job(job_id: str) -> dict:
    job = _find_job(job_id)
    if job["status"] == "running":
        job["status"] = "cancelled"
        _signal_job(_job_procs[job_id], force=False)  # _watch forces it if needed.
    elif job["status"] != "cancelled":
        raise HTTPException(status_code=409, detail=f"Job already {job['status']}")
    return {"job_id": job_id, "status": "cancelled"}


@app.get("/jobs/{job_id}/artifacts/{filename}")
async def download_artifact(job_id: str, filename: str) -> FileResponse:
    path = _find_job(job_id)["work_dir"] / Path(filename).name
    if not path.is_file():
        raise HTTPException(status_code=404, detail="Artifact not found")
    return FileResponse(path)


@app.websocket("/ws/jobs/{job_id}/logs")
async def stream_logs(websocket: WebSocket, job_id: str) -> None:
    await websocket.accept()
    job = _job_state.get(job_id)
    if job is None:
        await websocket.send_text("ERROR: job not found")
        await websocket.close()
        return
    log_path = job["work_dir"] / "solver.log"
    pos = 0
    try:
        while True:
            # Read the status first, so output written just before the end is still sent.
            status = job["status"]
            if log_path.exists():
                with open(log_path, "r", encoding="utf-8", errors="replace") as fh:
                    fh.seek(pos)
                    chunk = fh.read()
                    if chunk:
                        pos = fh.tell()
                        await websocket.send_text(chunk)
            if status != "running":
                await websocket.send_text(f"[STATUS] {status}")
                await websocket.close()
                break
            await asyncio.sleep(0.25)
    except WebSocketDisconnect:
        return
