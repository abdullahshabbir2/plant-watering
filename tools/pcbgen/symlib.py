"""Load KiCad library symbols, flatten 'extends', and list pins with positions."""
from __future__ import annotations

import copy
import math
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path

from sexpr import QStr, find, find_all, parse

SYM_DIR = Path("/usr/share/kicad/symbols")


@dataclass
class Pin:
    number: str
    name: str
    etype: str      # power_in, power_out, passive, input, output, bidirectional, no_connect, ...
    x: float        # connection point in symbol coordinates (y up)
    y: float
    angle: float
    hidden: bool

    def outward(self):
        """Unit vector pointing away from the body, in schematic coordinates (y down)."""
        a = math.radians(self.angle)
        return (-round(math.cos(a)), round(math.sin(a)))


@lru_cache(maxsize=None)
def _lib(lib: str):
    return parse((SYM_DIR / f"{lib}.kicad_sym").read_text())


def _raw(lib: str, name: str):
    for s in find_all(_lib(lib), "symbol"):
        if s[1] == name:
            return s
    raise KeyError(f"{lib}:{name} not found")


def load(lib_id: str):
    """Return the flattened symbol definition named 'Lib:Name' (for lib_symbols)."""
    lib, name = lib_id.split(":", 1)
    sym = copy.deepcopy(_raw(lib, name))
    ext = find(sym, "extends")
    if ext is not None:
        parent = load(f"{lib}:{ext[1]}")
        pname = parent[1].split(":", 1)[1]
        merged = [x for x in parent if not (isinstance(x, list) and x and x[0] == "property")]
        # child properties override the parent's
        child_props = {p[1]: p for p in find_all(sym, "property")}
        parent_props = [p for p in find_all(parent, "property") if p[1] not in child_props]
        body = [x for x in merged[2:]]
        for sub in find_all(body, "symbol"):
            sub[1] = QStr(sub[1].replace(pname, name, 1))
        sym = ["symbol", QStr(name)] + parent_props + list(child_props.values()) + body
        sym = [x for x in sym if not (isinstance(x, list) and x and x[0] == "extends")]
    sym[1] = QStr(lib_id)
    return sym


def pins(lib_id: str, unit: int = 1):
    sym = load(lib_id)
    name = lib_id.split(":", 1)[1]
    out = []
    for sub in find_all(sym, "symbol"):
        sub_name = str(sub[1])
        parts = sub_name.rsplit("_", 2)
        u = int(parts[-2]) if len(parts) == 3 and parts[-2].isdigit() else 0
        if u not in (0, unit):
            continue
        for p in find_all(sub, "pin"):
            at = find(p, "at")
            nm = find(p, "name")
            num = find(p, "number")
            hide = find(p, "hide")
            out.append(Pin(str(num[1]), str(nm[1]), p[1], float(at[1]), float(at[2]),
                           float(at[3]) if len(at) > 3 else 0.0,
                           hide is not None and (len(hide) == 1 or hide[1] == "yes")))
    return out


def bbox(lib_id: str):
    """Rough body extent from pins and rectangles (symbol coordinates)."""
    xs, ys = [], []
    for p in pins(lib_id):
        xs.append(p.x)
        ys.append(p.y)
    sym = load(lib_id)

    def walk(n):
        if isinstance(n, list):
            if n and n[0] in ("start", "end", "xy") and len(n) >= 3:
                try:
                    xs.append(float(n[1]))
                    ys.append(float(n[2]))
                except ValueError:
                    pass
            for c in n:
                walk(c)
    walk(sym)
    return (min(xs, default=0), min(ys, default=0), max(xs, default=0), max(ys, default=0))
