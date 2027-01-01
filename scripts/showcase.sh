#!/bin/sh
# docs/showcase.webp: Read in a window and on two phones, drawn without either, on real books.
set -eu
cd "$(dirname "$0")/.."
out=build/showcase; rm -rf "$out"; mkdir -p "$out"
bench/shelf.sh .build/shelf
tests/ui/run.sh do "wait 1" "$out/window.png" 1280x788 real
tests/ui/run.sh do "open 0; wait 2" "$out/page.png" phone real
tests/ui/run.sh do "wheel 0 240 200 500; wait 2" "$out/library.png" phone dark real
cut() { # picture, radius, width of its rim: its corners taken off, a rim as a phone's round it
  set -- "$1" "$2" "$3" $(magick identify -format '%w %h' "$out/$1.png")
  magick "$out/$1.png" \( -size "$4x$5" xc:black -fill white -draw "roundrectangle 0,0 $(($4 - 1)),$(($5 - 1)) $2,$2" \) -alpha off -compose CopyOpacity -composite "$out/$1-cut.png"
  [ "$3" = 0 ] || magick -size "$(($4 + 2 * $3))x$(($5 + 2 * $3))" xc:none -fill '#101012' -draw "roundrectangle 0,0 $(($4 + 2 * $3 - 1)),$(($5 + 2 * $3 - 1)) $(($2 + $3)),$(($2 + $3))" "$out/$1-cut.png" -geometry "+$3+$3" -composite "$out/$1-cut.png"
}
cut window 36 0; cut library 165 32; cut page 165 32
shaded() { magick "$out/$1-cut.png" ${2:+-resize "$2"} \( +clone -background black -shadow 32x32+0+24 \) +swap -background none -layers merge +repage "$out/$1-shaded.png"; }
shaded window; shaded library 560x; shaded page 560x
magick -size 3296x1804 xc:none "$out/window-shaded.png" -geometry +0+0 -composite "$out/library-shaded.png" -geometry +2580+176 -composite "$out/page-shaded.png" -geometry +2020+410 -composite -define webp:lossless=false -quality 88 docs/showcase.webp
