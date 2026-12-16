#!/bin/bash
# Fresh-checkout release verification (TASK-020).
#
# Clones the branch into a scratch directory with nothing carried over (no
# third_party, no build/), then builds and runs the whole test suite exactly the way a
# new contributor would. Prints a marker per step so a failure is attributable.
#
# Usage: scripts/fresh_check.sh [source-repo] [scratch-dir] [branch]
set -euo pipefail

SRC="${1:-$PWD}"
DST="${2:-$HOME/.hermes/cache/scratch/release-fresh}"
BRANCH="${3:-$(git -C "$SRC" branch --show-current)}"

rm -rf "$DST"
mkdir -p "$(dirname "$DST")"

echo "== clone =="
git clone --quiet --branch "$BRANCH" "$SRC" "$DST"
cd "$DST"
echo "branch=$BRANCH head=$(git rev-parse --short=7 HEAD)"

echo "== tree before build =="
echo "tracked files: $(git ls-files | wc -l)"
[ -d third_party ] && echo "third_party: PRESENT (unexpected in a fresh clone)" || echo "third_party: absent (as expected)"
[ -d build ] && echo "build/: PRESENT (unexpected)" || echo "build/: absent (as expected)"

echo "== build + test =="
# pipefail matters: without it the pipeline's status is tail's and a failing build
# still prints the success marker. That mistake was made and corrected here.
if ! make build hmi ctld launcher sim stab test 2>&1 | tail -40; then
    echo "BUILD_FAILED"
    exit 1
fi

echo "== artefacts =="
ls -l build/lvgl_smoke build/mqtt_hmi build/hmi_ctld build/hmi_launch build/mqtt_relay_sim build/display_stab 2>/dev/null | awk '{print $5, $9}'

echo "== pins actually used =="
echo "lvgl:   $(git -C third_party/lvgl rev-parse --short=7 HEAD 2>/dev/null || echo '?')"
echo "mqtt-c: $(git -C third_party/mqtt-c rev-parse --short=7 HEAD 2>/dev/null || echo '?')"

echo "== clean tree after build =="
if [ -z "$(git status --porcelain)" ]; then echo "clean"; else echo "DIRTY:"; git status --porcelain; fi
echo "FRESH_BUILD_OK"
