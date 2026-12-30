#!/bin/sh
# The prototype filmed as it is used, in the simulator: next/film.sh OUT
set -eu
cd "$(dirname "$0")/.."
if [ "${1:-}" != in-turn ]; then
  out=$1; mkdir -p "$out"; out=$(cd "$out" && pwd); rm -f "$out"/marks "$out"/all.mov
  xcodebuild -project Read.xcodeproj -scheme Next-iOS -configuration Release -destination 'generic/platform=iOS Simulator' -derivedDataPath build/nextsim -jobs 4 CODE_SIGNING_ALLOWED=NO -quiet build
  xcodebuild -project Read.xcodeproj -scheme Hands -destination 'generic/platform=iOS Simulator' -derivedDataPath build/app -jobs 4 -quiet build-for-testing
  SIM_ANY=1 exec ~/aza/rebuild/sim.sh read "$PWD/next/film.sh" in-turn "$out"
fi
out=$2
xcrun simctl install "$UDID" "build/nextsim/Build/Products/Release-iphonesimulator/Read Next.app"
xcrun simctl status_bar "$UDID" override --time 9:41 --batteryState charged --batteryLevel 100 --wifiBars 3 --cellularBars 4 2>/dev/null || true
xcrun simctl io "$UDID" recordVideo --codec h264 --force "$out/all.mov" 2> "$out/record" & film=$!
until grep -q "Recording started" "$out/record"; do sleep .1; done; python3 -c 'import time; print("start %.3f" % time.time())' >> "$out/marks"
TEST_RUNNER_READ_BOOKS=$PWD/tests/fixtures TEST_RUNNER_READ_PICTURES=$out TEST_RUNNER_READ_FILM=$out/marks xcodebuild test-without-building -xctestrun "$(ls build/app/Build/Products/Hands_*.xctestrun)" -destination "id=$UDID" -parallel-testing-enabled NO \
  -collect-test-diagnostics never -only-testing:Hands/Hands/testFilm 2>&1 | grep -E "error:|passed \(|failed \(" || true
python3 -c 'import time; print("end %.3f" % time.time())' >> "$out/marks"
kill -INT $film; wait $film || true
xcrun simctl uninstall "$UDID" network.aza.read.next
