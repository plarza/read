#!/bin/zsh
# Sync tests (in process) and end-to-end UI tests in the iOS Simulator (never touches this Mac's mouse or keyboard).
# Extra args go to xcodebuild, e.g. -only-testing:ReadUITests/ReadUITests/testPagesTurnAndTheBookOpensAgainWhereItWasLeft
#
# Runs at utility priority so the Mac stays responsive, on its own "Read Tests" simulator (made if it's
# missing), one run at a time across every checkout: a second run waits for the first instead of fighting
# it for the Simulator. Builds only when something changed, into build/ (a symlink to build.noindex, so
# Spotlight leaves it alone). Every stage has a hard budget; a stage that runs over is killed and named.
set -eu
set -o pipefail
[[ -n "${TEST_LOW:-}" ]] || TEST_LOW=1 exec taskpolicy -c utility "$0" "$@"
cd "$(dirname "$0")/.."
if [[ -z "${TEST_LOCK:-}" ]]; then
  export TEST_LOCK=1
  lockf -s -t 0 /tmp/read-ui-tests.lock true 2>/dev/null || echo "· waiting for another test run to finish"
  exec lockf -s -t 1800 /tmp/read-ui-tests.lock "$0" "$@"
fi
START=$SECONDS
[[ -e build ]] || { mkdir -p build.noindex && ln -s build.noindex build; }

budget() { # <seconds> <stage> <log> <command…>
  local secs=$1 stage=$2 log=$3; shift 3
  local t=$SECONDS
  "$@" >"$log" 2>&1 &
  local pid=$!
  # Its output goes nowhere: a leftover sleep holding the script's stdout would keep
  # `scripts/test.sh | tail` waiting out the whole budget after the stage finished.
  ( sleep "$secs"; kill -TERM $pid 2>/dev/null && pkill -TERM -P $pid 2>/dev/null ) >/dev/null 2>&1 &
  local watchdog=$!
  local rc=0
  wait $pid || rc=$?
  pkill -P $watchdog 2>/dev/null; kill $watchdog 2>/dev/null || true
  if (( SECONDS - t >= secs )); then echo "✗ $stage ran over its ${secs}s budget; see $log" >&2; exit 1; fi
  echo "· $stage $((SECONDS - t))s"
  return $rc
}

python3 tests/make-fixtures.py >/dev/null

SIM=$(xcrun simctl list devices available -j | python3 -c '
import json, sys
for ds in json.load(sys.stdin)["devices"].values():
    for d in ds:
        if d["name"] == "Read Tests": print(d["udid"]); sys.exit()')
if [[ -z $SIM ]]; then
  # The newest iOS, on the newest ordinary iPhone it runs on (not one with a second screen).
  read -r RUNTIME TYPE < <(xcrun simctl list runtimes available -j | python3 -c '
import json, sys
for r in reversed([r for r in json.load(sys.stdin)["runtimes"] if r["platform"] == "iOS"]):
    phones = [t["identifier"] for t in r["supportedDeviceTypes"] if t["productFamily"] == "iPhone" and "Pro" in t["name"] and "Max" not in t["name"]]
    if phones: print(r["identifier"], phones[0]); break')
  SIM=$(xcrun simctl create "Read Tests" "$TYPE" "$RUNTIME")
fi
budget 90 "boot simulator" build/boot.log xcrun simctl bootstatus "$SIM" -b
# A booted simulator is a whole iOS left running: about a tenth of a core each, for as long as it's up.
trap 'xcrun simctl shutdown "$SIM" >/dev/null 2>&1 || true' EXIT

run() {
  xcodebuild -project Read.xcodeproj -scheme Read-iOS -destination "platform=iOS Simulator,id=$SIM" \
    -derivedDataPath build "$@"
}
STAMP=build/.built-for-testing
# Built again if anything changed, or if another build into build/ left the app without its test bundles.
if [ ! -f "$STAMP" ] || [ ! -d build/Build/Products/Debug-iphonesimulator/Read.app/PlugIns/ReadSyncTests.xctest ] \
  || [ -n "$(find project.yml Shared iOS tests -newer "$STAMP" -not -path 'tests/fixtures/*' -print -quit)" ]; then
  xcodegen generate --use-cache >/dev/null
  budget 600 "build" build/build.log run build-for-testing -quiet \
    || { grep -E 'error:' build/build.log || tail -20 build/build.log; exit 1; }
  touch "$STAMP"
fi
# Every run starts from a fresh install: nothing a previous run (or you) did carries over.
xcrun simctl terminate "$SIM" network.aza.read 2>/dev/null || true
xcrun simctl uninstall "$SIM" network.aza.read 2>/dev/null || true
# One simulator, no clones: parallel testing boots a copy per worker.
budget 900 "tests" build/test.log run test-without-building \
  -parallel-testing-enabled NO -collect-test-diagnostics never \
  -test-timeouts-enabled YES -default-test-execution-time-allowance 120 "$@" || rc=$?
grep -E 'Test [Cc]ase .*(passed|failed)|✔|✘|error:|\*\* TEST' build/test.log | sed 's/^.*Test Case/Test Case/' | sort -u
echo "· total $((SECONDS - START))s"
exit ${rc:-0}
