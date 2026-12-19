#!/usr/bin/env python3
"""Device simulator that speaks the firmware's HTTP API.

Purpose: develop the dashboard and the HIL test suite without hardware, and run
the API contract tests in CI. It is a separate, simplified model of the device;
it does NOT validate the firmware itself (the firmware logic is covered by the
Unity tests in firmware/test and, on hardware, by tests/hil against a real board).

    python3 tools/mock_device.py --port 8080 [--speed 60]

--speed multiplies simulated time (60 = one simulated minute per second).
The API token is printed at start up.
"""
from __future__ import annotations

import argparse
import json
import math
import random
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

ROOT = Path(__file__).resolve().parent.parent
TOKEN = "0123456789abcdef0123456789abcdef"
POTS = 3


class Sim:
    """Very small plant + controller model mirroring firmware/components/control/watering.c."""

    def __init__(self, speed: float):
        self.lock = threading.Lock()
        self.speed = speed
        self.t0 = time.time()
        self.sim_t = time.time()
        self.moisture = [42.0, 58.0, 33.0]
        self.dry_per_h = [0.6, 1.1, 1.6]
        self.cfg = {
            "sample_period_s": 60, "log_period_s": 600, "tz": "CET-1CEST,M3.5.0,M10.5.0/3",
            "hostname": "plantwater", "ota_url": "",
            "pots": [{"enabled": True, "low": 35, "high": 55, "max_pump_s": 10, "soak_min": 30,
                      "daily_cap_ml": 500, "flow_ml_per_s": 2.0} for _ in range(POTS)],
        }
        self.state = ["idle"] * POTS
        self.state_since = [self.sim_t] * POTS
        self.used = [0.0] * POTS
        self.bursts = [0] * POTS
        self.last_watered = [None] * POTS
        self.last_stop = ["none"] * POTS
        self.pump_pot = None
        self.burst_end = 0.0
        self.manual = [None] * POTS
        self.reservoir_ok = True
        self.pump_fault = False
        self.calib = [{"dry_mv": 2450, "wet_mv": 1150, "user": False} for _ in range(POTS)]
        self.history = []
        self.day = int(self.sim_t // 86400)
        self._seed_history()

    def _seed_history(self):
        """Two days of plausible history so the chart is not empty on start."""
        m = [44.0, 50.0, 40.0]
        t = self.sim_t - 2 * 86400
        while t < self.sim_t:
            water = [0, 0, 0]
            for p in range(POTS):
                m[p] -= self.dry_per_h[p] / 6
                if m[p] < 35:
                    m[p] += 9
                    water[p] = 20
            self.history.append([int(t), *[round(x) for x in m], *water, 4])
            t += 600

    def mv(self, p):
        c = self.calib[p]
        return int(c["dry_mv"] - (c["dry_mv"] - c["wet_mv"]) * self.moisture[p] / 100)

    def step(self, dt):
        cfg = self.cfg["pots"]
        self.sim_t += dt
        day = int(self.sim_t // 86400)
        if day != self.day:
            self.day = day
            self.used = [0.0] * POTS
            self.bursts = [0] * POTS
            self.state = ["idle" if s == "capped" else s for s in self.state]
        for p in range(POTS):
            self.moisture[p] = max(0.0, self.moisture[p] - self.dry_per_h[p] * dt / 3600)
        if self.pump_pot is not None:
            p = self.pump_pot
            run = min(dt, max(0.0, self.burst_end - (self.sim_t - dt)))
            self.moisture[p] = min(100.0, self.moisture[p] + 0.45 * run)
            self.used[p] += cfg[p]["flow_ml_per_s"] * run
            reason = None
            if not self.reservoir_ok:
                reason = "reservoir"
            elif self.pump_fault:
                reason = "pump_fault"
            elif self.manual[p] is None and self.moisture[p] >= cfg[p]["high"]:
                reason = "reached_high"
            elif self.sim_t >= self.burst_end:
                reason = "burst_time"
            if reason:
                if self.used[p] >= cfg[p]["daily_cap_ml"]:
                    reason = "daily_cap"
                self.state[p] = {"reached_high": "idle", "daily_cap": "capped"}.get(
                    reason, "idle" if self.manual[p] else "soaking")
                self.state_since[p] = self.sim_t
                self.last_stop[p] = reason
                self.last_watered[p] = int(self.sim_t)
                self.manual[p] = None
                self.pump_pot = None
        for p in range(POTS):
            c = cfg[p]
            if not c["enabled"]:
                self.state[p] = "disabled"
                continue
            if self.state[p] == "disabled":
                self.state[p] = "idle"
            if self.state[p] == "idle" and (self.manual[p] or self.moisture[p] < c["low"]):
                self.state[p] = "pending"
            if self.state[p] == "soaking" and self.sim_t - self.state_since[p] >= c["soak_min"] * 60:
                self.state[p] = "pending" if self.moisture[p] < c["high"] else "idle"
        if self.pump_pot is None and self.reservoir_ok and not self.pump_fault:
            pend = [p for p in range(POTS) if self.state[p] == "pending"]
            if pend:
                p = min(pend, key=lambda i: (self.manual[i] is None, self.moisture[i]))
                c = cfg[p]
                left = (c["daily_cap_ml"] - self.used[p]) / c["flow_ml_per_s"]
                burst = min(self.manual[p] or c["max_pump_s"], 10.0, left)
                if burst < 0.5:
                    self.state[p] = "capped"
                else:
                    self.pump_pot = p
                    self.burst_end = self.sim_t + burst
                    self.state[p] = "watering"
                    self.bursts[p] += 1
        if not self.history or self.sim_t - self.history[-1][0] >= self.cfg["log_period_s"]:
            self.history.append([int(self.sim_t), *[round(x) for x in self.moisture], 0, 0, 0, 4])
            self.history = self.history[-6048:]

    def run(self):
        last = time.time()
        while True:
            time.sleep(0.2)
            now = time.time()
            with self.lock:
                dt = (now - last) * self.speed
                while dt > 0:
                    s = min(dt, 1.0)
                    self.step(s)
                    dt -= s
            last = now

    def status(self):
        cfg = self.cfg["pots"]
        return {
            "fw": "1.0.0-sim", "uptime_s": int(time.time() - self.t0), "time_synced": True,
            "time": int(self.sim_t), "heap_free": 150000,
            "wifi": {"connected": True, "portal": False, "ip": "127.0.0.1", "rssi": -58},
            "reservoir_ok": self.reservoir_ok, "dry_run_lockout": not self.reservoir_ok,
            "pump": {"running": self.pump_pot is not None,
                     "pot": None if self.pump_pot is None else self.pump_pot + 1,
                     "fault": self.pump_fault, "watchdog_trips": 0},
            "pots": [{
                "id": p + 1, "moisture": round(self.moisture[p]), "raw_mv": self.mv(p),
                "sensor": "ok", "calibrated": self.calib[p]["user"], "state": self.state[p],
                "low": cfg[p]["low"], "high": cfg[p]["high"],
                "used_today_ml": int(self.used[p]), "daily_cap_ml": cfg[p]["daily_cap_ml"],
                "bursts_today": self.bursts[p], "last_watered": self.last_watered[p],
                "last_stop": self.last_stop[p]} for p in range(POTS)],
            "history": {"records": len(self.history), "capacity": 8064,
                        "period_s": self.cfg["log_period_s"]},
            "ota": {"progress": 0, "status": "idle"},
        }


def make_handler(sim: Sim):
    class Handler(BaseHTTPRequestHandler):
        server_version = "plantwater-sim/1.0"

        def log_message(self, fmt, *args):  # quiet
            pass

        def _send(self, code, body, ctype="application/json"):
            data = body if isinstance(body, bytes) else json.dumps(body).encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def _auth(self):
            if self.headers.get("Authorization") != f"Bearer {TOKEN}":
                self._send(401, {"error": "missing or wrong API token"})
                return False
            return True

        def _json(self):
            n = int(self.headers.get("Content-Length") or 0)
            if n <= 0 or n > 1024:
                self._send(400, {"error": "body must be 1..1024 bytes of JSON"})
                return None
            try:
                body = json.loads(self.rfile.read(n))
            except ValueError:
                body = None
            if not isinstance(body, dict):
                self._send(400, {"error": "invalid JSON object"})
                return None
            return body

        def do_GET(self):
            u = urlparse(self.path)
            if u.path in ("/", "/index.html"):
                return self._send(200, (ROOT / "web/index.html").read_bytes(), "text/html")
            if u.path == "/chart.umd.min.js":
                return self._send(200, (ROOT / "web/vendor/chart.umd.min.js").read_bytes(),
                                  "application/javascript")
            if u.path == "/api/health":
                return self._send(200, b"ok", "text/plain")
            with sim.lock:
                if u.path == "/api/status":
                    return self._send(200, sim.status())
                if u.path == "/api/config":
                    return self._send(200, sim.cfg)
                if u.path == "/api/history":
                    hours = int(parse_qs(u.query).get("hours", ["24"])[0])
                    cut = sim.sim_t - hours * 3600
                    rec = [r for r in reversed(sim.history) if r[0] >= cut]
                    return self._send(200, {"order": "newest_first",
                                            "fields": ["ts", "m1", "m2", "m3", "w1", "w2", "w3",
                                                       "flags"], "records": rec})
            self._send(404, {"error": "not found"})

        def do_POST(self):
            u = urlparse(self.path)
            if not self._auth():
                return
            if u.path == "/api/fault/clear":
                with sim.lock:
                    sim.pump_fault = False
                return self._send(200, {"cleared": True})
            body = self._json()
            if body is None:
                return
            with sim.lock:
                if u.path == "/api/water":
                    p, s = body.get("pot"), body.get("seconds")
                    if p not in (1, 2, 3) or not isinstance(s, (int, float)) or not 0.5 <= s <= 10:
                        return self._send(400, {"error": "need pot 1..3 and seconds 0.5..10"})
                    sim.manual[p - 1] = float(s)
                    return self._send(202, {"queued": True})
                if u.path == "/api/calibrate":
                    p, pt = body.get("pot"), body.get("point")
                    if p not in (1, 2, 3) or pt not in ("dry", "wet"):
                        return self._send(400, {"error": "need pot 1..3 and point dry|wet"})
                    c = dict(sim.calib[p - 1])
                    mv = sim.mv(p - 1)
                    c["dry_mv" if pt == "dry" else "wet_mv"] = mv
                    if c["dry_mv"] - c["wet_mv"] < 300:
                        return self._send(409, {"error": "capture rejected: dry must be at "
                                                         "least 300 mV above wet"})
                    c["user"] = True
                    sim.calib[p - 1] = c
                    return self._send(200, {"pot": p, "captured_mv": mv, "dry_mv": c["dry_mv"],
                                            "wet_mv": c["wet_mv"]})
                if u.path == "/api/config":
                    new = json.loads(json.dumps(sim.cfg))
                    for i, pc in enumerate(body.get("pots", [])):
                        new["pots"][i].update(pc)
                    for k in ("sample_period_s", "log_period_s", "tz", "hostname", "ota_url"):
                        if k in body:
                            new[k] = body[k]
                    for pc in new["pots"]:
                        if not (1 <= pc["low"] and pc["low"] + 5 <= pc["high"] <= 100
                                and 0.5 <= pc["max_pump_s"] <= 10):
                            return self._send(400, {"error": "field missing, wrong type or "
                                                             "out of range"})
                    sim.cfg = new
                    return self._send(200, sim.cfg)
                if u.path == "/api/debug/stall":
                    sim.pump_fault = sim.pump_pot is not None
                    sim.pump_pot = None
                    return self._send(202, {"stalling": True})
            self._send(404, {"error": "not found"})

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--speed", type=float, default=1.0)
    args = ap.parse_args()
    sim = Sim(args.speed)
    threading.Thread(target=sim.run, daemon=True).start()
    srv = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(sim))
    print(f"simulated device on http://127.0.0.1:{args.port}/  token {TOKEN}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
