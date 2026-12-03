#!/bin/zsh
# Times what a reader waits for (search, opening, page turns, chapters, the slider, launch) in a Release build
# on the "Read Tests" simulator, with a copy of this Mac's library. Writes JSON to the path given (default
# build/bench.json) and prints it as a table; `scripts/bench-compare.py a.json b.json` sets two runs side by side.
set -eu
set -o pipefail
cd "$(dirname "$0")/.."
OUT="${1:-build/bench.json}"
LIBRARY="$HOME/Library/Application Support/network.aza.read"
[[ -d $LIBRARY/records ]] || { echo "no library at $LIBRARY to time with" >&2; exit 1; }
# The test runs and this share the simulator: one at a time.
if [[ -z "${TEST_LOCK:-}" ]]; then
  export TEST_LOCK=1
  exec lockf -s -t 1800 /tmp/read-ui-tests.lock "$0" "$@"
fi
SIM=$(xcrun simctl list devices available -j | python3 -c '
import json, sys
for ds in json.load(sys.stdin)["devices"].values():
    for d in ds:
        if d["name"] == "Read Tests": print(d["udid"]); sys.exit()')
[[ -n $SIM ]] || { echo "no Read Tests simulator: run scripts/test.sh once" >&2; exit 1; }
xcrun simctl bootstatus "$SIM" -b >/dev/null
# A booted simulator is a whole iOS left running: about a tenth of a core each, for as long as it's up.
# KEEP_SIM=1 leaves it up, to measure a second run on an already warm one.
[[ -n "${KEEP_SIM:-}" ]] || trap 'xcrun simctl shutdown "$SIM" >/dev/null 2>&1 || true' EXIT
xcodegen generate --use-cache >/dev/null
# Built twice at most: xcodebuild sometimes fails a step with "exit code 0" while the simulator is still coming up.
build() {
  xcodebuild -project Read.xcodeproj -scheme Read-iOS -configuration Release -destination "platform=iOS Simulator,id=$SIM" \
    -derivedDataPath build/bench 'SWIFT_ACTIVE_COMPILATION_CONDITIONS=BENCH' build -quiet 2>&1 | grep -E 'error:'
}
if build; then build && exit 1; fi
xcrun simctl terminate "$SIM" network.aza.read 2>/dev/null || true
xcrun simctl install "$SIM" build/bench/Build/Products/Release-iphonesimulator/Read.app
DATA=$(xcrun simctl get_app_container "$SIM" network.aza.read data)
fresh() { # The library as on this Mac, never signed in, with no search index or old results.
  rm -rf "$DATA/Library/Application Support/network.aza.read" "$DATA/Library/Caches/network.aza.read"
  mkdir -p "$DATA/Library/Application Support"
  cp -R "$LIBRARY" "$DATA/Library/Application Support/"
  rm -f "$DATA/Library/Application Support/network.aza.read/sync.json"
}
ROOT="$DATA/Library/Application Support/network.aza.read"
launch() { # Runs the app until the bench ends it, ten minutes at most.
  SIMCTL_CHILD_READ_BENCH=$1 timeout 600 xcrun simctl launch --console-pty --terminate-running-process "$SIM" network.aza.read \
    -signInAnswered YES >/dev/null 2>&1 || true
}
fresh
launch 1
cp "$ROOT/bench.json" "$OUT.full"
# Launch again a few times, the index already built, for a steadier launch time.
for i in 1 2 3 4 5; do
  launch launch
  cp "$ROOT/bench-launch.json" "$OUT.launch$i"
done
python3 - "$OUT" "$OUT.full" "$OUT".launch* <<'PY'
import json, sys
out, full, launches = sys.argv[1], json.load(open(sys.argv[2])), sys.argv[3:]
runs = [json.load(open(p)) for p in launches]
for key in {k for r in runs for k in r if k != "notes"}:
    times = sorted(r[key]["median"] for r in runs if key in r)
    full[key] = {"median": times[len(times) // 2], "p95": times[-1], "min": times[0], "n": len(times)}
json.dump(full, open(out, "w"), indent=2, sort_keys=True)
print(f"{'metric':52} {'median':>10} {'p95':>10} {'n':>4}")
for k, v in sorted(full.items()):
    if k != "notes": print(f"{k:52} {v['median']:10.1f} {v['p95']:10.1f} {v['n']:4}")
print(full["notes"])
PY
rm -f "$OUT.full" "$OUT".launch*
