#!/bin/sh
# good.sh OUT GOOD ROOT AZA ENGINE OBJECT… : which objects go into the program. The core with libaza, and the engine, are each taken whole: while a file of one doesn't compile, all of it is what it was when it
# last did, for whoever builds. Half of a core with half of another crashes in ways that are nobody's fault. The interface goes file by file.
set -e
out=$1 good=$2 root=$3 aza=$4 engine=$5; shift 5
mkdir -p "$good"
whole() { # name, folders…
  name=$1; shift
  mine=$(for o in $all; do for f in "$@"; do case "$o" in ("$out$f"/*) echo "$o" ;; esac; done; done)
  bad=$(for o in $mine; do [ -f "$o" ] && [ ! -f "$o.fails" ] || echo "${o#"$out$root/"}"; done)
  if [ -z "$bad" ]; then
    if [ ! -f "$good/$name.list" ] || [ -n "$(find $mine -newer "$good/$name.list" | head -1)" ]; then
      new=$good/$name.$$; mkdir -p "$new"; n=0
      for o in $mine; do n=$((n + 1)); cp -c "$o" "$new/$n-$(basename "$o")"; echo "$new/$n-$(basename "$o")"; done > "$new.list"
      mv "$new.list" "$good/$name.list"
      find "$good" -mindepth 1 -maxdepth 1 -type d -mmin +16 ! -path "$new" -exec rm -rf {} +   # somebody may link from the one before
    fi
    echo "$mine"
  elif [ -f "$good/$name.list" ]; then echo "The $name is as it was at $(date -r "$good/$name.list" +%H:%M), whole: these don't compile now: $(echo $bad)" >&2; cat "$good/$name.list"
  else for o in $mine; do [ ! -f "$o" ] || echo "$o"; done; fi
}
all=$*
whole core "$root/core" "$aza"
whole engine "$engine/src" "$engine/hosts"
for o in $all; do case "$o" in ("$out$root/core"/* | "$out$aza"/* | "$out$engine/src"/* | "$out$engine/hosts"/*) ;; (*) [ ! -f "$o" ] || echo "$o" ;; esac; done
