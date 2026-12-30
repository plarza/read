#!/bin/sh
# link.sh OUT "clang and its flags": the program out of the objects that are there. Where something isn't there yet, the program that was linked last stands.
set -e
out=$1 cc=$2 objects=$(cat "$1/objects")
[ -x "$out/main" ] && cmp -s "$out/objects" "$out/linked" && [ -z "$(find $objects "$0" -newer "$out/main" 2>/dev/null | head -1)" ] && exit 0
if ${GATE:-} $cc $objects -o "$out/main.new" 2> "$out/link.log"; then mv "$out/main.new" "$out/main"; cp "$out/objects" "$out/linked"; exit 0; fi
echo "It doesn't link$([ ! -x "$out/main" ] || echo ", and is as it was at $(date -r "$out/main" +%H:%M)"): $(grep -E '^  "_|duplicate symbol|error:' "$out/link.log" | head -8 | tr -s ' \n' ' ' | cut -c1-600)"
[ -x "$out/main" ]
