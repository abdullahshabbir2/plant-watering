"""Write a KiCad schematic (.kicad_sch) from a Board + Parts description.

Style: every pin gets a short wire stub that ends in a net label (or a power symbol for
power nets). Symbols are placed by hand in the board description, grouped by function.
This label-based style is common for module carrier boards and keeps the generated
sheet readable without auto-routing wires.
"""
from __future__ import annotations

import uuid as _uuid

import symlib
from sexpr import QStr, dumps

STUB = 2.54
GRID = 1.27


def uid(seed: str) -> str:
    return str(_uuid.uuid5(_uuid.NAMESPACE_URL, seed))


def snap(v: float) -> float:
    return round(round(v / GRID) * GRID, 4)


def _font(size=1.27, hide=False, justify=None):
    eff = ["effects", ["font", ["size", size, size]]]
    if justify:
        eff.append(["justify"] + justify.split())
    if hide:
        eff.append(["hide", "yes"])
    return eff


def _prop(name, value, x, y, hide=False, angle=0, justify=None):
    return ["property", QStr(name), QStr(value), ["at", x, y, angle], _font(hide=hide, justify=justify)]


def _power_symbol_id(net: str) -> str:
    return {"GND": "power:GND", "+3V3": "power:+3V3", "+5V": "power:+5V",
            "VBUS": "power:VBUS", "+12V": "power:+12V", "+3.3V": "power:+3.3V",
            "VBAT": "power:+BATT", "+1V8": "power:+1V8"}.get(net, "")


def build(board, parts, project: str) -> str:
    root = uid(f"{project}/root")
    lib_ids = sorted({p.symbol for p in parts} | {"power:PWR_FLAG"} |
                     {_power_symbol_id(n) for p in parts for n in p.pins.values()
                      if n in board.power_nets and _power_symbol_id(n)})
    lib_symbols = ["lib_symbols"] + [symlib.load(l) for l in lib_ids if l]

    items = []
    labels = []
    wires = []
    nocon = []
    pwr_count = 0
    net_pin_types = {}

    def power_symbol(net, x, y, outward, key):
        nonlocal pwr_count
        lid = _power_symbol_id(net)
        dx, dy = outward
        # GND symbols hang below the point; supply symbols stand above it.
        if net == "GND":
            rot = {(0, 1): 0, (0, -1): 180, (1, 0): 90, (-1, 0): 270}[(dx, dy)]
        else:
            rot = {(0, -1): 0, (0, 1): 180, (1, 0): 270, (-1, 0): 90}[(dx, dy)]
        pwr_count += 1
        ref = f"#PWR{pwr_count:03d}"
        items.append(_instance(lid, ref, net, "", x, y, rot, project, root, key, power=True))

    for part in parts:
        sx, sy = snap(part.sch[0]), snap(part.sch[1])
        pins = {p.number: p for p in symlib.pins(part.symbol)}
        missing = set(part.pins) - set(pins)
        if missing:
            raise ValueError(f"{part.ref}: unknown pins {sorted(missing)} on {part.symbol}")
        for num, pin in pins.items():
            px, py = round(sx + pin.x, 4), round(sy - pin.y, 4)
            net = part.pins.get(num)
            if not net:
                if pin.etype != "no_connect":
                    nocon.append(["no_connect", ["at", px, py], ["uuid", uid(f"{project}/nc/{part.ref}/{num}")]])
                continue
            net_pin_types.setdefault(net, set()).add(pin.etype)
            dx, dy = pin.outward()
            ex, ey = round(px + dx * STUB, 4), round(py + dy * STUB, 4)
            wires.append(["wire", ["pts", ["xy", px, py], ["xy", ex, ey]],
                          ["stroke", ["width", 0], ["type", "default"]],
                          ["uuid", uid(f"{project}/w/{part.ref}/{num}")]])
            if net in board.power_nets and _power_symbol_id(net):
                power_symbol(net, ex, ey, (dx, dy), f"{part.ref}/{num}")
            else:
                ang = {(-1, 0): 180, (1, 0): 0, (0, -1): 90, (0, 1): 270}[(dx, dy)]
                just = "right bottom" if ang in (180, 270) else "left bottom"
                labels.append(["label", QStr(net), ["at", ex, ey, ang], _font(justify=just),
                               ["uuid", uid(f"{project}/l/{part.ref}/{num}")]])
        items.append(_part_instance(part, sx, sy, project, root))

    # PWR_FLAG on nets with no power output driving them (ERC "power pin not driven").
    flag_x, flag_y = 20.32, 20.32
    for i, (net, types) in enumerate(sorted(net_pin_types.items())):
        drawn_as_power = net in board.power_nets and _power_symbol_id(net)
        if ("power_in" in types or drawn_as_power) and "power_out" not in types:
            x, y = snap(flag_x + i * 15.24), snap(flag_y)
            items.append(_instance("power:PWR_FLAG", f"#FLG{i + 1:02d}", "PWR_FLAG", "", x, y, 0,
                                   project, root, f"flag/{net}", power=True))
            wires.append(["wire", ["pts", ["xy", x, y], ["xy", x, y + STUB]],
                          ["stroke", ["width", 0], ["type", "default"]], ["uuid", uid(f"{project}/fw/{net}")]])
            if net in board.power_nets and _power_symbol_id(net):
                power_symbol(net, x, y + STUB, (0, 1), f"flag/{net}")
            else:
                labels.append(["label", QStr(net), ["at", x, y + STUB, 270], _font(justify="right bottom"),
                               ["uuid", uid(f"{project}/fl/{net}")]])

    texts = [["text", QStr(t), ["exclude_from_sim", "no"], ["at", snap(x), snap(y), 0],
              _font(size=1.524, justify="left top"), ["uuid", uid(f"{project}/t/{i}")]]
             for i, (x, y, t) in enumerate(board.notes)]

    doc = ["kicad_sch", ["version", 20250114], ["generator", QStr("eeschema")],
           ["generator_version", QStr("9.0")], ["uuid", root], ["paper", QStr(board.sheet)],
           ["title_block", ["title", QStr(board.title)], ["rev", QStr(board.rev)],
            ["company", QStr(board.company)],
            ["comment", 1, QStr("Generated by tools/pcbgen from the board description; edit the description, not this file")]],
           lib_symbols] + texts + wires + labels + nocon + items + [
           ["sheet_instances", ["path", QStr("/"), ["page", QStr("1")]]], ["embedded_fonts", "no"]]
    return dumps(doc) + "\n"


def _part_instance(part, x, y, project, root):
    bb = symlib.bbox(part.symbol)
    top = snap(y - bb[3] - 2.54)
    bot = snap(y - bb[1] + 2.54)
    inst = _instance(part.symbol, part.ref, part.value, part.footprint, x, y, 0, project, root,
                     part.ref, ref_at=(x, top), val_at=(x, bot), dnp=part.dnp, in_bom=part.in_bom,
                     extra=part.fields, datasheet=part.datasheet, description=part.description)
    for p in symlib.pins(part.symbol):
        inst.insert(-1, ["pin", QStr(p.number), ["uuid", uid(f"{project}/pin/{part.ref}/{p.number}")]])
    return inst


def _instance(lib_id, ref, value, footprint, x, y, rot, project, root, key, power=False,
              ref_at=None, val_at=None, dnp=False, in_bom=True, extra=None, datasheet="~",
              description=""):
    u = uid(f"{project}/sym/{key}/{ref}")
    ref_at = ref_at or (x, y - 3.81)
    val_at = val_at or (x, y + (3.81 if not power else -3.81))
    node = ["symbol", ["lib_id", QStr(lib_id)], ["at", x, y, rot], ["unit", 1],
            ["exclude_from_sim", "no"], ["in_bom", "no" if (power or not in_bom) else "yes"],
            ["on_board", "no" if power else "yes"], ["dnp", "yes" if dnp else "no"],
            ["uuid", u],
            _prop("Reference", ref, ref_at[0], ref_at[1], hide=power),
            _prop("Value", value, val_at[0], val_at[1], hide=(lib_id == "power:PWR_FLAG")),
            _prop("Footprint", footprint, x, y, hide=True),
            _prop("Datasheet", datasheet, x, y, hide=True),
            _prop("Description", description, x, y, hide=True)]
    for k, v in (extra or {}).items():
        node.append(_prop(k, v, x, y, hide=True))
    node.append(["instances", ["project", QStr(project),
                               ["path", QStr("/" + root), ["reference", QStr(ref)], ["unit", 1]]]])
    return node


def symbol_uuid(project: str, ref: str) -> str:
    return uid(f"{project}/sym/{ref}/{ref}")


def root_uuid(project: str) -> str:
    return uid(f"{project}/root")
