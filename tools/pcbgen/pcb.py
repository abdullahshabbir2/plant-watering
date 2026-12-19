"""Create and finish a KiCad PCB with the pcbnew Python API (run inside kicad/kicad:9.0).

Stages:
  place   -> footprints placed from the board description, nets assigned, outline,
             mounting holes, keepouts and ground zones; writes <name>.kicad_pcb and the
             Specctra DSN for the autorouter.
  finish  -> imports the routed Specctra session, fills zones, saves.
"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pcbnew

import sch
import symlib

FP_DIR = Path("/usr/share/kicad/footprints")


def mm(v: float) -> int:
    return pcbnew.FromMM(v)


def write_project(board, path: Path, margin: float = 0.0):
    """margin is added to every net class clearance: the autorouter works with a little
    extra so rounding in the session import never breaks the real DRC limits."""
    classes = [{
        "name": "Default", "clearance": round(0.2 + margin, 3), "track_width": 0.25, "via_diameter": 0.6,
        "via_drill": 0.3, "diff_pair_gap": 0.25, "diff_pair_width": 0.2,
        "diff_pair_via_gap": 0.25, "microvia_diameter": 0.3, "microvia_drill": 0.1,
        "line_style": 0, "wire_width": 6, "bus_width": 12, "pcb_color": "rgba(0, 0, 0, 0.000)",
        "schematic_color": "rgba(0, 0, 0, 0.000)", "priority": 2147483647,
    }]
    patterns = []
    for i, (name, nc) in enumerate(board.netclasses.items()):
        c = dict(classes[0])
        c.update({"name": name, "clearance": round(nc.get("clearance", 0.2) + margin, 3),
                  "track_width": nc["track"], "via_diameter": nc.get("via", 0.8),
                  "via_drill": nc.get("drill", 0.4), "priority": i})
        classes.append(c)
        patterns += [{"netclass": name, "pattern": n if n in board.power_nets else "/" + n}
                     for n in nc["nets"]]
    pro = {
        "board": {"design_settings": {
            "defaults": {"board_outline_line_width": 0.1, "copper_line_width": 0.2,
                         "silk_line_width": 0.12, "silk_text_size_h": 1.0,
                         "silk_text_size_v": 1.0, "silk_text_thickness": 0.15},
            "rules": {"min_clearance": 0.15, "min_track_width": 0.15,
                      "min_connection": 0.15, "min_via_annular_width": 0.13,
                      "min_via_diameter": 0.4, "min_through_hole_diameter": 0.2,
                      "min_copper_edge_clearance": 0.3, "min_hole_clearance": 0.25,
                      "min_hole_to_hole": 0.25, "min_silk_clearance": 0.0,
                      "min_text_height": 0.8, "min_text_thickness": 0.08,
                      "min_microvia_diameter": 0.2, "min_microvia_drill": 0.1,
                      "solder_mask_to_copper_clearance": 0.0, "max_error": 0.005},
            "rule_severities": {"silk_overlap": "ignore", "silk_over_copper": "warning",
                                "silk_edge_clearance": "warning", "lib_footprint_issues": "ignore",
                                "lib_footprint_mismatch": "ignore", "text_height": "warning",
                                "text_thickness": "warning", "courtyards_overlap": "error",
                                "footprint_type_mismatch": "ignore",
                                "missing_courtyard": "ignore"},
            "track_widths": [], "via_dimensions": [], "diff_pair_dimensions": []}},
        "net_settings": {"classes": classes, "meta": {"version": 4},
                         "netclass_patterns": patterns},
        "meta": {"filename": path.name, "version": 3},
        "schematic": {"legacy_lib_dir": "", "legacy_lib_list": []},
        "sheets": [[sch.root_uuid(board.name), "Root"]],
        "text_variables": {},
    }
    path.write_text(json.dumps(pro, indent=2) + "\n")


def _rect_outline(board_obj, w, h, r):
    """Rounded rectangle on Edge.Cuts with the origin at (0, 0)."""
    def seg(x1, y1, x2, y2):
        s = pcbnew.PCB_SHAPE(board_obj)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(x1), mm(y1)))
        s.SetEnd(pcbnew.VECTOR2I(mm(x2), mm(y2)))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(mm(0.1))
        board_obj.Add(s)

    def arc(cx, cy, sx, sy, ex, ey):
        a = pcbnew.PCB_SHAPE(board_obj)
        a.SetShape(pcbnew.SHAPE_T_ARC)
        a.SetCenter(pcbnew.VECTOR2I(mm(cx), mm(cy)))
        a.SetStart(pcbnew.VECTOR2I(mm(sx), mm(sy)))
        a.SetArcAngleAndEnd(pcbnew.EDA_ANGLE(90, pcbnew.DEGREES_T), True)
        a.SetLayer(pcbnew.Edge_Cuts)
        a.SetWidth(mm(0.1))
        board_obj.Add(a)

    seg(r, 0, w - r, 0)
    seg(w, r, w, h - r)
    seg(w - r, h, r, h)
    seg(0, h - r, 0, r)
    arc(r, r, 0, r, r, 0)
    arc(w - r, r, w - r, 0, w, r)
    arc(w - r, h - r, w, h - r, w - r, h)
    arc(r, h - r, r, h, 0, h - r)


def _zone(board_obj, net, layer, pts, keepout=False, priority=0):
    z = pcbnew.ZONE(board_obj)
    z.SetLayer(layer)
    if keepout:
        z.SetIsRuleArea(True)
        z.SetDoNotAllowTracks(True)
        z.SetDoNotAllowVias(True)
        z.SetDoNotAllowCopperPour(True)
        z.SetDoNotAllowPads(False)
        z.SetDoNotAllowFootprints(False)
        z.SetLayerSet(pcbnew.LSET.AllCuMask())
    else:
        z.SetNet(net)
        z.SetAssignedPriority(priority)
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THT_THERMAL)  # SMD pads solid
        z.SetMinThickness(mm(0.2))
        z.SetThermalReliefGap(mm(0.3))
        z.SetThermalReliefSpokeWidth(mm(0.4))
        z.SetLocalClearance(mm(0.3))
    outline = z.Outline()
    outline.NewOutline()
    for x, y in pts:
        outline.Append(mm(x), mm(y))
    board_obj.Add(z)
    return z


def place(board, parts, out_dir: Path):
    out_dir.mkdir(parents=True, exist_ok=True)
    pcb_path = out_dir / f"{board.name}.kicad_pcb"
    # Create the empty board in a child process: pcbnew caches the project of a saved
    # board, so a LoadBoard in this process would ignore the rules written below.
    subprocess.run([sys.executable, "-c",
                    f"import pcbnew; pcbnew.SaveBoard({str(pcb_path)!r}, pcbnew.BOARD())"],
                   check=True, capture_output=True)
    write_project(board, out_dir / f"{board.name}.kicad_pro", margin=0.01)
    b = pcbnew.LoadBoard(str(pcb_path))
    b.SetCopperLayerCount(board.layers)
    if board.layers == 4:
        b.SetLayerName(pcbnew.In1_Cu, "In1.Cu.GND")
        b.SetLayerName(pcbnew.In2_Cu, "In2.Cu.PWR")
    tb = b.GetTitleBlock()
    tb.SetTitle(board.title)
    tb.SetRevision(board.rev)
    tb.SetCompany(board.company)

    nets = {}

    def net(name):
        # Schematic local labels on the root sheet produce "/NAME"; power symbols are global.
        name = name if name in board.power_nets else "/" + name
        if name not in nets:
            n = pcbnew.NETINFO_ITEM(b, name)
            b.Add(n)
            nets[name] = n
        return nets[name]

    root = sch.root_uuid(board.name)
    for p in parts:
        if p.pcb is None:
            continue
        lib, name = p.footprint.split(":", 1)
        fp = pcbnew.FootprintLoad(str(FP_DIR / f"{lib}.pretty"), name)
        if fp is None:
            raise ValueError(f"{p.ref}: footprint {p.footprint} not found")
        fp.SetReference(p.ref)
        fp.SetValue(p.value)
        fp.SetFPIDAsString(p.footprint)
        fp.SetPath(pcbnew.KIID_PATH(f"/{root}/{sch.symbol_uuid(board.name, p.ref)}"))
        fp.SetSheetname("Root")
        fp.SetSheetfile(f"{board.name}.kicad_sch")
        for k, v in p.fields.items():
            fp.SetField(k, v)
            f = fp.GetFieldByName(k)
            if f is not None:
                f.SetVisible(False)
        if p.dnp:
            fp.SetDNP(True)
        b.Add(fp)
        x, y, rot = p.pcb[0], p.pcb[1], p.pcb[2]
        fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        fp.SetOrientationDegrees(rot)
        if len(p.pcb) > 3 and p.pcb[3] == "B":
            fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_TOP_BOTTOM)
        pin_names = {pn.number: pn.name for pn in symlib.pins(p.symbol)}
        for pad in fp.Pads():
            num = pad.GetNumber()
            n = p.pins.get(num)
            if n:
                pad.SetNet(net(n))
            elif num in pin_names:
                # Same name the schematic netlister gives an unconnected pin.
                pname = pin_names[num]
                label = f"{p.ref}-{pname}-Pad{num}" if pname not in ("", "~") else f"{p.ref}-Pad{num}"
                nc = f"unconnected-({label})"
                if nc not in nets:
                    nets[nc] = pcbnew.NETINFO_ITEM(b, nc)
                    b.Add(nets[nc])
                pad.SetNet(nets[nc])
        fp.Reference().SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        fp.Reference().SetTextThickness(mm(0.12))
        fp.Value().SetVisible(False)

    _rect_outline(b, board.width, board.height, board.corner_radius)

    for i, (x, y) in enumerate(board.mounting_holes):
        fp = pcbnew.FootprintLoad(str(FP_DIR / "MountingHole.pretty"), "MountingHole_3.2mm_M3_Pad")
        fp.SetReference(f"H{i + 1}")
        fp.SetValue("M3")
        fp.SetBoardOnly(True)
        fp.SetExcludedFromBOM(True)
        fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
        fp.Reference().SetVisible(False)
        b.Add(fp)
        for pad in fp.Pads():
            pad.SetNet(net(board.gnd_net))

    for (x1, y1, x2, y2) in board.keepouts:
        _zone(b, None, pcbnew.F_Cu, [(x1, y1), (x2, y1), (x2, y2), (x1, y2)], keepout=True)

    # Ground pours are added after routing (finish), so the autorouter routes ground as
    # ordinary tracks and every ground pad is connected even where a pour gets cut up.
    pcbnew.SaveBoard(str(pcb_path), b)
    b = pcbnew.LoadBoard(str(pcb_path))
    if not pcbnew.ExportSpecctraDSN(b, str(out_dir / f"{board.name}.dsn")):
        raise RuntimeError("DSN export failed")
    return pcb_path


def _seg_dist(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    L = dx * dx + dy * dy
    t = 0.0 if L == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / L))
    cx, cy = ax + t * dx, ay + t * dy
    return ((px - cx) ** 2 + (py - cy) ** 2) ** 0.5


def stitch_ground(board, b, pitch=3.0, via_d=0.6, drill=0.3, clearance=0.5):
    """Drop ground vias on a grid wherever they clear all other copper and parts, so the
    top and bottom pours stay one connected ground after routing cuts them up."""
    gnd = b.FindNet(board.gnd_net)
    t = pcbnew.ToMM
    obstacles = []  # (kind, data, net)
    for tr in b.GetTracks():
        if tr.GetNetname() == board.gnd_net:
            continue
        if tr.GetClass() == "PCB_VIA":
            obstacles.append(("pt", (t(tr.GetPosition().x), t(tr.GetPosition().y)),
                              t(tr.GetWidth(pcbnew.F_Cu)) / 2))
        else:
            obstacles.append(("seg", (t(tr.GetStart().x), t(tr.GetStart().y),
                                      t(tr.GetEnd().x), t(tr.GetEnd().y)), t(tr.GetWidth()) / 2))
    boxes = []
    for fp in b.GetFootprints():
        if fp.GetReference().startswith("H"):
            continue
        cy = fp.GetCourtyard(pcbnew.F_CrtYd if not fp.IsFlipped() else pcbnew.B_CrtYd)
        bb = cy.BBox() if cy.OutlineCount() else fp.GetBoundingBox(False)
        boxes.append((t(bb.GetLeft()), t(bb.GetTop()), t(bb.GetRight()), t(bb.GetBottom())))
        for pad in fp.Pads():
            pb = pad.GetBoundingBox()
            boxes.append((t(pb.GetLeft()), t(pb.GetTop()), t(pb.GetRight()), t(pb.GetBottom())))
    for (x1, y1, x2, y2) in board.keepouts:
        boxes.append((x1, y1, x2, y2))
    for z in b.Zones():
        if z.GetIsRuleArea():
            bb = z.GetBoundingBox()
            boxes.append((t(bb.GetLeft()), t(bb.GetTop()), t(bb.GetRight()), t(bb.GetBottom())))
    for (hx, hy) in board.mounting_holes:
        boxes.append((hx - 3.5, hy - 3.5, hx + 3.5, hy + 3.5))
    r = via_d / 2 + clearance
    added = 0
    y = 2.0
    while y < board.height - 2.0:
        x = 2.0
        while x < board.width - 2.0:
            ok = all(not (bx1 - r < x < bx2 + r and by1 - r < y < by2 + r)
                     for (bx1, by1, bx2, by2) in boxes)
            if ok:
                for kind, d, half in obstacles:
                    dist = ((x - d[0]) ** 2 + (y - d[1]) ** 2) ** 0.5 if kind == "pt" \
                        else _seg_dist(x, y, *d)
                    if dist < half + r:
                        ok = False
                        break
            if ok:
                v = pcbnew.PCB_VIA(b)
                v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
                v.SetWidth(mm(via_d))
                v.SetDrill(mm(drill))
                v.SetNet(gnd)
                b.Add(v)
                added += 1
            x += pitch
        y += pitch
    return added


def repair_layer_changes(b, via_d=0.6, drill=0.3, snap=0.02):
    """Add a via where tracks of one net end on different outer layers at (almost) the
    same point with no via there: the session import occasionally drops one."""
    t = pcbnew.ToMM
    holes = []
    for tr in b.GetTracks():
        if tr.GetClass() == "PCB_VIA":
            holes.append((tr.GetNetname(), t(tr.GetPosition().x), t(tr.GetPosition().y)))
    for fp in b.GetFootprints():
        for pad in fp.Pads():
            if pad.HasHole():
                holes.append((pad.GetNetname(), t(pad.GetPosition().x), t(pad.GetPosition().y)))
    ends = []
    for tr in b.GetTracks():
        if tr.GetClass() != "PCB_VIA":
            for pt in (tr.GetStart(), tr.GetEnd()):
                ends.append((tr.GetNetname(), tr.GetLayer(), t(pt.x), t(pt.y)))

    def near(n, x, y, r):
        return any(hn == n and (hx - x) ** 2 + (hy - y) ** 2 <= r * r for hn, hx, hy in holes)

    added = 0
    for n, layer, x, y in ends:
        if layer != pcbnew.F_Cu or near(n, x, y, 0.6):
            continue
        if any(n2 == n and l2 == pcbnew.B_Cu and (x2 - x) ** 2 + (y2 - y) ** 2 <= snap * snap
               for n2, l2, x2, y2 in ends):
            v = pcbnew.PCB_VIA(b)
            v.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
            v.SetWidth(mm(via_d))
            v.SetDrill(mm(drill))
            v.SetNet(b.FindNet(n))
            b.Add(v)
            holes.append((n, x, y))
            added += 1
    return added


def remove_dangling(b, tol=0.01):
    """Delete track segments with an end that touches nothing of their own net
    (stubs left behind by the router); repeat until none are left."""
    removed = 0
    while True:
        pts = {}
        for tr in b.GetTracks():
            if tr.GetClass() == "PCB_VIA":
                continue
            for pt in (tr.GetStart(), tr.GetEnd()):
                k = (tr.GetNetname(), tr.GetLayer(), round(pt.x / 10000), round(pt.y / 10000))
                pts[k] = pts.get(k, 0) + 1
        vias = [(v.GetNetname(), v.GetPosition(), v.GetWidth(pcbnew.F_Cu) // 2)
                for v in b.GetTracks() if v.GetClass() == "PCB_VIA"]
        pads = [p for fp in b.GetFootprints() for p in fp.Pads()]
        dead = []
        for tr in b.GetTracks():
            if tr.GetClass() == "PCB_VIA":
                continue
            for pt in (tr.GetStart(), tr.GetEnd()):
                k = (tr.GetNetname(), tr.GetLayer(), round(pt.x / 10000), round(pt.y / 10000))
                if pts[k] > 1:
                    continue
                if any(n == tr.GetNetname() and (vp - pt).EuclideanNorm() <= r for n, vp, r in vias):
                    continue
                if any(pd.GetNetname() == tr.GetNetname() and pd.IsOnLayer(tr.GetLayer())
                       and pd.HitTest(pt) for pd in pads):
                    continue
                dead.append(tr)
                break
        if not dead:
            return removed
        for tr in dead:
            b.Remove(tr)
            removed += 1


def add_ground_pours(board, b):
    m = 0.5
    rect = [(m, m), (board.width - m, m), (board.width - m, board.height - m), (m, board.height - m)]
    gnd = b.FindNet(board.gnd_net)
    copper = [pcbnew.F_Cu, pcbnew.B_Cu]
    if board.layers == 4:
        copper += [pcbnew.In1_Cu]
    for z in list(b.Zones()):
        if not z.GetIsRuleArea():
            b.Remove(z)
    for layer in copper:
        _zone(b, gnd, layer, rect)


def finish(board, out_dir: Path, ses: Path | None):
    pcb_path = out_dir / f"{board.name}.kicad_pcb"
    b = pcbnew.LoadBoard(str(pcb_path))
    stitched = 0
    if ses is not None and ses.exists():
        if not pcbnew.ImportSpecctraSES(b, str(ses)):
            raise RuntimeError("SES import failed")
    add_ground_pours(board, b)
    if ses is not None and ses.exists():
        repair_layer_changes(b)
        remove_dangling(b)
        stitched = stitch_ground(board, b)
    filler = pcbnew.ZONE_FILLER(b)
    filler.Fill(b.Zones())
    pcbnew.SaveBoard(str(pcb_path), b)
    write_project(board, out_dir / f"{board.name}.kicad_pro")  # real clearances for DRC
    tracks = [t for t in b.GetTracks() if t.GetClass() == "PCB_TRACK"]
    vias = [t for t in b.GetTracks() if t.GetClass() == "PCB_VIA"]
    unrouted = b.GetConnectivity().GetUnconnectedCount(False)
    return {"tracks": len(tracks), "vias": len(vias), "ground_stitching_vias": stitched,
            "unrouted": unrouted}
