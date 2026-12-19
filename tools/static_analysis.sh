#!/usr/bin/env bash
# cppcheck (warnings, style, portability) on all firmware C sources and the MISRA C:2012
# addon on the platform independent modules. Deviations are listed in
# docs/misra_deviations.md and suppressed by rule number below.
#
# Exit status is non-zero on any cppcheck finding or any MISRA violation outside the
# documented deviation list.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

C="firmware/components"
INC=(-I$C/sensors/include -I$C/control/include -I$C/storage/include -I$C/net/include
     -I$C/core/include)
PURE=($C/sensors/median.c $C/sensors/calib_math.c $C/control/watering.c
      $C/control/pump_guard.c $C/storage/history_ring.c $C/net/captive_dns.c
      $C/net/http_util.c $C/core/settings_logic.c)
# Rules deviated project wide (see docs/misra_deviations.md).
DEVIATIONS="15.5|15.4|21.6"

echo "== cppcheck: platform independent modules"
cppcheck --enable=warning,style,performance,portability --std=c11 --inline-suppr \
  --error-exitcode=1 --quiet -DSETTINGS_HOST_TEST=1 "${INC[@]}" "${PURE[@]}"

echo "== cppcheck: ESP-IDF glue (no system headers, so only local checks)"
cppcheck --enable=warning,performance,portability --std=c11 --inline-suppr --error-exitcode=1 \
  --quiet --suppress=missingIncludeSystem --suppress=unknownMacro "${INC[@]}" \
  $C/*/soil.c $C/*/calib.c $C/*/pump.c $C/*/history.c $C/*/settings.c $C/*/app_state.c \
  $C/net/*.c firmware/main/*.c

echo "== MISRA C:2012 subset"
DUMPDIR="$(mktemp -d)"
trap 'rm -rf "$DUMPDIR"' EXIT
for f in "${PURE[@]}"; do
  cppcheck --dump --std=c11 --quiet -DSETTINGS_HOST_TEST=1 "${INC[@]}" "$f"
  mv "$f.dump" "$DUMPDIR/$(basename "$f").dump"
  rm -f "$f.ctu-info"
done
ADDON="$(dirname "$(readlink -f "$(command -v cppcheck)")")/../lib/x86_64-linux-gnu/cppcheck/addons/misra.py"
[ -f "$ADDON" ] || ADDON="$(find / -name misra.py -path '*cppcheck*' 2>/dev/null | head -1)"
OUT="$(python3 "$ADDON" "$DUMPDIR"/*.dump 2>&1 || true)"
VIOL="$(echo "$OUT" | grep -E '\[misra-c2012-[0-9.]+\]' | grep -Ev "misra-c2012-($DEVIATIONS)\]" || true)"
echo "$OUT" | grep -E '\[misra-c2012-' | sed -E 's/.*\[(misra-c2012-[0-9.]+)\].*/\1/' \
  | sort | uniq -c | sed 's/^/   /' || true
if [ -n "$VIOL" ]; then
  echo "MISRA violations outside the deviation list:"
  echo "$VIOL"
  exit 1
fi
echo "MISRA: no violations outside the documented deviations ($DEVIATIONS)"
