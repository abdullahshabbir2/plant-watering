"""Fixtures for the device level tests.

Two targets:
  * Simulator (default, used in CI): tools/mock_device.py is started on a free port.
    Only API contract tests run there (`-m "not hardware"`).
  * Real board: set PW_DEVICE_URL=http://<ip> and PW_TOKEN=<api token>, flash the HIL
    build (firmware/sdkconfig.hil) and run `pytest tests/hil -m hardware`.
"""
from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SIM_TOKEN = "0123456789abcdef0123456789abcdef"


def pytest_configure(config):
    config.addinivalue_line("markers", "hardware: needs a real board and a bench setup")


class Device:
    def __init__(self, url: str, token: str):
        self.url = url.rstrip("/")
        self.token = token

    def request(self, method: str, path: str, body=None, token: str | None = "default"):
        data = None if body is None else json.dumps(body).encode()
        req = urllib.request.Request(self.url + path, data=data, method=method)
        if body is not None:
            req.add_header("Content-Type", "application/json")
        tok = self.token if token == "default" else token
        if tok:
            req.add_header("Authorization", f"Bearer {tok}")
        try:
            with urllib.request.urlopen(req, timeout=10) as r:
                raw = r.read()
                status = r.status
        except urllib.error.HTTPError as e:
            raw, status = e.read(), e.code
        try:
            return status, json.loads(raw)
        except ValueError:
            return status, raw.decode(errors="replace")

    def get(self, path):
        return self.request("GET", path)

    def post(self, path, body=None, token="default"):
        return self.request("POST", path, body if body is not None else {}, token)

    def status(self):
        code, st = self.get("/api/status")
        assert code == 200
        return st

    def wait_for(self, predicate, timeout_s: float, poll_s: float = 0.5):
        end = time.time() + timeout_s
        last = None
        while time.time() < end:
            last = self.status()
            if predicate(last):
                return last
            time.sleep(poll_s)
        raise AssertionError(f"condition not met within {timeout_s}s, last status: {last}")


def _free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@pytest.fixture(scope="session")
def device():
    url = os.environ.get("PW_DEVICE_URL")
    if url:
        yield Device(url, os.environ.get("PW_TOKEN", ""))
        return
    port = _free_port()
    proc = subprocess.Popen([sys.executable, str(ROOT / "tools/mock_device.py"), "--port",
                             str(port), "--speed", "30"], stdout=subprocess.PIPE)
    dev = Device(f"http://127.0.0.1:{port}", SIM_TOKEN)
    for _ in range(50):
        try:
            if dev.get("/api/health")[0] == 200:
                break
        except OSError:
            time.sleep(0.1)
    yield dev
    proc.terminate()
    proc.wait(timeout=5)


@pytest.fixture
def on_hardware():
    if not os.environ.get("PW_DEVICE_URL"):
        pytest.skip("needs PW_DEVICE_URL pointing at a real board")
