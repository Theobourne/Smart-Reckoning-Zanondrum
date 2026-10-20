#!/usr/bin/env bash
# Starts the instrumented Zandronum server in co-op with measurement on.
#
#   bash ~/smart-reckoning/scripts/run_server.sh            -> Doom II MAP01 (low density)
#   bash ~/smart-reckoning/scripts/run_server.sh nuts       -> NUTS.WAD (high density)
#   bash ~/smart-reckoning/scripts/run_server.sh map07      -> any other Doom II map
#
# Extra arguments after the map are passed to the server, e.g.
#   bash ~/smart-reckoning/scripts/run_server.sh nuts +sr_log_every 5
#
# Environment overrides:
#   SR_SETUP   folder with doom2.wad / NUTS.WAD (default: the Windows ZandronumSetup folder)
#   SR_DATA    folder for the CSV logs          (default: Windows "Thesis Project/data/runs")
#   SR_LOG=0   run without measurement (stock behaviour, for comparison)
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
THESIS="/mnt/c/KaunasTechnicalUniversity/Thesis Project"
SETUP="${SR_SETUP:-$THESIS/ZandronumSetup}"
DATA="${SR_DATA:-$THESIS/data/runs}"
SERVER="$REPO/engine/build/zandronum-server"

ARG="${1:-map01}"
shift || true
EXTRA=()
if [ "${ARG,,}" = "nuts" ]; then
    MAP="map01"
    EXTRA=(-file "$SETUP/NUTS.WAD" +sr_log_every 5)	# ~10,000 monsters: keep logs small
    JOIN_FILE=" -file NUTS.WAD"
else
    MAP="$ARG"
    JOIN_FILE=""
fi

[ -x "$SERVER" ] || { echo "Server not built yet: run scripts/build_server.sh"; exit 1; }
mkdir -p "$DATA"

IP="$(hostname -I | awk '{print $1}')"
echo "Join from PowerShell (in ZandronumSetup):"
echo "  .\\zandronum.exe -iwad doom2.wad${JOIN_FILE} -connect ${IP}:10666"
echo "Logs: $DATA"
echo "Type 'sr_stats' here for live totals. Stop with Ctrl+C."
echo

cd "$REPO/engine/build"
exec "$SERVER" -host -iwad "$SETUP/doom2.wad" "${EXTRA[@]}" \
    +cooperative 1 \
    +skill 3 \
    +sv_maxplayers 4 \
    +sv_updatemaster 0 \
    +sv_hostname "SmartReckoning test server" \
    +sr_log "${SR_LOG:-1}" \
    +sr_logdir "$DATA" \
    +sr_logtag "${ARG,,}" \
    "$@" \
    +map "$MAP"
