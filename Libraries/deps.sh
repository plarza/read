#!/bin/sh
# Unpacks our libraries at the commits in deps.lock into .deps/ (ignored): they aren't published yet.
# aza-sync brings the aza-store and aza it builds against, so there is one of each. Usage: ./deps.sh [latest]
set -eu
cd "$(dirname "$0")"
repos=../..
if [ "${1:-}" = latest ]; then
  { for name in sync core; do echo "$name $(git -C $repos/$name rev-parse main)"; done; echo "ui $(git -C $repos/ui rev-parse rebuild)"; } > deps.lock
fi
unpack() { # repo, commit, folder
  [ "$(cat "$3/.rev" 2>/dev/null || true)" = "$2" ] && return
  rm -rf "$3"; mkdir -p "$3"
  git -C "$repos/$1" archive "$2" | tar -xm -C "$3"  # stamped now: cargo goes by time
  echo "$2" > "$3/.rev"
}
pin() { sed -n "s/^$1 //p" "$2"; }
unpack sync "$(pin sync deps.lock)" .deps/sync
unpack core "$(pin core deps.lock)" .deps/core
unpack ui "$(pin ui deps.lock)" .deps/ui
for name in store protocol; do unpack $name "$(pin $name .deps/sync/deps.lock)" .deps/sync/.deps/$name; done
