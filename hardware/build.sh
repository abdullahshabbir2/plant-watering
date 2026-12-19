#!/usr/bin/env bash
# Regenerate the driver board from hardware/driver_board/board.py:
#   schematic -> ERC -> placed PCB -> [Freerouting] -> zones -> DRC -> outputs.
#
# Needs Docker (kicad/kicad:9.0). Routing also needs Java 21+ and the Freerouting jar.
#   hardware/build.sh               place, route (ROUTE=1 default) and check
#   ROUTE=0 hardware/build.sh       place only: DRC allows unrouted nets, no Gerbers
#   KEEP_LAYOUT=1 hardware/build.sh keep the committed layout, re-check and export
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BOARD_DIR="hardware/driver_board"
NAME="driver_board"
ROUTE="${ROUTE:-1}"
KICAD_IMAGE="${KICAD_IMAGE:-kicad/kicad:9.0}"
FREEROUTING_JAR="${FREEROUTING_JAR:-$ROOT/build/freerouting.jar}"
FREEROUTING_URL="https://github.com/freerouting/freerouting/releases/download/v2.1.0/freerouting-2.1.0.jar"
REPORTS="$BOARD_DIR/reports"
FAB="$BOARD_DIR/fab"
mkdir -p "$REPORTS"

kicad() {
  docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$ROOT":/p -w /p "$KICAD_IMAGE" \
    sh -c "sh tools/pcbgen/kicad_env.sh && $*"
}

echo "== schematic + ERC"
kicad "python3 tools/pcbgen/build.py sch $BOARD_DIR/board.py $BOARD_DIR"
kicad "kicad-cli sch erc --severity-all --format json -o $REPORTS/erc.json $BOARD_DIR/$NAME.kicad_sch"
python3 tools/pcbgen/drc_check.py "$REPORTS/erc.json" --summary "$REPORTS/erc.md"

if [ -z "${KEEP_LAYOUT:-}" ]; then
  echo "== placement"
  kicad "python3 tools/pcbgen/build.py place $BOARD_DIR/board.py $BOARD_DIR"
  SES=""
  if [ "$ROUTE" = "1" ]; then
    echo "== autorouting (Freerouting)"
    [ -f "$FREEROUTING_JAR" ] || { mkdir -p "$(dirname "$FREEROUTING_JAR")"; curl -sSL -o "$FREEROUTING_JAR" "$FREEROUTING_URL"; }
    java -jar "$FREEROUTING_JAR" -de "$BOARD_DIR/$NAME.dsn" -do "$BOARD_DIR/$NAME.ses" -mp 30 \
      --gui.enabled=false > "$REPORTS/freerouting.log" 2>&1 || true
    SES="$BOARD_DIR/$NAME.ses"
  fi
  echo "== zones and session import"
  kicad "python3 tools/pcbgen/build.py finish $BOARD_DIR/board.py $BOARD_DIR $SES"
  rm -f "$BOARD_DIR/$NAME.dsn" "$BOARD_DIR/$NAME.ses"
fi

echo "== DRC (with schematic parity)"
kicad "kicad-cli pcb drc --schematic-parity --severity-all --format json -o $REPORTS/drc.json $BOARD_DIR/$NAME.kicad_pcb"
UNROUTED=$(python3 -c "import json;print(json.load(open('$BOARD_DIR/route_stats.json'))['unrouted'])")
ALLOW=()
[ "$UNROUTED" -gt 0 ] && ALLOW=(--allow unconnected_items)
python3 tools/pcbgen/drc_check.py "$REPORTS/drc.json" "${ALLOW[@]}" --summary "$REPORTS/drc.md"

echo "== outputs"
kicad "rm -rf $FAB && mkdir -p $FAB && \
  kicad-cli sch export pdf -o $FAB/$NAME-schematic.pdf $BOARD_DIR/$NAME.kicad_sch && \
  kicad-cli pcb export pos --format csv --units mm --side both -o $FAB/positions.csv $BOARD_DIR/$NAME.kicad_pcb && \
  kicad-cli pcb export pdf --layers F.Cu,B.Cu,F.SilkS,Edge.Cuts --mode-single -o $FAB/$NAME-layout.pdf $BOARD_DIR/$NAME.kicad_pcb && \
  kicad-cli pcb render --side top --width 1600 --height 1200 --quality high -o $FAB/render-top.png $BOARD_DIR/$NAME.kicad_pcb && \
  kicad-cli pcb render --side bottom --width 1600 --height 1200 --quality high -o $FAB/render-bottom.png $BOARD_DIR/$NAME.kicad_pcb && \
  cp $BOARD_DIR/bom.csv $FAB/"
if [ "$UNROUTED" -eq 0 ]; then
  kicad "mkdir -p $FAB/gerbers && \
    kicad-cli pcb export gerbers --no-protel-ext -o $FAB/gerbers/ $BOARD_DIR/$NAME.kicad_pcb && \
    kicad-cli pcb export drill --format excellon -o $FAB/gerbers/ $BOARD_DIR/$NAME.kicad_pcb"
  (cd "$FAB" && zip -qr gerbers.zip gerbers && rm -rf gerbers)
else
  echo "board has $UNROUTED unrouted connections: no Gerbers exported"
fi
echo "done: $FAB"
