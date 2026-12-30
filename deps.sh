#!/bin/sh
# Our two shared repositories, protocol and ui, in .deps/ (ignored): at the commits in deps.lock, from the checkouts beside this one or from the forge. A checkout beside
# this one that is made for Read (../protocol-read, ../ui-read) is ahead of its commit, and is used as it lies. Usage: ./deps.sh [latest]
set -eu
cd "$(dirname "$0")"
repos=..
if [ "${1:-}" = latest ]; then
  while read -r name _; do echo "$name $(git -C "$repos/$name" rev-parse main)"; done < deps.lock > .deps.new; mv .deps.new deps.lock
fi
unpack() { # repo, commit
  to=.deps/$1; mkdir -p .deps
  if [ -d "$repos/$1-read" ]; then [ -L "$to" ] || rm -rf "$to"; ln -sfn "../$repos/$1-read" "$to"; return; fi
  [ ! -L "$to" ] || rm "$to"
  [ "$(cat "$to/.rev" 2>/dev/null || true)" = "$2" ] && return
  from=$repos/$1
  if ! git -C "$from" cat-file -e "$2" 2>/dev/null; then
    from=.deps/.forge/$1; [ -d "$from" ] || git clone -q --bare "https://git.aza.network/aza/$1" "$from"
    git -C "$from" fetch -q origin "$2"
  fi
  rm -rf "$to"; mkdir -p "$to"
  git -C "$from" archive "$2" | tar -xm -C "$to"
  echo "$2" > "$to/.rev"
}
while read -r name rev; do unpack "$name" "$rev"; done < deps.lock
