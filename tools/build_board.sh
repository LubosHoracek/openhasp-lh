#!/usr/bin/env bash
# Shared part of build_7, build_sunton and build_ttgo; do not run it directly.
# Needs: PRESET, PORT, BSP_VENDOR, BSP_BOARD and optionally BSP_AMEND (board overlay).
# Arguments are passed on to idf.py after "build", e.g. flash, monitor.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

IDF_EXPORT="${IDF_EXPORT:-$HOME/.espressif/v6.1.1/esp-idf/export.sh}"
if [[ ! -f "$IDF_EXPORT" ]]; then
    echo "ESP-IDF not found: $IDF_EXPORT (set IDF_EXPORT to its export.sh)" >&2
    exit 1
fi
set +eu
# shellcheck disable=SC1090
source "$IDF_EXPORT" >/dev/null 2>&1
set -eu
command -v idf.py >/dev/null || { echo "ESP-IDF did not load, run: source $IDF_EXPORT" >&2; exit 1; }

export BSP_VENDOR BSP_BOARD
export IDF_EXTRA_ACTIONS_PATH="$PWD/managed_components/espressif__esp_board_manager"

echo "== 1/3 Board code: $BSP_BOARD"
amend=()
[[ -n "${BSP_AMEND:-}" ]] && amend=(-a "$BSP_AMEND")
idf.py --preset "$PRESET" bmgr -b "$BSP_BOARD" "${amend[@]}"

echo "== 2/3 Saved settings"
# An existing sdkconfig wins over the defaults, so it is set aside when the defaults have changed
sdkconfig="build/sdkconfig.$PRESET"
stamp="$sdkconfig.defaults.sha256"
defaults=$(python3 - "$PRESET" <<'PY'
import json, sys
for p in json.load(open("CMakePresets.json"))["configurePresets"]:
    if p["name"] == sys.argv[1]:
        print(p["cacheVariables"]["SDKCONFIG_DEFAULTS"].replace(";", "\n"))
PY
)
[[ -n "$defaults" ]] || { echo "Preset $PRESET is not in CMakePresets.json" >&2; exit 1; }
mapfile -t files <<<"$defaults"
sums=$(sha256sum "${files[@]}")
if [[ -f "$sdkconfig" && "$sums" != "$(cat "$stamp" 2>/dev/null || true)" ]]; then
    backup="$sdkconfig.$(date +%Y%m%d-%H%M%S).bak"
    mv "$sdkconfig" "$backup"
    echo "Defaults have changed, settings will be created again. The old ones are in $backup"
else
    echo "No change"
fi
mkdir -p build
printf '%s\n' "$sums" >"$stamp"

echo "== 3/3 Build: $PRESET"
idf.py --preset "$PRESET" -p "$PORT" build "$@"
