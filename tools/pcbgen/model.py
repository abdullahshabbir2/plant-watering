"""Board description used by the schematic and PCB generators."""
from __future__ import annotations

from dataclasses import dataclass, field


@dataclass
class Part:
    ref: str
    symbol: str                  # "Lib:Name"
    value: str
    footprint: str               # "Lib:Name"
    pins: dict                   # pin number -> net name ("" or None: not connected)
    sch: tuple                   # (x, y) in mm on the schematic sheet
    pcb: tuple = None            # (x, y, rotation_deg[, "B" for bottom side])
    fields: dict = field(default_factory=dict)   # MPN, Manufacturer, LCSC, ...
    dnp: bool = False
    in_bom: bool = True
    datasheet: str = "~"
    description: str = ""


@dataclass
class Board:
    name: str
    title: str
    rev: str
    company: str
    width: float
    height: float
    layers: int = 2
    corner_radius: float = 2.0
    mounting_holes: list = field(default_factory=list)   # [(x, y)] M3
    keepouts: list = field(default_factory=list)          # [(x1, y1, x2, y2)] no copper
    gnd_net: str = "GND"
    power_nets: tuple = ("GND",)                          # nets drawn with power symbols
    netclasses: dict = field(default_factory=dict)        # name -> dict(track, clearance, via, drill, nets=[...])
    notes: list = field(default_factory=list)             # text blocks on the schematic: (x, y, text)
    sheet: str = "A3"
    zones_all_layers: bool = True
