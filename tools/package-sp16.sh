#!/bin/sh
# The SP-16 release ZIP, whose contents are dragged into the stick's Plugins folder: Psychic.clap, and the control guide
# with every licence in Psychic/docs/. The sp16plugins packager makes it and checks that the .clap is a 32-bit ARM ELF.
#   tools/package-sp16.sh SP16PLUGINS_CHECKOUT build/Psychic-sp16.clap build/Psychic-0.3.3-sp16.1-SP-16.zip
set -eu
if [ "$#" -ne 3 ]; then
    echo "Usage: $0 <sp16plugins checkout> <unit .clap> <output.zip>" >&2
    exit 2
fi
case "$(basename -- "$3")" in
    Psychic-*-SP-16.zip) ;;
    *) echo "Name the ZIP Psychic-<version>-SP-16.zip" >&2; exit 2 ;;
esac
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
trap 'exit 1' HUP INT TERM
mkdir -p "$stage/docs/licenses"
cp "$2" "$stage/Psychic.clap"
cp "$repo"/docs/control-guides/sp16/README.md "$repo"/docs/control-guides/sp16/*.png "$stage/docs/"
cp "$repo/LICENSE.txt" "$repo/THIRD_PARTY.md" "$stage/docs/"
cp "$repo"/licenses/*.txt "$stage/docs/licenses/"
cp "$repo/third_party/clap/LICENSE" "$stage/docs/licenses/MIT-CLAP.txt"
sh "$1/template/package.sh" "$stage/Psychic.clap" "$stage/docs" "$3"
