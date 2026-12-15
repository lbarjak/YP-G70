#!/bin/sh
# Fetch the pinned LVGL source tree into third_party/lvgl.
#
# Reproducibility rule: the commit below is the exact tree this project was
# built and tested against. Do not bump it without re-running `make verify`
# and recording the result in a report.
set -eu

LVGL_REPO="${LVGL_REPO:-https://github.com/lvgl/lvgl.git}"
LVGL_TAG="v9.2.2"
LVGL_COMMIT="7f07a129e8d77f4984fff8e623fd5be18ff42e74"
DEST="${DEST:-third_party/lvgl}"

root_dir=$(cd "$(dirname "$0")/.." && pwd)
cd "$root_dir"

if [ -d "$DEST/.git" ]; then
    have=$(git -C "$DEST" rev-parse HEAD 2>/dev/null || echo none)
    if [ "$have" = "$LVGL_COMMIT" ]; then
        echo "lvgl: already at $LVGL_TAG ($LVGL_COMMIT)"
        exit 0
    fi
    echo "lvgl: existing checkout at $have, refetching pinned commit"
    rm -rf "$DEST"
fi

echo "lvgl: fetching $LVGL_TAG ($LVGL_COMMIT)"
mkdir -p "$(dirname "$DEST")"
# --filter keeps the download small; the pinned commit is then fetched directly
# so the checkout does not depend on branch/tag movement.
git clone --filter=blob:none --no-checkout "$LVGL_REPO" "$DEST"
git -C "$DEST" fetch --depth 1 origin "$LVGL_COMMIT"
git -C "$DEST" checkout --detach "$LVGL_COMMIT"

have=$(git -C "$DEST" rev-parse HEAD)
if [ "$have" != "$LVGL_COMMIT" ]; then
    echo "lvgl: ERROR pinned commit not checked out (got $have)" >&2
    exit 1
fi

ver=$(sed -n 's/^#define LVGL_VERSION_MAJOR //p' "$DEST/lv_version.h")
min=$(sed -n 's/^#define LVGL_VERSION_MINOR //p' "$DEST/lv_version.h")
pat=$(sed -n 's/^#define LVGL_VERSION_PATCH //p' "$DEST/lv_version.h")
echo "lvgl: ready, version $ver.$min.$pat, commit $have"
