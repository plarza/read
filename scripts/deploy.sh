#!/bin/sh
# Release build, install and launch on the iPhone (DEVICE=<udid> for another), and install on this Mac.
set -eu
set -o pipefail
cd "$(dirname "$0")/.."
DEVICE="${DEVICE:-00008140-0012601E0A0B001C}"
xcodegen generate >/dev/null
xcodebuild -project Read.xcodeproj -scheme Read-iOS -configuration Release -destination "id=$DEVICE" \
  -derivedDataPath build -allowProvisioningUpdates build | grep -E 'error:|BUILD'
xcrun devicectl device install app --device "$DEVICE" "$PWD/build/Build/Products/Release-iphoneos/Read.app" | tail -2
xcrun devicectl device process launch --device "$DEVICE" network.aza.read | tail -1 || true
xcodebuild -project Read.xcodeproj -scheme Read-macOS -configuration Release -derivedDataPath build \
  -allowProvisioningUpdates build | grep -E 'error:|BUILD'
rm -rf /Applications/Read.app && cp -R build/Build/Products/Release/Read.app /Applications/
