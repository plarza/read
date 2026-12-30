#!/bin/sh
# XPointer <-> CFI against crengine itself, on every 7th word of a folder of EPUBs, and on all of a book of what is wrong with books (odd.py): `check.sh [folder]`, by itself
# the invented books of bench/books.py. In Docker, a few minutes the first time. KOREADER: another version of it, or the address of a build.
set -eu
cd "$(dirname "$0")/../.."
books=${1:-.build/books}
version=${KOREADER:-v2026.07.1}
case $version in http*) from=$version ;; *) from=https://github.com/koreader/koreader/releases/download/$version/koreader-linux-arm64-$version.tar.xz ;; esac
work=.build/kindle-check/$(basename "$from" .tar.xz)
[ -d "$books" ] || python3 bench/books.py "$books"
if [ ! -x "$work/ko/lib/koreader/luajit" ]; then
  mkdir -p "$work/ko"
  curl -fsSL "$from" | tar xJ -C "$work/ko"
fi
make -s -C kindle/helper build/release/readsync
kindle/tools/odd.py "$work/odd.epub"
rm -f "$work/odd.epub.tsv"
bad=0
for book in "$work/odd.epub" "$books"/*.epub; do
  name=$(basename "$book")
  words=$work/$name.tsv
  every=7
  [ "$name" = odd.epub ] && every=1
  [ -e "$words" ] || docker run --rm --platform linux/arm64 -v "$PWD/$work/ko/lib/koreader:/ko" -v "$PWD/kindle/tools:/t:ro" -v "$(cd "$(dirname "$book")" && pwd):/books:ro" -w /ko \
    debian:trixie-slim timeout 256 ./luajit /t/crengine-words.lua "/books/$name" 400000 2> /dev/null | awk -v n=$every '/^\/body/ && NR % n == 0' > "$words"
  [ -s "$words" ] || { echo "$name: crengine doesn't open it"; continue; }
  said=$(kindle/helper/build/release/readsync check "$book" "$words") || { bad=1; echo "$said" | head -"${MOST:-4}"; }
  echo "$name: $(echo "$said" | tail -1)"
done
exit $bad
