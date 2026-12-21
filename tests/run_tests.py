"""Compile and run actual C code in isolated folders; no user CSV is touched."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
from http_checks import run as run_http_checks

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "tests" / ".build"
BUILD.mkdir(exist_ok=True)
cc = shlex.split(os.environ.get("CC", "gcc"))
flags = ["-std=c99", "-Wall", "-Wextra", "-Wpedantic", "-Werror"]
flags += shlex.split(os.environ.get("CFLAGS", ""))
for terminal in (False, True):
    name = "regression_terminal" if terminal else "regression_web"
    exe = BUILD / (name + (".exe" if os.name == "nt" else ""))
    command = cc + flags
    if terminal:
        command += ["-DTEST_TERMINAL"]
    command += [str(ROOT / "tests" / "regression.c"), "-o", str(exe)]
    if os.name == "nt" and not terminal:
        command += ["-lws2_32"]
    command += ["-lm"]
    subprocess.run(command, check=True, timeout=60)
    with tempfile.TemporaryDirectory(prefix=name + "_", dir=BUILD) as data:
        print(f"Testing {name}", flush=True)
        subprocess.run([str(exe)], cwd=data, check=True, timeout=60)

exe = BUILD / ("resq_web.exe" if os.name == "nt" else "resq_web")
command = cc + flags + [str(ROOT / "resq_web.c"), "-o", str(exe)]
if os.name == "nt":
    command += ["-lws2_32"]
subprocess.run(command + ["-lm"], check=True, timeout=60)
with tempfile.TemporaryDirectory(prefix="http_", dir=BUILD) as data:
    run_http_checks(exe, ROOT, data)
