"""Security tests for services/cloud/worker_server.py against a real uvicorn server.

Standard library only, apart from the packages in services/cloud/requirements.txt.
A stub `ccx` records what the worker runs, so no solver is needed.
"""

import asyncio
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.error
import urllib.request
import uuid
from pathlib import Path

import websockets

WORKER_DIR = Path(__file__).resolve().parent.parent / "services" / "cloud"
TOKEN = "test-token-" + "x" * 32
AUTH = {"Authorization": f"Bearer {TOKEN}"}
VALID_DECK = b"** INPUT= in a comment is fine\n*NODE\n1,0,0,0\n*NODE FILE,OUTPUT=3D\nU\n"
# Runs in the job directory. Records its arguments and environment, then writes a result.
STUB = """import json, os, sys
json.dump({"argv": sys.argv[1:], "env": sorted(os.environ)}, open("stub.json", "w"))
open("job.frd", "w").write("result")
print("solver output")
"""


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def worker_env(**extra):
    env = {k: v for k, v in os.environ.items() if k != "SPARK3D_WORKER_TOKEN"}
    return {**env, **extra}


class CloudWorkerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls._tmp = tempfile.TemporaryDirectory()
        cls.root = Path(cls._tmp.name)
        cls.jobs = cls.root / "jobs"
        bin_dir = cls.root / "bin"
        bin_dir.mkdir()
        (bin_dir / "stub.py").write_text(STUB)
        if os.name != "nt":
            ccx = bin_dir / "ccx"
            ccx.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{bin_dir}/stub.py" "$@"\n')
            ccx.chmod(0o755)
        cls.port = free_port()
        cls.server = subprocess.Popen(
            [sys.executable, "-m", "uvicorn", "worker_server:app",
             "--host", "127.0.0.1", "--port", str(cls.port), "--log-level", "warning"],
            cwd=WORKER_DIR,
            env=worker_env(
                SPARK3D_WORKER_TOKEN=TOKEN,
                SPARK3D_JOBS_DIR=str(cls.jobs),
                PATH=f"{bin_dir}{os.pathsep}{os.environ['PATH']}",
                PYTHONDONTWRITEBYTECODE="1",
            ),
        )
        for _ in range(100):
            try:
                if cls.request("GET", "/health")[0] == 200:
                    return
            except OSError:
                time.sleep(0.1)
        cls.tearDownClass()
        raise RuntimeError("worker did not start")

    @classmethod
    def tearDownClass(cls):
        cls.server.terminate()
        cls.server.wait(timeout=10)
        cls._tmp.cleanup()

    @classmethod
    def request(cls, method, path, body=None, headers=AUTH):
        req = urllib.request.Request(
            f"http://127.0.0.1:{cls.port}{path}", data=body, headers=headers, method=method
        )
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        try:
            with opener.open(req, timeout=10) as resp:
                return resp.status, resp.read()
        except urllib.error.HTTPError as err:
            return err.code, err.read()

    @classmethod
    def submit(cls, job_name="job", filename="part.inp", deck=VALID_DECK,
               solver="calculix", headers=AUTH):
        boundary = uuid.uuid4().hex
        body = b""
        for key, value in (("solver", solver), ("job_name", job_name)):
            body += (f'--{boundary}\r\nContent-Disposition: form-data; name="{key}"'
                     f"\r\n\r\n{value}\r\n").encode()
        body += (f'--{boundary}\r\nContent-Disposition: form-data; name="input_file"; '
                 f'filename="{filename}"\r\n\r\n').encode()
        body += deck + f"\r\n--{boundary}--\r\n".encode()
        return cls.request(
            "POST", "/jobs", body,
            {**headers, "Content-Type": f"multipart/form-data; boundary={boundary}"},
        )

    def wait_for(self, job_id):
        for _ in range(100):
            state = json.loads(self.request("GET", f"/jobs/{job_id}")[1])
            if state["status"] != "running":
                return state
            time.sleep(0.05)
        self.fail("job did not finish")

    def test_refuses_to_start_without_a_strong_token(self):
        for extra in ({}, {"SPARK3D_WORKER_TOKEN": ""}, {"SPARK3D_WORKER_TOKEN": "short"}):
            result = subprocess.run(
                [sys.executable, "-B", "-c", "import worker_server"], cwd=WORKER_DIR,
                env=worker_env(SPARK3D_JOBS_DIR=str(self.root / "unused"), **extra),
                capture_output=True, text=True, timeout=30,
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("SPARK3D_WORKER_TOKEN must be set", result.stderr)

    def test_every_http_route_needs_the_token(self):
        bad = ({}, {"Authorization": "Bearer wrong"}, {"Authorization": f"Basic {TOKEN}"},
               {"Authorization": "Bearer"}, {"Authorization": f"Bearer {TOKEN}x"})
        routes = (("GET", "/health"), ("POST", "/jobs"), ("GET", "/jobs/x"),
                  ("POST", "/jobs/x/cancel"), ("GET", "/jobs/x/artifacts/y"),
                  ("GET", "/docs"), ("GET", "/openapi.json"))
        for headers in bad:
            for method, path in routes:
                with self.subTest(path=path, headers=headers):
                    self.assertEqual(self.request(method, path, None, headers)[0], 401)
        before = set(self.jobs.iterdir())
        self.assertEqual(self.submit(headers={})[0], 401)
        self.assertEqual(set(self.jobs.iterdir()), before)

    def test_log_websocket_needs_the_token(self):
        async def attempt():
            async with websockets.connect(f"ws://127.0.0.1:{self.port}/ws/jobs/x/logs"):
                pass
        with self.assertRaises(websockets.InvalidStatus) as ctx:
            asyncio.run(attempt())
        self.assertEqual(ctx.exception.response.status_code, 403)

    @unittest.skipIf(os.name == "nt", "the stub solver is a shell script")
    def test_log_websocket_streams_with_the_token(self):
        job_id = json.loads(self.submit()[1])["job_id"]

        async def read_log():
            url = f"ws://127.0.0.1:{self.port}/ws/jobs/{job_id}/logs"
            async with websockets.connect(url, additional_headers=AUTH) as ws:
                return "".join([message async for message in ws])
        log = asyncio.run(asyncio.wait_for(read_log(), 10))
        self.assertIn("solver output", log)
        self.assertIn("[STATUS] completed", log)

    def test_rejects_decks_that_name_other_files(self):
        before = set(self.jobs.iterdir())
        for deck in (b"*INCLUDE,INPUT=/etc/passwd\n", b' * in clude , In Put = "/etc/passwd"\n',
                     b"*NODE,\nINPUT=/etc/passwd\n", b"*NODE,\r** ,INPUT=/etc/passwd\n",
                     b"*VIEWFACTOR,WRITE,OUTPUT=/tmp/x\n",
                     b"*MATRIX ASSEMBLE,STIFFNESS FILE=/etc/passwd\n", b"\0*NODE\n"):
            with self.subTest(deck=deck):
                self.assertEqual(self.submit(deck=deck)[0], 400)
        self.assertEqual(set(self.jobs.iterdir()), before)

    def test_openfoam_is_refused(self):
        self.assertEqual(self.submit(solver="openfoam", filename="/tmp/x")[0], 501)

    @unittest.skipIf(os.name == "nt", "the stub solver is a shell script")
    def test_client_names_never_reach_the_file_system(self):
        escape = self.root / "abs"
        for name in ("../../escaped", str(escape), "-h", "a b;c"):
            with self.subTest(name=name):
                status, body = self.submit(job_name=name, filename=f"{escape}.inp")
                self.assertEqual(status, 200)
                job_id = json.loads(body)["job_id"]
                state = self.wait_for(job_id)
                self.assertEqual(state["status"], "completed")
                self.assertEqual(state["job_name"], name)
                self.assertEqual({p.name for p in (self.jobs / job_id).iterdir()},
                                 {"job.inp", "job.frd", "solver.log", "stub.json"})
                self.assertEqual((self.jobs / job_id / "job.inp").read_bytes(), VALID_DECK)
                stub = json.loads(self.request("GET", f"/jobs/{job_id}/artifacts/stub.json")[1])
                self.assertEqual(stub["argv"], ["-i", "job"])
                self.assertNotIn("SPARK3D_WORKER_TOKEN", stub["env"])
        self.assertEqual({p.name for p in self.root.iterdir()}, {"bin", "jobs"})


if __name__ == "__main__":
    unittest.main()
