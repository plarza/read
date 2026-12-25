#!/bin/sh
# Unpacks the engine of the app this one replaces (commit 58bfb10) into .before/ (ignored), to compare with. Its files are
# as they were, but for the menus in Typography.swift, which belong to its screens.
set -eu
cd "$(dirname "$0")"
commit=58bfb10
out=.before/Before
[ "$(cat .before/.rev 2>/dev/null || true)" = "$commit" ] && exit 0
rm -rf .before; mkdir -p $out
for f in Core/Book Core/EPUB Core/Importer Core/LaunchSettings Core/Library Core/Log Core/SearchIndex Core/XML Core/Zip \
         Reader/Typography Reader/Native/BookSource Reader/Native/CFI Reader/Native/Chapter Reader/Native/Fonts Reader/Native/Markup \
         Reader/Native/Pages Reader/Native/Styles Reader/Native/Typeset Sync/Sync; do
  git show "$commit:Shared/$f.swift" | sed -e '/^\/\/\/ ⌘F searches the open book/,$d' -e '/Bench\./d' > "$out/$(basename $f).swift"
done
echo "$commit" > .before/.rev
