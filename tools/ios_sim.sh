#!/bin/bash
# Starts the app in an iPhone simulator, on a Mac, without the game's files: first with selftest=1, which makes every shader program of the start
# and shows sixty pictures, then the way a player starts it, which ends with a message: the files are missing (or, in a simulator
# that has no ASTC, the pictures cannot be read).
# usage: bash tools/ios_sim.sh <OpenTavern.app built for the simulator> <folder for logs and screenshots>
set -euo pipefail
APP=$1; OUT=$2
mkdir -p "$OUT"
ID=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$APP/Info.plist")
DEV=$(xcrun simctl list devices available -j | python3 -c '
import json, re, sys
d = json.load(sys.stdin)["devices"]
v = lambda r: [int(x) for x in re.findall(r"\d+", r.rsplit("iOS", 1)[-1])]
r = sorted((k for k in d if "iOS" in k and any(x["name"].startswith("iPhone") for x in d[k])), key=v)[-1]
print(next(x["udid"] for x in d[r] if x["name"].startswith("iPhone")), file=sys.stdout)')
echo "simulator $DEV"
xcrun simctl boot "$DEV" 2>/dev/null || true
xcrun simctl bootstatus "$DEV" -b > /dev/null
xcrun simctl install "$DEV" "$APP"
try() {                                                         # name, seconds, arguments
    local name=$1 wait=$2; shift 2
    xcrun simctl terminate "$DEV" "$ID" 2>/dev/null || true
    xcrun simctl launch "$DEV" "$ID" "$@" > /dev/null
    sleep "$wait"
    xcrun simctl io "$DEV" screenshot "$OUT/$name.png" > /dev/null 2>&1 || true
    local data; data=$(xcrun simctl get_app_container "$DEV" "$ID" data)
    cp "$data/Documents/log.txt" "$OUT/log_$name.txt" 2>/dev/null || echo "no log" > "$OUT/log_$name.txt"
    echo "----- $name"; cat "$OUT/log_$name.txt"
}
try selftest 40 selftest=1
try start 15
xcrun simctl terminate "$DEV" "$ID" 2>/dev/null || true
xcrun simctl spawn "$DEV" log show --last 3m --predicate 'process == "OpenTavern"' --style compact > "$OUT/system_log.txt" 2>/dev/null || true
bad=0
grep -q "self test: .* 0 failed" "$OUT/log_selftest.txt" || { echo "the self test did not pass"; bad=1; }
grep -q "self test: 60 pictures shown" "$OUT/log_selftest.txt" || { echo "no pictures were shown"; bad=1; }
grep -q "self test: 30 pictures with several samples a pixel, gl error 0" "$OUT/log_selftest.txt" || { echo "the pictures with four samples a pixel failed"; bad=1; }
grep -q "stopped: 缺少游戏文件\|stopped: 无法启动: .*ASTC" "$OUT/log_start.txt" || { echo "the start did not end with the expected message"; bad=1; }
if grep -q "CRASH\|STUCK" "$OUT"/log_*.txt; then echo "crash or standstill"; bad=1; fi
exit $bad
