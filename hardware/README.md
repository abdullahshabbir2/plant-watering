# Driver board

KiCad 9 project generated from a Python description: `driver_board/board.py` lists every part, its symbol, footprint, pin to net map, schematic position and board position. `tools/pcbgen` turns that into the schematic, the PCB and the BOM. Edit `board.py` and rerun the build rather than editing the KiCad files by hand, or the next run overwrites the change.

```sh
hardware/build.sh                 # schematic, ERC, placement, Freerouting, DRC, outputs
ROUTE=0 hardware/build.sh         # same without routing (DRC accepts unrouted nets, no Gerbers)
KEEP_LAYOUT=1 hardware/build.sh   # keep the committed layout, check and export (what CI runs)
```

Needs Docker (`kicad/kicad:9.0`); routing also needs Java 21 and downloads Freerouting 2.1.0 from its GitHub release.

## What was checked

| Check | Result |
|---|---|
| ERC | 0 errors, 0 warnings ([reports/erc.md](driver_board/reports/erc.md)) |
| Schematic to PCB parity | clean |
| DRC | clean except unrouted connections ([reports/drc.md](driver_board/reports/drc.md)) |
| Routing | **not done yet**: parts are placed, ground pours on both layers, no traces |

Gerbers are only exported once the board routes with zero unconnected items. Before ordering: route, review the result by eye (pump current paths, the antenna keepout, the USB pair), rerun DRC, and check MPNs and stock in `bom.csv`.

## Design notes

* **Antenna**: the module sits on the top edge with its antenna over the keepout from the footprint; nothing else is placed in that band.
* **Pump and valves**: AO3400A (30 V, 5.7 A, logic level at 2.5 V gate drive) low side switches with 100 Ohm gate resistors and 100k pull downs. SS14 Schottky flyback diodes across each load. Power net class uses 0.8 mm tracks.
* **Probe supply**: AO3401A P-FET from 3.3 V, gate pulled up (probes off by default), driven low by GPIO23 only while sampling. Probes then draw nothing between reads and do not corrode as fast.
* **ADC inputs**: 1k plus 100 nF low pass on each probe line, ADC1 pins only (GPIO36, 39, 34) because ADC2 is unavailable while Wi-Fi runs.
* **USB**: CC pull downs (5.1k) so USB-C sources supply 5 V, USBLC6 ESD on D+/D- and VBUS, 1.5 A hold polyfuse, 470 uF bulk capacitor for pump inrush.
* **Programming**: CH340C at 3.3 V (V3 tied to VCC through a 0R link), DTR/RTS auto reset with two MMBT3904, plus a 4 pin UART header.
* **Float switch**: 1k series, 10k pull up, 100 nF to ground on GPIO35 (input only, no internal pulls).
