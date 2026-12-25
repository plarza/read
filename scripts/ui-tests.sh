#!/bin/bash
# The UI tests in the simulator all of our apps share, four to a turn: a turn is eight minutes at most.
# scripts/ui-tests.sh [test…]: those named, or all. Built before with `mise run build:tests`.
set -euo pipefail
cd "$(dirname "$0")/.."
tests=("$@")
[ $# -gt 0 ] || while read -r t; do tests+=("$t"); done < <(awk '/^final class/ {gsub(":", "", $3); c=$3} /^    func test/ {sub(/\(.*/, "", $2); if (c != "Film" && c != "Pictures") print c "/" $2}' tests/UI/*.swift)
run=$(ls build/Build/Products/Read-iOS_*.xctestrun); code=0
for ((k = 0; k < ${#tests[@]}; k += 4)); do
  only=(); for t in "${tests[@]:k:4}"; do case $t in */*) ;; *) t=ReadUITests/$t ;; esac; only+=("-only-testing:ReadUITests/$t"); done
  # Each turn starts from a fresh install of Read: nothing of the last one's carries over.
  ~/aza/rebuild/sim.sh read sh -c 'xcrun simctl uninstall "$UDID" network.aza.read 2>/dev/null; run=$1; shift
    xcodebuild test-without-building -xctestrun "$run" -destination "id=$UDID" -parallel-testing-enabled NO -collect-test-diagnostics never -test-timeouts-enabled YES -maximum-test-execution-time-allowance 300 "$@"' sh "$run" "${only[@]}" \
    2>&1 | grep -E "^Test Case.*(passed|failed|skipped)|error:" || code=1
done
exit $code
