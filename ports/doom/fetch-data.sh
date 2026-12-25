#!/bin/sh
# Downloads the Freedoom game data into ports/doom/data.
set -eu
cd "$(dirname "$0")"
version=0.13.0
archive=data/freedoom.zip
mkdir -p data
curl -fsSL --proto '=https' -o "$archive" \
    "https://github.com/freedoom/freedoom/releases/download/v$version/freedoom-$version.zip"
echo "3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59  $archive" | sha256sum -c -
unzip -DDjoq "$archive" "*/freedoom1.wad" "*/COPYING.txt" "*/CREDITS.txt" "*/CREDITS-MUSIC.txt" -d data
rm -f "$archive"
