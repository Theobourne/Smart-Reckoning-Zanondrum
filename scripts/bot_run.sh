#!/usr/bin/env bash
# Unattended, repeatable measurement run: server + bots + one headless
# spectator client, for a fixed number of seconds. No human player needed.
#
#   bash scripts/bot_run.sh <map01|nuts|mapNN> [seconds=90] [bots=2] [extra server args...]
#
# Needs both builds:
#   engine/build/zandronum-server     (scripts/build_server.sh)
#   engine/build-client/zandronum     (scripts/build_headless_client.sh)
#
# Why a spectator client: the server only sends traffic to connected clients,
# and a spectator receives the same monster updates as a player. The bots are
# the players the monsters react to.
#
# Environment: SR_SETUP (WAD folder), SR_DATA (log folder), SR_SKILL (default 3),
#              SR_PORT (default 10666)
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
THESIS="/mnt/c/KaunasTechnicalUniversity/Thesis Project"
SETUP="${SR_SETUP:-$THESIS/ZandronumSetup}"
DATA="${SR_DATA:-$THESIS/data/runs}"
PORT="${SR_PORT:-10666}"
SERVER="$REPO/engine/build/zandronum-server"
CLIENT="$REPO/engine/build-client/zandronum"

ARG="${1:-map01}"; SECONDS_TO_RUN="${2:-90}"; BOTS="${3:-2}"
shift $(( $# < 3 ? $# : 3 ))

WADS=(-iwad "$SETUP/doom2.wad")
MAP="$ARG"
if [ "${ARG,,}" = "nuts" ]; then
    WADS+=(-file "$SETUP/NUTS.WAD")
    MAP="map01"
    DEFAULTS=(+sr_log_every 5)	# ~10,000 monsters: full per-tic logs are ~4 MB/s
else
    DEFAULTS=()
fi

[ -x "$SERVER" ] || { echo "Missing $SERVER (run scripts/build_server.sh)"; exit 1; }
[ -x "$CLIENT" ] || { echo "Missing $CLIENT (run scripts/build_headless_client.sh)"; exit 1; }
mkdir -p "$DATA"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
export HOME="$WORK"	# keep the engines' ini files out of the real home

echo "==> $ARG for ${SECONDS_TO_RUN}s with $BOTS bots, logs in $DATA"

# Server console commands are fed on stdin, one per line with a pause between.
{
    sleep 4
    for _ in $(seq "$BOTS"); do echo addbot; sleep 1; done
    sleep "$SECONDS_TO_RUN"
    echo sr_stats
    sleep 1
    echo quit
} | "$SERVER" -host -port "$PORT" "${WADS[@]}" \
        +cooperative 1 +skill "${SR_SKILL:-3}" +sv_maxplayers 8 \
        +sv_updatemaster 0 +sv_hostname "SmartReckoning bot run" \
        +sr_log 1 +sr_logdir "$DATA" +sr_logtag "bots_${ARG,,}" \
        "${DEFAULTS[@]}" "$@" +map "$MAP" \
        > "$WORK/server.log" 2>&1 &
SERVER_PID=$!

sleep 6
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    timeout "$(( SECONDS_TO_RUN + 4 ))" "$CLIENT" "${WADS[@]}" \
        -connect "127.0.0.1:$PORT" +name Watcher +cl_startasspectator 1 \
        > "$WORK/client.log" 2>&1 || true

wait "$SERVER_PID" || true
sed -n '/SmartReckoning traffic/,/direction changes/p' "$WORK/server.log"
grep -c "was .* by\|died" "$WORK/server.log" | sed 's/^/bot deaths: /' || true
cp "$WORK/server.log" "$DATA/last_bot_run_server.log"
