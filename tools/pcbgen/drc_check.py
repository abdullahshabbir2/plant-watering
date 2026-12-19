#!/usr/bin/env python3
"""Summarise a kicad-cli JSON DRC/ERC report and fail on errors.

    drc_check.py report.json [--allow unconnected_items] [--summary out.md]

--allow lets a placed-but-unrouted board pass while every other error still fails.
"""
import argparse
import json
import sys
from collections import Counter


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("report")
    ap.add_argument("--allow", action="append", default=[])
    ap.add_argument("--summary")
    a = ap.parse_args()
    rep = json.load(open(a.report))
    items = list(rep.get("violations", [])) + list(rep.get("unconnected_items", []))
    items += list(rep.get("schematic_parity", []))
    for sheet in rep.get("sheets", []):
        items += sheet.get("violations", [])
    by = Counter((v.get("severity", "error"), v.get("type", "?")) for v in items)
    errors = {t: n for (sev, t), n in by.items() if sev == "error" and t not in a.allow}
    lines = [f"| {sev} | {t} | {n} |" for (sev, t), n in sorted(by.items())]
    text = "| severity | check | count |\n|---|---|---|\n" + ("\n".join(lines) or "| - | none | 0 |")
    print(text)
    if a.summary:
        open(a.summary, "w").write(text + "\n")
    if errors:
        print(f"FAILED: {errors}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
