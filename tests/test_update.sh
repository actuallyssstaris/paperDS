#!/bin/sh
# scripts/paperds-update.sh on the host, against a fake release served over
# file:// URLs (curl reads them, so no server and no network).
#
# Checks: a newer release installs, the owner's ini survives with the new one
# beside it, files outside the archive are untouched, the next tap reports the
# result; an up-to-date install says so; a damaged download changes nothing.
# MUTANT: drop the checksum comparison in do_install -- the damaged-download
# case installs and the "nothing changed" check fails.
set -u
for t in curl zip unzip sha256sum; do
    command -v $t >/dev/null 2>&1 || { echo "SKIP test_update: no $t"; exit 0; }
done
HERE=$(cd "$(dirname "$0")/.." && pwd)
U="$HERE/scripts/paperds-update.sh"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail() { echo "FAIL test_update: $*"; exit 1; }

mkrel() {   # mkrel VERSION [corrupt]
    rm -rf "$T/pkg" "$T/rel"; mkdir -p "$T/pkg/.adds/paperds" "$T/pkg/.adds/nm" "$T/rel/v$1"
    echo "binary $1" > "$T/pkg/.adds/paperds/paperds"
    echo "$1" > "$T/pkg/.adds/paperds/VERSION"
    echo "nds_color = 0" > "$T/pkg/.adds/paperds/paperds.ini"
    cp "$U" "$T/pkg/.adds/paperds/paperds-update.sh"
    echo "menu $1" > "$T/pkg/.adds/nm/paperds"
    (cd "$T/pkg" && zip -qr "$T/rel/v$1/paperds-$1.zip" .adds)
    (cd "$T/rel/v$1" && sha256sum "paperds-$1.zip" > "paperds-$1.zip.sha256")
    [ "${2:-}" = corrupt ] && echo junk >> "$T/rel/v$1/paperds-$1.zip"
    printf '{\n  "url": "x",\n  "tag_name": "v%s",\n  "name": "paperDS %s"\n}\n' "$1" "$1" > "$T/rel/latest.json"
}
mkdev() {
    rm -rf "$T/dev"; mkdir -p "$T/dev/.adds/paperds/roms"
    echo "0.1.0" > "$T/dev/.adds/paperds/VERSION"
    echo "binary 0.1.0" > "$T/dev/.adds/paperds/paperds"
    echo "nds_color = 3" > "$T/dev/.adds/paperds/paperds.ini"
    echo "save" > "$T/dev/.adds/paperds/game.dsv"
    echo "rom" > "$T/dev/.adds/paperds/roms/game.nds"
}
run() {
    PAPERDS_ONBOARD="$T/dev" PAPERDS_UPDATE_API="file://$T/rel/latest.json" \
    PAPERDS_UPDATE_DL="file://$T/rel" sh "$U"
}
waitdone() {
    i=0; while [ $i -lt 100 ]; do
        [ -f "$T/dev/.adds/paperds/update.pid" ] || { grep -q "DONE\|FAILED" "$T/dev/.adds/paperds/update.log" 2>/dev/null && return; }
        sleep 0.1; i=$((i + 1)); done
    fail "background install did not finish"
}

# newer release installs
mkdev; mkrel 0.2.0
out=$(run); echo "$out" | grep -q "0.2.0 is out" || fail "check: $out"
waitdone
[ "$(cat "$T/dev/.adds/paperds/VERSION")" = 0.2.0 ] || fail "VERSION not updated"
grep -q "binary 0.2.0" "$T/dev/.adds/paperds/paperds" || fail "binary not updated"
grep -q "nds_color = 3" "$T/dev/.adds/paperds/paperds.ini" || fail "owner's ini overwritten"
[ -f "$T/dev/.adds/paperds/paperds.ini.new" ] || fail "no paperds.ini.new"
grep -q "save" "$T/dev/.adds/paperds/game.dsv" || fail "save touched"
grep -q "menu 0.2.0" "$T/dev/.adds/nm/paperds" || fail "menu entry not updated"
[ ! -d "$T/dev/.paperds-update" ] || fail "work dir left behind"
out=$(run); echo "$out" | grep -q "DONE: updated to paperDS 0.2.0" || fail "result not reported: $out"
out=$(run); echo "$out" | grep -q "0.2.0 is up to date" || fail "up to date: $out"

# an older or equal release is not offered
mkdev; mkrel 0.0.9
out=$(run); echo "$out" | grep -q "0.1.0 is up to date" || fail "older offered: $out"

# a damaged download changes nothing
mkdev; mkrel 0.3.0 corrupt
run >/dev/null; waitdone
grep -q "FAILED: the download is damaged" "$T/dev/.adds/paperds/update.log" || fail "damage not caught"
[ "$(cat "$T/dev/.adds/paperds/VERSION")" = 0.1.0 ] || fail "damaged download installed"

# no network
mkdev; rm -f "$T/rel/latest.json"
out=$(run); echo "$out" | grep -q "Couldn't reach GitHub" || fail "offline: $out"

echo "PASS test_update"
