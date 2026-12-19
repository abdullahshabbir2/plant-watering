#!/usr/bin/env bash
# Quick look at a board during layout work: DRC summary + PNG of the front side.
#   tools/pcbgen/preview.sh hardware/driver_board/driver_board.kicad_pcb build/preview.png
set -euo pipefail
PCB="$1"; OUT="${2:-build/preview.png}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$ROOT":/p -w /p kicad/kicad:9.0 sh -c "
  sh tools/pcbgen/kicad_env.sh
  kicad-cli pcb drc --format report -o /tmp/drc.rpt $PCB >/dev/null 2>&1
  grep '^\[' /tmp/drc.rpt | sed 's/:.*//' | sort | uniq -c
  kicad-cli pcb export pdf --layers F.Cu,B.Cu,F.SilkS,Edge.Cuts,F.CrtYd --mode-single -o /tmp/p.pdf $PCB >/dev/null 2>&1
  cp /tmp/p.pdf /p/build/preview.pdf
  cp /tmp/drc.rpt /p/build/preview-drc.rpt"
pdftoppm -r 110 -png -singlefile "$ROOT/build/preview.pdf" "${OUT%.png}"
