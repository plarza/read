#!/bin/sh
# The interface without the app: no window, no network, on invented books in a folder of its own.
#   do "SCRIPT" OUT.png [phone|pad|window|WxH|320x696@3.77] [dark] [many|books=N|odd|real] [still]   does it and draws what is there then. WxH@SCALE: a phone or an iPad with larger letters
#   shots OUT [ONLY] [real]     every screen, on each kind of device, light and dark        film "SCRIPT" OUT.png [N [SECONDS]] …   what moves after the script, N pictures side by side
#   bench                what a frame costs while things move                         robot [N]        opens all there is, at every size, and holds it against what every app promises
#   play N [SEED]        N random things, under the sanitizers                        check            what went wrong once, under the sanitizers
#   build                only compiles
# A script: `tap x y`, `name Label` (taps what is called so), `drag x y dx dy [held]`, `hold x y`, `right x y`, `pointer x y`, `pick 40 90` (selects those letters of the page), `wheel dx dy x y`, `pinch scale x y`, `key esc|return|left|…|a`, `cmd f`,
# `type words`, `wait seconds`, `back`, `open 3` or `open large` (a book), `settings [page]`, `do find` (a menu's command), `dark 0|1`, `account in synced` (as if: out, asking, whose, nameless, in, away, failed; syncing, sending, synced, offline, full, newer), `welcome`, `url network-aza-read://…`, `add FILE,FILE`, `cover FILE`, `again` (closed and opened again), `indexed` (waits until every book's words are read), `names` (says what can be touched, and where), `shot OUT.png`, with `;` between them.
# real: philosophy and science, which bench/shelf.sh brings into .build/shelf (SHELF: another folder). Pictures anyone sees are of those.
# WHO=me: a build of one's own beside everybody's. ENGINE, AZA: other copies of the engine and of libaza. JOBS: 2.
set -e
cd "$(dirname "$0")/../.."
OUT=$PWD/build/ui${WHO:+-$WHO}; SAN=; case "$1" in play | check) OUT=$OUT-play; SAN=address,undefined ;; esac
ENGINE=$(cd "${ENGINE:-$([ -d .deps/std/engine ] && echo .deps/std/engine || echo ../ui-read/engine)}" && pwd -P); AZA=$(cd "${AZA:-$([ -d .deps/std/c ] && echo .deps/std/c || echo ../protocol-read/c)}" && pwd -P); export ENGINE AZA
mkdir -p "$OUT"
# One builds at a time in a folder; the others wait for it, and then there is nothing left to do. Each runs a copy of its own.
lockf -k "$OUT/lock" sh -ec '[ "$1/ui.metallib" -nt "$ENGINE/gen/ui.metal" ] && [ "$1/scene.metallib" -nt "$ENGINE/gen/scene.metal" ] || "$ENGINE/shaders.sh" macosx "$1"
  mkdir -p build/compiled; find build/compiled -mmin +480 -delete
  [ ! -d build/invented ] || find build/invented -maxdepth 1 -name "library-*" -mmin +64 -exec rm -rf {} + 2>/dev/null || true   # made anew now and then: by the core as it is now
  make -s -k -j"${JOBS:-2}" -C tests/ui OUT="$1" SAN="$2" ENGINE="$ENGINE" AZA="$AZA" all; cp -c "$1/main" "$1/main.$3"' - "$OUT" "$SAN" $$
[ "$1" != build ] || { rm -f "$OUT/main.$$"; exit 0; }
trap 'rm -rf "$OUT/main.$$" "$OUT/run.$$"*; find "$HOME/Library/Preferences" -maxdepth 1 -name "network.aza.read.tests.*" -mmin +64 -delete 2> /dev/null || true' EXIT; trap 'exit 130' INT TERM
export SHADERS="$OUT" WORK="$OUT/run.$$" BOOKS="$PWD/.build/books" MADE="$PWD/build/invented" ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
[ -f .build/books/large.pdf ] || python3 bench/books.py .build/books novel small rtl german pdf
# Each on its own device or size, some beside each other; what they say comes in order.
several() { # how many at once, what to do, its last word…
  most=$1 what=$2 also=$3 bad=0 jobs= n=0; shift 3
  for i in "$@"; do
    WORK="$WORK.$i" "$OUT/main.$$" $what $also $i > "$OUT/$what.$i" 2>&1 & jobs="$jobs $!"; n=$((n + 1))
    [ $((n % most)) != 0 ] || { for j in $jobs; do wait $j || bad=1; done; jobs=; }
  done
  for j in $jobs; do wait $j || bad=1; done
  for i in "$@"; do cat "$OUT/$what.$i"; done
  exit $bad
}
[ "$1" != robot ] || several 2 robot "${2:-256}" 0 1 2 3 4 5 6
[ "$1$2" != check ] || several 3 check "" 0 1 2
"$OUT/main.$$" "$@"
