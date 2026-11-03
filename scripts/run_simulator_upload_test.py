"""Exercise the built project's upload handler with disposable simulator SD state."""

import argparse
import hashlib
import http.client
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import urllib.parse

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument(
    "--program", type=Path, default=root / ".pio/build/x4-pro-simulator/program"
)
parser.add_argument("--artifacts", type=Path, default=root / "build/upload-smoke")
parser.add_argument("--port", type=int, default=18086)
args = parser.parse_args()
program = args.program.resolve()
if not program.is_file():
    parser.error("Build the X4 Pro simulator first, or pass --program")
output = args.artifacts.resolve()
output.mkdir(parents=True, exist_ok=True)
port = args.port
if not 1024 <= port <= 65534:
    parser.error("Choose an unprivileged HTTP port below 65535")
for p in (port, port + 1):
    with socket.socket() as s:
        s.bind(("127.0.0.1", p))


def request(method, path, body=b"", content_type=None):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
    headers = {"Content-Type": content_type} if content_type else {}
    conn.request(method, path, body, headers)
    response = conn.getresponse()
    data = response.read()
    status = response.status
    conn.close()
    return status, data


def upload(name, data, directory="/"):
    boundary = "crosshatch-local-regression"
    body = (
        f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="{name}"\r\nContent-Type: application/octet-stream\r\n\r\n'.encode()
        + data
        + f"\r\n--{boundary}--\r\n".encode()
    )
    return request(
        "POST",
        "/upload?path=" + urllib.parse.quote(directory, safe=""),
        body,
        "multipart/form-data; boundary=" + boundary,
    )


with tempfile.TemporaryDirectory(prefix="crosshatch-upload-removal-") as directory:
    sd = Path(directory) / "fs_"
    (sd / ".crosspoint").mkdir(parents=True)
    (sd / ".crosspoint/crossink-settings.json").write_text(json.dumps({"uiTheme": 0}))
    (sd / "CrossHatch/Notes").mkdir(parents=True)
    original = b"# Existing personal note\n- [ ] Keep me\n"
    for name in ("TheList.md", "TheList.md.upload.tmp", "TheList.md.upload.bak"):
        (sd / "CrossHatch/Notes" / name).write_bytes(original + name.encode())
    protected = {
        p: hashlib.sha256(p.read_bytes()).hexdigest()
        for p in (sd / "CrossHatch/Notes").iterdir()
    }
    env = os.environ.copy()
    for k in list(env):
        if (
            k.startswith("CROSSINK_SIMULATOR_SMOKE")
            or k.startswith("CROSSHATCH_")
            or k.startswith("CROSSPOINT_SIM_")
        ):
            env.pop(k)
    env.update(
        SDL_VIDEODRIVER="dummy",
        CROSSPOINT_SIM_SD=str(sd),
        CROSSPOINT_SIM_HTTP_PORT=str(port),
        CROSSPOINT_SIM_INPUT_SCRIPT="1000:DOWN;1400:DOWN;1800:DOWN;2200:ENTER;3200:DOWN;3600:DOWN;4000:ENTER;50000:QUIT",
    )
    with (output / "upload-simulator.log").open("w") as log:
        process = subprocess.Popen(
            [str(program)], cwd=directory, env=env, stdout=log, stderr=subprocess.STDOUT
        )
        try:
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError("Simulator exited before transfer started")
                try:
                    status, _ = request("GET", "/api/status")
                    if status in (200, 404):
                        break
                except (OSError, http.client.HTTPException):
                    pass
                time.sleep(0.1)
            else:
                raise RuntimeError("Simulator upload server did not start")
            payload = b"# Ordinary Markdown\n- [ ] Keep upload working\n"
            status, body = upload("ordinary.md", payload)
            assert status == 200, (status, body)
            assert (sd / "ordinary.md").read_bytes() == payload
            status, body = upload("ordinary.md", b"replacement")
            assert status == 400 and b"already exists" in body, (status, body)
            assert (sd / "ordinary.md").read_bytes() == payload
            status, body = upload("TheList.md", b"replacement", "/CrossHatch/Notes")
            assert status == 400 and b"already exists" in body, (status, body)
            for p, digest in protected.items():
                assert hashlib.sha256(p.read_bytes()).hexdigest() == digest
            # The old per-note size restriction must not apply to any ordinary upload.
            large = b"# Large note\n" + b"Ordinary text\n" * 6000
            status, body = upload("large.md", large, "/CrossHatch/Notes")
            assert status == 200, (status, body)
            assert (sd / "CrossHatch/Notes/large.md").read_bytes() == large
            status, body = request(
                "POST", "/upload", b"", "application/x-www-form-urlencoded"
            )
            assert status == 400, (status, body)
            status, body = request(
                "POST",
                "/mkdir",
                b"path=%2F&name=Books",
                "application/x-www-form-urlencoded",
            )
            assert status == 200, (status, body)
            status, body = upload("book.txt", b"Example book\n", "/Books")
            assert status == 200, (status, body)
            assert (sd / "Books/book.txt").read_bytes() == b"Example book\n"
            # A similarly named new file is ordinary data, with no special replacement/recovery.
            status, body = upload("TheList.md", payload, "/Books")
            assert status == 200, (status, body)
            assert (sd / "Books/TheList.md").read_bytes() == payload
            print(
                "PASS: generic Markdown/text uploads, mkdir, >64 KiB upload, duplicate rejection including former fixed path, empty-request reset, and preservation of note/temp/backup files."
            )
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
