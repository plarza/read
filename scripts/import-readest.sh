#!/bin/sh
# Copies this Mac's Readest library into Read's: books, covers, places, highlights, bookmarks.
# Safe to run again: only what changed in Readest since comes in. Extra args go to read-import
# (--cloud <json>, --fixes <json>, --replace <hash>=<file>, --dry-run).
set -eu
cd "$(dirname "$0")/.."
xcodegen generate >/dev/null
xcodebuild -project Read.xcodeproj -scheme read-import -configuration Release -derivedDataPath build build | grep -E 'error:|BUILD FAILED' || true
exec build/Build/Products/Release/read-import "$HOME/Library/Application Support/com.bilingify.readest/Readest" "$@"
