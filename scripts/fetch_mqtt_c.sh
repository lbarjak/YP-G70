#!/bin/sh
# Fetch the pinned MQTT-C source tree into third_party/mqtt-c.
#
# Reproducibility rule: the commit below is the exact tree this project was
# built and tested against. Do not bump it without re-running the probe and
# recording the result in a report.
set -eu

MQTT_C_REPO="${MQTT_C_REPO:-https://github.com/LiamBindle/MQTT-C.git}"
MQTT_C_TAG="v1.1.7"
MQTT_C_COMMIT="102e59c14dd0e01770b357a462bd462c83de62e2"
DEST="${DEST:-third_party/mqtt-c}"

root_dir=$(cd "$(dirname "$0")/.." && pwd)
cd "$root_dir"

if [ -d "$DEST/.git" ]; then
    have=$(git -C "$DEST" rev-parse HEAD 2>/dev/null || echo none)
    if [ "$have" = "$MQTT_C_COMMIT" ]; then
        echo "mqtt-c: already at $MQTT_C_TAG ($MQTT_C_COMMIT)"
        exit 0
    fi
    echo "mqtt-c: existing checkout at $have, refetching pinned commit"
    rm -rf "$DEST"
fi

echo "mqtt-c: fetching $MQTT_C_TAG ($MQTT_C_COMMIT)"
mkdir -p "$(dirname "$DEST")"
git clone --filter=blob:none --no-checkout "$MQTT_C_REPO" "$DEST"
git -C "$DEST" fetch --depth 1 origin "$MQTT_C_COMMIT"
git -C "$DEST" checkout --detach "$MQTT_C_COMMIT"

have=$(git -C "$DEST" rev-parse HEAD)
if [ "$have" != "$MQTT_C_COMMIT" ]; then
    echo "mqtt-c: ERROR pinned commit not checked out (got $have)" >&2
    exit 1
fi

ver=$(sed -n 's/^#define MQTT_C_VERSION "\(.*\)"/\1/p' "$DEST/src/mqtt.h" 2>/dev/null || true)
echo "mqtt-c: ready, ${ver:-version unknown}, commit $have"
