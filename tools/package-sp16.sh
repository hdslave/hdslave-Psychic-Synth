#!/bin/sh
# The SP-16 ZIP: Plugins/Psychic.clap, and the control guide with every licence in PluginDocs/hdslave Psychic-docs/.
# The sp16plugins packager checks that the .clap is a 32-bit ARM ELF and lays out the stick.
#   tools/package-sp16.sh SP16PLUGINS_CHECKOUT build/Psychic-sp16.clap build/Psychic-0.3.3-sp16.1.zip
set -eu
if [ "$#" -ne 3 ]; then
    echo "Usage: $0 <sp16plugins checkout> <unit .clap> <output.zip>" >&2
    exit 2
fi
case "$3" in
    *.zip) ;;
    *) echo "Output must have a .zip extension" >&2; exit 2 ;;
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
sh "$1/template/package.sh" --name "hdslave Psychic" "$stage/Psychic.clap" "$stage/docs" "$3"
