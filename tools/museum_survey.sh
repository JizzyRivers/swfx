#!/bin/sh
# Looks inside the Flashpoint download without unpacking it: lists what each zip holds and copies out the
# catalogue database. Only reads the download; everything it writes goes in ~/swf-museum.
#   sudo sh ~/swf-archive/museum_survey.sh
set -eu
src=/srv/nextcloud-data/flashpoint/14_packed
owner=${SUDO_USER:-robert}
out=$(getent passwd "$owner" | cut -d: -f6)/swf-museum
mkdir -p "$out/lists"

cp "$src/_README.md" "$src/fp-index.json" "$out/" 2>/dev/null || true
for zip in "$src"/*.zip; do
    name=$(basename "$zip" .zip)
    echo "listing $name"
    unzip -Z1 "$zip" > "$out/lists/$name.txt" || echo "could not list $name"
done

found=0
for list in "$out"/lists/*.txt; do
    name=$(basename "$list" .txt)
    grep -i 'flashpoint\.sqlite$' "$list" > "$out/db.tmp" || continue
    while IFS= read -r entry; do
        echo "copying $entry from $name"
        unzip -p "$src/$name.zip" "$entry" > "$out/flashpoint.sqlite"
        found=1
    done < "$out/db.tmp"
done
rm -f "$out/db.tmp"
chown -R "$owner": "$out"
[ "$found" = 1 ] && echo "done: catalogue in $out/flashpoint.sqlite" || echo "done: no flashpoint.sqlite found, lists are in $out/lists"
