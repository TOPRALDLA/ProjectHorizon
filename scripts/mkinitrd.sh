#!/bin/sh
# Collects user programs, assets and packages into build/initrd.tar.
set -eu

root=build/root
rm -rf "$root" build/pkg
mkdir -p "$root/bin" "$root/usr/bin" "$root/usr/apps" "$root/usr/share/fonts" "$root/repo"

archive() { # directory output
    (cd "$1" && tar --format=ustar --owner=0 --group=0 --numeric-owner --mode=go-w --sort=name \
        --mtime='2026-01-01 00:00Z' -cf - *) > "$2"
}
value() { sed -n "s/^$1=//p" "$2"; }

for file in user/bin/*.c; do
    name=$(basename "$file" .c)
    install -m 755 "build/user/bin/$name" "$root/bin/$name"
done
for file in user/apps/*.c; do
    name=$(basename "$file" .c)
    install -m 755 "build/user/apps/$name" "$root/usr/bin/$name"
done
install -m 644 user/share/*.app "$root/usr/apps/"
install -m 644 assets/miyabi.fnt "$root/usr/share/fonts/miyabi.fnt"
install -m 644 assets/OFL-MiyabiSans.txt "$root/usr/share/fonts/OFL-MiyabiSans.txt"
install -m 644 assets/fixed-8x16.psf "$root/usr/share/fonts/fixed.psf"

doom_data=ports/doom/data
if [ -f "$doom_data/freedoom1.wad" ]; then
    mkdir -p "$root/usr/share/doom"
    install -m 755 build/user/bin/doom "$root/bin/doom"
    install -m 644 ports/doom/doom.app "$root/usr/apps/7-doom.app"
    install -m 644 ports/doom/LICENSE "$root/usr/share/doom/LICENSE-engine.txt"
    install -m 644 "$doom_data"/* "$root/usr/share/doom/"
else
    echo "DOOM skipped: run 'make doom-data' to include it." >&2
fi

for directory in packages/*/; do
    name=$(basename "$directory")
    stage=build/pkg/$name
    mkdir -p "$stage/opt/bin"
    install -m 644 "$directory/control" "$stage/control"
    install -m 755 "build/user/packages/$name" "$stage/opt/bin/$name"
    if [ -f "$directory/app" ]; then
        mkdir -p "$stage/opt/apps"
        install -m 644 "$directory/app" "$stage/opt/apps/$name.app"
    fi
    archive "$stage" "$root/repo/$name.ttp"
    printf '%s|%s|%s|%s|%s|%s|%s\n' "$name" "$(value version "$directory/control")" \
        "$(stat -c %s "$root/repo/$name.ttp")" "$(sha256sum "$root/repo/$name.ttp" | cut -d' ' -f1)" \
        "$(value depends "$directory/control")" "$(value title "$directory/control")" \
        "$(value description "$directory/control")" >> "$root/repo/index"
done
archive "$root" build/initrd.tar
