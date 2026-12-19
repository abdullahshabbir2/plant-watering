#!/usr/bin/env python3
"""Six week soak test: log the device and evaluate it against the targets.

Record (leave running on a Raspberry Pi or a PC next to the plants):
    python3 tools/soak_logger.py record --url http://plantwater --out soak.csv --every 300

Evaluate (any time, also while recording):
    python3 tools/soak_logger.py report soak.csv

Targets from the project summary (build targets, not results):
  * no missed watering over 6 weeks: a pot never stays below its low threshold for more
    than 2 hours unless the reservoir lockout or the daily cap explains it
  * about 12 litres used in total
  * moisture within the configured band 95 % of the time
"""
from __future__ import annotations

import argparse
import csv
import json
import sys
import time
import urllib.request
from datetime import datetime, timezone

FIELDS = ["ts", "pot", "moisture", "low", "high", "state", "used_today_ml", "reservoir_ok",
          "pump_fault"]
MISS_HOURS = 2.0


def record(url: str, out: str, every: int) -> None:
    with open(out, "a", newline="") as f:
        w = csv.writer(f)
        if f.tell() == 0:
            w.writerow(FIELDS)
        while True:
            try:
                with urllib.request.urlopen(url.rstrip("/") + "/api/status", timeout=10) as r:
                    st = json.load(r)
                ts = int(time.time())
                for p in st["pots"]:
                    w.writerow([ts, p["id"], p["moisture"], p["low"], p["high"], p["state"],
                                p["used_today_ml"], int(st["reservoir_ok"]),
                                int(st["pump"]["fault"])])
                f.flush()
            except (OSError, ValueError, KeyError) as e:
                print(f"{datetime.now().isoformat()} poll failed: {e}", file=sys.stderr)
            time.sleep(every)


def report(path: str) -> int:
    rows = list(csv.DictReader(open(path)))
    if not rows:
        print("no data")
        return 1
    by_pot: dict[int, list[dict]] = {}
    for r in rows:
        by_pot.setdefault(int(r["pot"]), []).append(r)
    t0 = min(int(r["ts"]) for r in rows)
    t1 = max(int(r["ts"]) for r in rows)
    print(f"span: {(t1 - t0) / 86400:.1f} days "
          f"({datetime.fromtimestamp(t0, timezone.utc):%Y-%m-%d} .. "
          f"{datetime.fromtimestamp(t1, timezone.utc):%Y-%m-%d})")
    total_ml = 0.0
    ok = True
    for pot, rs in sorted(by_pot.items()):
        rs.sort(key=lambda r: int(r["ts"]))
        in_band = valid = 0
        below_since = None
        misses = 0
        day_max: dict[str, float] = {}
        for r in rs:
            ts = int(r["ts"])
            day = datetime.fromtimestamp(ts).strftime("%Y-%m-%d")
            day_max[day] = max(day_max.get(day, 0.0), float(r["used_today_ml"]))
            if r["moisture"] in ("", "None"):
                continue
            m, lo, hi = float(r["moisture"]), float(r["low"]), float(r["high"])
            valid += 1
            in_band += lo - 1 <= m <= hi + 5
            excused = r["state"] == "capped" or r["reservoir_ok"] == "0"
            if m < lo and not excused:
                below_since = below_since or ts
                if ts - below_since > MISS_HOURS * 3600:
                    misses += 1
                    below_since = None
            else:
                below_since = None
        ml = sum(day_max.values())
        total_ml += ml
        share = 100.0 * in_band / valid if valid else 0.0
        ok &= misses == 0 and share >= 95.0
        print(f"pot {pot}: in band {share:5.1f} %  missed waterings {misses}  "
              f"water {ml / 1000:.2f} l")
    print(f"total water: {total_ml / 1000:.2f} l")
    print("targets met" if ok else "targets NOT met")
    return 0 if ok else 2


def main() -> int:
    ap = argparse.ArgumentParser(description="soak test logger and report")
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("record")
    r.add_argument("--url", required=True)
    r.add_argument("--out", default="soak.csv")
    r.add_argument("--every", type=int, default=300)
    p = sub.add_parser("report")
    p.add_argument("csv")
    a = ap.parse_args()
    if a.cmd == "record":
        record(a.url, a.out, a.every)
        return 0
    return report(a.csv)


if __name__ == "__main__":
    sys.exit(main())
