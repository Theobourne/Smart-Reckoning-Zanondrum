# Shared paths for the scripts in this folder. Sourced, not run.
#
# The repository may live on the Windows drive (/mnt/c/...). Compiling there
# from WSL is slow, so build output then goes to the WSL home folder instead:
#   ~/.cache/smart-reckoning/build          server
#   ~/.cache/smart-reckoning/build-client   headless client
# Override with SR_BUILD_ROOT=/some/folder.

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENGINE="$REPO/engine"

if [ -n "${SR_BUILD_ROOT:-}" ]; then
    BUILD_ROOT="$SR_BUILD_ROOT"
elif [[ "$REPO" == /mnt/* ]]; then
    BUILD_ROOT="$HOME/.cache/smart-reckoning"
else
    BUILD_ROOT="$ENGINE"
fi
SERVER_BUILD="$BUILD_ROOT/build"
CLIENT_BUILD="$BUILD_ROOT/build-client"
SERVER_BIN="$SERVER_BUILD/zandronum-server"
CLIENT_BIN="$CLIENT_BUILD/zandronum"
