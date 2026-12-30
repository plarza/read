#!/bin/sh
# cc.sh FILE OBJECT CLANG… : compiles it, unless the same was compiled before, by anybody: what it comes to with all its headers read in, comments and all that isn't for it aside. So a comment in a header that
# all include costs nothing, nor does a new function there (key.py), and of ten builds beside each other only the first makes anything.
src=$1 o=$2; shift 2
rm -f "$o.fails"
made() { touch -r "$o.began" "$o"; rm -f "$o.i"; }            # as old as what it was made of: a header that changed meanwhile is newer
# What was read is what is compiled, however long that waits: but Objective-C loses something of Apple's headers so, and is looked at once more when it is made.
[ "${src%.m}" = "$src" ] && what="-x cpp-output -c $o.i" || what="-c $src"
: > "$o.began"
"$@" -E -MMD -MP -MF "${o%.o}.d" -MT "$o" "$src" -o "$o.i" 2> "$o.said"; ok=$?
if [ $ok = 0 ]; then
  key=$(/usr/bin/python3 "${0%/*}/key.py" "$src" "$o.i" "$@"); kept=$CACHE/$key
  if [ -f "$kept.o" ]; then cp -c "$kept.o" "$o"; touch "$kept.o"; made; exit 0; fi
  if [ -f "$kept.bad" ]; then cp "$kept.bad" "$o.said"; ok=1
  else
    # One makes it; who wants the same meanwhile waits for that one, and not for a turn of their own.
    lockf -k "$kept.lock" sh -c 'kept=$1 new=$2 gate=$3; shift 3; [ ! -f "$kept" ] || exec cp -c "$kept" "$new"; $gate "$@" -o "$new" && cp -c "$new" "$kept.new" && mv "$kept.new" "$kept"' - "$kept.o" "$o.new" "${GATE:-}" "$@" $what 2> "$o.said"; ok=$?
    [ $ok = 0 ] || grep -q 'error:' "$o.said" || exit 1       # it was stopped: that says nothing about the file
    if [ $ok = 0 ] && [ "$what" = "-c $src" ]; then
      "$@" -E "$src" -o "$o.i" 2> /dev/null || true
      [ "$(/usr/bin/python3 "${0%/*}/key.py" "$src" "$o.i" "$@")" = "$key" ] || { rm -f "$kept.o" "$o.new"; exec "$0" "$src" "$o" "$@"; }
    fi
    if [ $ok = 0 ]; then mv "$o.new" "$o"; made; cat "$o.said"; exit 0; fi
    cp "$o.said" "$kept.bad"
  fi
fi
: > "$o.fails"
was='LEFT OUT'; [ ! -f "$o" ] || was='AS IT WAS'
echo "$was: ${src#"$ROOT/"} doesn't compile: $(grep -m2 error: "$o.said" | sed 's|.*/\([^/]*:[0-9]*\):[0-9]*: |\1: |' | tr '\n' ' ')"
exit 0                                                          # the others go on
