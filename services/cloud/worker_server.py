"""SPARK3D remote FEA/CFD worker server (FastAPI REST + WebSocket log streaming).

Runs stock CalculiX (ccx) or OpenFOAM (gmshToFoam + solver) jobs inside a
Linux Docker container so desktop and Android clients can offload heavy solves.
"""

from __future__ import annotations

import asyncio
import os
import shutil
import subprocess
import uuid
from pathlib import Path
from typing import Dict, Optional

from fastapi import FastAPI, File, Form, HTTPException, UploadFile, WebSocket, WebSocketDisconnect
from fastapi.responses import FileResponse

app = FastAPI(title="SPARK3D Remote Solver Worker", version="0.1.0")

JOBS_ROOT = Path(os.environ.get("SPARK3D_JOBS_DIR", "/tmp/spark3d_jobs"))
JOBS_ROOT.mkdir(parents=True, exist_ok=True)

_job_state: Dict[str, dict] = {}
_job_procs: Dict[str, subprocess.Popen] = {}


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

    job_id = str(uuid.uuid4())
    work_dir = JOBS_ROOT / job_id
    work_dir.mkdir(parents=True, exist_ok=True)

    target_name = f"{job_name}.inp" if solver == "calculix" else input_file.filename
    input_path = work_dir / target_name
    input_path.write_bytes(await input_file.read())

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

    if solver == "calculix":
        cmd = ["ccx", "-i", job_name]
    else:
        cmd = ["bash", "-lc", "source /usr/lib/openfoam/openfoam2512/etc/bashrc && simpleFoam"]

    log_fh = open(log_path, "w", encoding="utf-8", buffering=1)
    proc = subprocess.Popen(
        cmd, cwd=work_dir, stdout=log_fh, stderr=subprocess.STDOUT, text=True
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
