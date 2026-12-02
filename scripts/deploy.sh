#!/bin/sh
# Release build installed on this Mac, and the iPhone's through TestFlight. Never installed on a phone directly.
set -eu
set -o pipefail
cd "$(dirname "$0")/.."
xcodegen generate >/dev/null
xcodebuild -project Read.xcodeproj -scheme Read-macOS -configuration Release -derivedDataPath build \
  -allowProvisioningUpdates build | grep -E 'error:|BUILD'
rm -rf /Applications/Read.app && cp -R build/Build/Products/Release/Read.app /Applications/
scripts/testflight.sh "$@"
