#!/bin/bash
# ci.sh <run>: waits for a build, links it with the game's code and installs it once no game is open on the Odin
R=$(cd "$(dirname "$0")/.." && pwd); cd "$R"; run=$1; D=out/ci/$run; H=jpolo1224/3dland-ps3
gh run watch "$run" -R $H --exit-status >/dev/null 2>&1 || { echo "build failed"; gh run view "$run" -R $H --log 2>/dev/null | grep -E "FAIL|error|Error" | sed 's/^[^Z]*Z //' | cut -c1-220 | head -40; exit 1; }
mkdir -p "$D" && gh run download "$run" -R $H -n objs -D "$D" || exit 1
bash tools/link.sh "$D" || exit 1
for i in $(seq 1 120); do r=$(bash tools/install.sh 2>&1 | tail -1); case "$r" in installed*) echo "$r"; exit 0;; esac; sleep 5; done; echo "$r"; exit 1
