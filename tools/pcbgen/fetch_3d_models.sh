#!/usr/bin/env bash
# Fetch only the KiCad 3D models a board uses (sparse, blob-less clone of the official
# kicad-packages3D library), so renders show every component.
#   tools/pcbgen/fetch_3d_models.sh <board.kicad_pcb> [dest]   (dest default build/3dmodels)
set -euo pipefail
PCB="$1"
DEST="${2:-build/3dmodels}"
REPO="https://gitlab.com/kicad/libraries/kicad-packages3D.git"
TAG="${KICAD_3D_TAG:-9.0.0}"
mapfile -t MODELS < <(grep -oE 'KICAD9_3DMODEL_DIR\}/[^"]+\.(step|wrl)' "$PCB" | sed 's/^KICAD9_3DMODEL_DIR}\///' | sort -u)
if [ ! -d "$DEST/.git" ]; then
  git clone --quiet --depth 1 --branch "$TAG" --filter=blob:none --sparse "$REPO" "$DEST"
fi
printf '/%s\n' "${MODELS[@]}" | git -C "$DEST" sparse-checkout set --no-cone --stdin
MISSING=0
for m in "${MODELS[@]}"; do [ -f "$DEST/$m" ] || { echo "no 3D model in the library: $m"; MISSING=$((MISSING+1)); }; done
echo "${#MODELS[@]} models referenced, $MISSING missing"
