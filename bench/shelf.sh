#!/bin/sh
# shelf.sh OUT: real books for the pictures, philosophy and science, whole and free to read. What is there already stays.
set -eu
mkdir -p "$1"; cd "$1"
get() { # name, address: as it is
  curl -fsSL -m 50 -o "$1.part" "$2" && mv "$1.part" "$1.epub"
}
made() { # name, a Standard Ebooks repository: a book's source is a book already, but for its cover, which Read takes as a photograph
  git clone -q --depth 1 "https://github.com/standardebooks/$2" ".$1" && (
    cd ".$1/src" && sed -i '' 's#class="title-box"#style="fill:\#000;fill-opacity:.75"#' epub/images/cover.svg && sips -s format jpeg epub/images/cover.svg --out epub/images/cover.jpg > /dev/null &&
      sed -i '' 's#href="images/cover.svg" id="cover.svg" media-type="image/svg+xml"#href="images/cover.jpg" id="cover.jpg" media-type="image/jpeg"#' epub/content.opf &&
      rm epub/images/cover.svg && zip -q0X "../../$1.part" mimetype && zip -q9rX "../../$1.part" META-INF epub) && mv "$1.part" "$1.epub"
  rm -rf ".$1"
}
n=0
while read -r name from; do
  [ ! -s "$name.epub" ] || continue
  case "$from" in
  [0-9]*) get "$name" "https://www.gutenberg.org/ebooks/$from.epub3.images" ;;
  *) made "$name" "$(echo "$from" | tr / _)" ;;
  esac || echo "$name didn't come" >&2 &
  n=$((n + 1)); [ $((n % 4)) != 0 ] || wait
done <<'L'
meditations marcus-aurelius/meditations/george-long
origin charles-darwin/the-origin-of-species
tractatus ludwig-wittgenstein/tractatus-logico-philosophicus/c-k-ogden
relativity 30155
zarathustra friedrich-nietzsche/thus-spake-zarathustra/thomas-common
candle 14474
ethics aristotle/nicomachean-ethics/f-h-peters
beagle charles-darwin/the-voyage-of-the-beagle
enquiry david-hume/an-enquiry-concerning-human-understanding
problems bertrand-russell/the-problems-of-philosophy
beyond friedrich-nietzsche/beyond-good-and-evil/helen-zimmern
tao laozi/tao-te-ching/james-legge
leviathan thomas-hobbes/leviathan
letters seneca/moral-letters-to-lucilius/richard-m-gummere
walden henry-david-thoreau/walden
descartes rene-descartes/philosophical-works/john-veitch
plato plato/dialogues/benjamin-jowett
principia g-e-moore/principia-ethica
pragmatism william-james/pragmatism
consolation boethius/the-consolation-of-philosophy/h-r-james
liberty john-stuart-mill/on-liberty
L
wait
