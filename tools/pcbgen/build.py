"""Generate schematic and PCB for a board description module.

Inside the KiCad container:
    python3 build.py sch    <spec.py> <out_dir>
    python3 build.py place  <spec.py> <out_dir>
    python3 build.py finish <spec.py> <out_dir> [routed.ses]
"""
from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))


def load_spec(path):
    spec = importlib.util.spec_from_file_location("board_spec", path)
    mod = importlib.util.module_from_spec(spec)
    sys.path.insert(0, str(Path(path).parent))
    spec.loader.exec_module(mod)
    return mod.BOARD, mod.PARTS


def check_nets(parts):
    """Every net needs at least two connections; flag typos early."""
    count = {}
    for p in parts:
        for n in p.pins.values():
            if n:
                count[n] = count.get(n, 0) + 1
    single = sorted(n for n, c in count.items() if c < 2)
    if single:
        raise SystemExit(f"nets with a single connection (typo?): {single}")
    return count


def write_bom(board, parts, out_dir: Path):
    groups = {}
    for p in parts:
        if not p.in_bom:
            continue
        key = (p.value, p.footprint, p.fields.get("MPN", ""))
        groups.setdefault(key, []).append(p)
    rows = ["Qty,References,Value,Footprint,Manufacturer,MPN,LCSC,DNP"]
    for (value, fp, mpn), ps in sorted(groups.items(), key=lambda kv: kv[1][0].ref):
        refs = " ".join(sorted((p.ref for p in ps), key=lambda r: (r.rstrip("0123456789"),
                                                                     int("0" + r[len(r.rstrip("0123456789")):]))))
        f = ps[0].fields
        rows.append(f'{len(ps)},"{refs}","{value}","{fp.split(":")[1]}","{f.get("Manufacturer", "")}",'
                    f'"{mpn}","{f.get("LCSC", "")}",{"yes" if ps[0].dnp else ""}')
    (out_dir / "bom.csv").write_text("\n".join(rows) + "\n")


def main():
    stage, spec_path, out = sys.argv[1], sys.argv[2], Path(sys.argv[3])
    board, parts = load_spec(spec_path)
    out.mkdir(parents=True, exist_ok=True)
    if stage == "sch":
        import sch
        nets = check_nets(parts)
        (out / f"{board.name}.kicad_sch").write_text(sch.build(board, parts, board.name))
        write_bom(board, parts, out)
        print(f"schematic: {len(parts)} parts, {len(nets)} nets")
    elif stage == "place":
        import pcb
        pcb.place(board, parts, out)
        print("placed; DSN written")
    elif stage == "finish":
        import pcb
        ses = Path(sys.argv[4]) if len(sys.argv) > 4 else None
        stats = pcb.finish(board, out, ses)
        (out / "route_stats.json").write_text(json.dumps(stats, indent=2) + "\n")
        print(f"finished: {stats}")
    else:
        raise SystemExit(f"unknown stage {stage}")


if __name__ == "__main__":
    main()
