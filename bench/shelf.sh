#!/bin/sh
# shelf.sh OUT: real books for the pictures, philosophy and science, whole and free to read. What is there already stays.
set -eu
mkdir -p "$1"; cd "$1"
get() { # name, address: as it is
  curl -fsSL -m 50 -o "$1.part" "$2" && mv "$1.part" "$1.epub"
}
made() { # name, a Standard Ebooks repository, a cover at Open Library: the source of one of theirs is a book already. Theirs all wear the same cover, so each has that of an edition in print
  git clone -q --depth 1 "https://github.com/standardebooks/$2" ".$1" && (
    cd ".$1/src" && curl -fsSL -m 50 -o epub/images/cover.jpg "https://covers.openlibrary.org/b/id/$3-L.jpg" &&
      sed -i '' 's#href="images/cover.svg" id="cover.svg" media-type="image/svg+xml"#href="images/cover.jpg" id="cover.jpg" media-type="image/jpeg"#' epub/content.opf &&
      rm epub/images/cover.svg && zip -q0X "../../$1.part" mimetype && zip -q9rX "../../$1.part" META-INF epub) && mv "$1.part" "$1.epub"
  rm -rf ".$1"
}
n=0
while read -r name from cover; do
  [ ! -s "$name.epub" ] || continue
  case "$from" in
  [0-9]*) get "$name" "https://www.gutenberg.org/ebooks/$from.epub3.images" ;;
  *) made "$name" "$(echo "$from" | tr / _)" "$cover" ;;
  esac || echo "$name didn't come" >&2 &
  n=$((n + 1)); [ $((n % 4)) != 0 ] || wait
done <<'L'
meditations marcus-aurelius/meditations/george-long 211529
origin charles-darwin/the-origin-of-species 119196
tractatus ludwig-wittgenstein/tractatus-logico-philosophicus/c-k-ogden 262069
relativity 30155
zarathustra friedrich-nietzsche/thus-spake-zarathustra/thomas-common 93567
candle 14474
ethics aristotle/nicomachean-ethics/f-h-peters 6544424
beagle charles-darwin/the-voyage-of-the-beagle 1049293
enquiry david-hume/an-enquiry-concerning-human-understanding 132414
problems bertrand-russell/the-problems-of-philosophy 10948858
beyond friedrich-nietzsche/beyond-good-and-evil/helen-zimmern 11542235
tao laozi/tao-te-ching/james-legge 22158
leviathan thomas-hobbes/leviathan 252565
letters seneca/moral-letters-to-lucilius/richard-m-gummere 103759
walden henry-david-thoreau/walden 15611481
descartes rene-descartes/philosophical-works/john-veitch 15106266
plato plato/dialogues/benjamin-jowett 14397903
principia g-e-moore/principia-ethica 314275
pragmatism william-james/pragmatism 311618
consolation boethius/the-consolation-of-philosophy/h-r-james 103756
liberty john-stuart-mill/on-liberty 14660037
L
wait
