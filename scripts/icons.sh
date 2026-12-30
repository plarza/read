#!/bin/sh
# The app's icon is hosts/AppIcon.icon. This renders the README's copy of it, only when it became another.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
"/Applications/Xcode.app/Contents/Applications/Icon Composer.app/Contents/Executables/ictool" hosts/AppIcon.icon --export-image --output-file "$tmp/icon.png" --platform iOS --rendition Default --width 1024 --height 1024 --scale 1 >/dev/null
magick "$tmp/icon.png" -resize 512x512 -strip -depth 8 "$tmp/out.png"
cmp -s "$tmp/out.png" docs/icon.png || cp "$tmp/out.png" docs/icon.png
