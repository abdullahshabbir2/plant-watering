# Driver board

KiCad 9 project generated from a Python description: `driver_board/board.py` lists every part, its symbol, footprint, pin to net map, schematic position and board position. `tools/pcbgen` turns that into the schematic, the PCB and the BOM. Edit `board.py` and rerun the build rather than editing the KiCad files by hand, or the next run overwrites the change.

```sh
hardware/build.sh                 # schematic, ERC, placement, Freerouting, DRC, outputs
ROUTE=0 hardware/build.sh         # same without routing (DRC accepts unrouted nets, no Gerbers)
KEEP_LAYOUT=1 hardware/build.sh   # keep the committed layout, check and export (what CI runs)
```

Needs Docker (`kicad/kicad:9.0`); routing also needs Java 21 and downloads Freerouting 2.1.0 from its GitHub release.

## 3D models

Every footprint on the board has its official KiCad 3D model; `tools/pcbgen/fetch_3d_models.sh` pulls only those files from the kicad-packages3D library (sparse clone) and the build renders top, bottom and isometric views into `fab/`. Parts were chosen so that none is missing a model (the USB-C receptacle is a GCT USB4105-GF-A and the polyfuse a 1206 part for that reason).

## What was checked

| Check | Result |
|---|---|
| ERC | 0 errors, 0 warnings ([reports/erc.md](driver_board/reports/erc.md)) |
| Schematic to PCB parity | clean |
| DRC | 0 errors, 0 unconnected items, 2 silkscreen warnings ([reports/drc.md](driver_board/reports/drc.md)) |
| Routing | autorouted with Freerouting 2.1.0: 628 segments, 163 vias (123 ground stitching), ground pours on both layers |

Gerbers are only exported when the board routes with zero unconnected items. Not done yet: fabrication, assembly, and a human review of the autorouted result. Before ordering, look over the pump current paths, the antenna keepout and the USB pair, and check MPNs and stock in `bom.csv`.

How the generator gets a DRC clean board: ground is routed as ordinary tracks by Freerouting (so every ground pad is connected even where a pour is cut up), pours are added afterwards, a 3 mm grid of ground stitching vias is dropped wherever it clears other copper, and the router works with 0.01 mm extra clearance so rounding on import never breaks the real 0.2 mm rule.

## Design notes

* **Antenna**: the module sits on the top edge with its antenna over the keepout from the footprint; nothing else is placed in that band.
* **Pump and valves**: AO3400A (30 V, 5.7 A, logic level at 2.5 V gate drive) low side switches with 100 Ohm gate resistors and 100k pull downs. SS14 Schottky flyback diodes across each load. Power net class uses 0.6 mm tracks (about 1.8 A at a 10 C rise on 1 oz copper), VBUS starts at 0.4 mm to leave the 0.5 mm pitch USB-C pads.
* **Probe supply**: AO3401A P-FET from 3.3 V, gate pulled up (probes off by default), driven low by GPIO23 only while sampling. Probes then draw nothing between reads and do not corrode as fast.
* **ADC inputs**: 1k plus 100 nF low pass on each probe line, ADC1 pins only (GPIO36, 39, 34) because ADC2 is unavailable while Wi-Fi runs.
* **USB**: CC pull downs (5.1k) so USB-C sources supply 5 V, USBLC6 ESD on D+/D- and VBUS, 1.5 A hold polyfuse, 470 uF bulk capacitor for pump inrush.
* **Programming**: CH340C at 3.3 V (V3 tied to VCC through a 0R link), DTR/RTS auto reset with two MMBT3904, plus a 4 pin UART header.
* **Float switch**: 1k series, 10k pull up, 100 nF to ground on GPIO35 (input only, no internal pulls).
