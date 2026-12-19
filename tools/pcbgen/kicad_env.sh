#!/bin/sh
# Inside the kicad/kicad container: install the default global library tables so
# kicad-cli can resolve the stock symbol and footprint libraries.
set -e
CFG="${HOME:-/root}/.config/kicad/9.0"
mkdir -p "$CFG"
[ -f "$CFG/sym-lib-table" ] || cp /usr/share/kicad/template/sym-lib-table "$CFG/"
[ -f "$CFG/fp-lib-table" ] || cp /usr/share/kicad/template/fp-lib-table "$CFG/"
