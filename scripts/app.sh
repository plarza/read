#!/bin/sh
# The iPhone's app in the simulator, on invented books and a library of its own that is thrown away: the main ways through it, each step held to what must be there then.
#   scripts/app.sh             builds it and does all of tests/app.txt
#   scripts/app.sh mac         the same with the Mac's app, in a window nobody sees
#   scripts/app.sh hands       real fingers instead (tests/hands); its pictures go to build/hands
#   scripts/app.sh "SCRIPT"    does that instead: hosts/checks.m says what there is to do. SHOT=x.png: a picture at the end
# Its simulator is one of those all apps share, in its turn (~/aza/rebuild/sim.sh; PAD=1: the iPad); its window is never opened.
set -eu
cd "$(dirname "$0")/.."
if [ "${1:-}" != in-turn ]; then
  mise run project; python3 tests/make-fixtures.py > /dev/null; python3 tests/make-complete.py tests/fixtures
  if [ "${1:-}" = mac ]; then
    xcodebuild -project Read.xcodeproj -scheme Read-macOS -configuration Debug -destination 'generic/platform=macOS' -derivedDataPath build/app -jobs 4 CODE_SIGNING_ALLOWED=NO -quiet build
    own=$PWD/build/app/mac; rm -rf "$own"; mkdir -p "$own/given"; cp tests/fixtures/*.epub tests/fixtures/*.pdf "$own/given/"
    left=${2:-$(grep -v '^#' tests/app.txt | sed 's/^mac //' | tr '\n' ';')} testing=-uiTesting bad=0
    while [ -n "$left" ]; do
      now=${left%%;again;*}; [ "$now" = "$left" ] && left= || left=${left#*;again;}
      READ_LIBRARY=$own READ_ADD=${testing:+$own/given} AZ_TELL=1 READ_DRIVE="$now; quit" build/app/Build/Products/Debug/Read.app/Contents/MacOS/Read $testing 2>&1 | grep -E '^(ok|FAIL|[0-9]+ failed|[a-z].*|tell .*first frame)' | tee build/app/said
      grep -q '^0 failed' build/app/said || bad=1; testing=
    done
    exit $bad
  fi
  if [ "${1:-}" = hands ]; then
    mkdir -p build/hands
    xcodebuild -project Read.xcodeproj -scheme Hands -destination 'generic/platform=iOS Simulator' -derivedDataPath build/app -jobs 4 -quiet build-for-testing
    TEST_RUNNER_READ_BOOKS=$PWD/tests/fixtures TEST_RUNNER_READ_PICTURES=$PWD/build/hands exec ~/aza/rebuild/sim.sh ${PAD:+--ipad} read xcodebuild test-without-building -xctestrun "$(ls build/app/Build/Products/Hands_*.xctestrun)" \
      -destination "id=%UDID%" -parallel-testing-enabled NO -collect-test-diagnostics never -test-timeouts-enabled YES -maximum-test-execution-time-allowance 120 ${2:+"-only-testing:Hands/Hands/$2"}
  fi
  xcodebuild -project Read.xcodeproj -scheme Read-iOS -configuration Debug -destination 'generic/platform=iOS Simulator' -derivedDataPath build/app -jobs 4 CODE_SIGNING_ALLOWED=NO -quiet build
  SIM_ANY=1 exec ~/aza/rebuild/sim.sh ${PAD:+--ipad} read "$PWD/scripts/app.sh" in-turn "${1:-$(grep -v -e '^#' -e '^mac ' tests/app.txt | tr '\n' ';')}"
fi
out=$PWD/build/app/said
xcrun simctl install "$UDID" build/app/Build/Products/Debug-iphonesimulator/Read.app
own=$(xcrun simctl get_app_container "$UDID" network.aza.read data)/tmp/check; rm -rf "$own"; mkdir -p "$own/given"; cp tests/fixtures/*.epub tests/fixtures/*.pdf "$own/given/"
export SIMCTL_CHILD_READ_LIBRARY="$own" SIMCTL_CHILD_READ_TESTING=1 SIMCTL_CHILD_READ_ADD="$own/given" SIMCTL_CHILD_AZ_TELL=1
bad=0 left=$2
while [ -n "$left" ]; do                                       # `again`: the app is ended and opened again
  now=${left%%;again;*}; [ "$now" = "$left" ] && left= || left=${left#*;again;}
  [ -z "${SHOT:-}" ] || [ -n "$left" ] || now="$now; tell SHOT; wait 3"
  SIMCTL_CHILD_READ_DRIVE="$now; quit" xcrun simctl launch --console-pty --terminate-running-process "$UDID" network.aza.read > "$out" 2>&1 & launched=$!
  if [ -n "${SHOT:-}" ] && [ -z "$left" ]; then for i in $(seq 256); do ! grep -q '^SHOT' "$out" || break; sleep .25; done; xcrun simctl io "$UDID" screenshot "$SHOT" > /dev/null; fi
  wait $launched || true
  tr -d '\r' < "$out" | grep -v '^tell ' || true; grep 'first frame' "$out" || true
  tr -d '\r' < "$out" | grep -q '^0 failed' || bad=1
  unset SIMCTL_CHILD_READ_TESTING SIMCTL_CHILD_READ_ADD
done
rm -rf "$own"
exit $bad
