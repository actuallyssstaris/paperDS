#!/bin/sh
# paperDS updater, run from NickelMenu ("paperDS update").
#
# NickelMenu's cmd_output gives a command about ten seconds and shows what it
# printed, so this is split in two:
#   no argument     check GitHub for a newer release and print the result.
#                   If there is one, start `install` in the background and
#                   return at once; tapping the item again shows progress.
#   install TAG     download, verify against the release's .sha256, unpack and
#                   copy over .adds/paperds. Writes its progress to update.log.
#
# Uses whatever the firmware has: curl or wget for HTTPS, busybox unzip and
# sha256sum. Nothing is added to paperDS itself. The owner's paperds.ini is
# never overwritten (the new one lands beside it as paperds.ini.new), and saves,
# ROMs and BIOS files are not in the archive, so they are never touched.
#
# Paths and URLs can be overridden from the environment so tests/test_update.sh
# can run this on the host against a local server.

ONBOARD=${PAPERDS_ONBOARD:-/mnt/onboard}
BASE="$ONBOARD/.adds/paperds"
REPO=${PAPERDS_REPO:-actuallyssstaris/paperDS}
API=${PAPERDS_UPDATE_API:-https://api.github.com/repos/$REPO/releases/latest}
DL=${PAPERDS_UPDATE_DL:-https://github.com/$REPO/releases/download}
LOG="$BASE/update.log"
PIDF="$BASE/update.pid"
WORK="$ONBOARD/.paperds-update"

installed() { tr -d ' \r\n' < "$BASE/VERSION" 2>/dev/null || echo 0.0.0; }

# fetch URL OUT (OUT "-" = stdout); seconds of timeout in $3
fetch() {
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL --max-time "${3:-600}" -o "$2" "$1"
    elif command -v wget >/dev/null 2>&1; then
        wget -q -T "${3:-600}" -O "$2" "$1"
    else
        return 127
    fi
}

# newer A B: true when version A is above B (numeric X.Y.Z)
newer() {
    awk -v a="$1" -v b="$2" 'BEGIN {
        n = split(a, x, "."); m = split(b, y, ".");
        for (i = 1; i <= 3; i++) { if (x[i] + 0 > y[i] + 0) exit 0; if (x[i] + 0 < y[i] + 0) exit 1 }
        exit 1 }'
}

running() { [ -f "$PIDF" ] && kill -0 "$(cat "$PIDF" 2>/dev/null)" 2>/dev/null; }

say() { echo "$*" >> "$LOG"; }

do_install() {
    tag=$1; v=${tag#v}
    echo $$ > "$PIDF"
    : > "$LOG"
    say "Downloading paperDS $v..."
    rm -rf "$WORK"; mkdir -p "$WORK" || { say "FAILED: cannot write to $ONBOARD"; rm -f "$PIDF"; exit 1; }
    zip="$WORK/paperds-$v.zip"
    if ! fetch "$DL/$tag/paperds-$v.zip" "$zip" 900 ||
       ! fetch "$DL/$tag/paperds-$v.zip.sha256" "$zip.sha256" 60; then
        say "FAILED: download did not finish. Check wifi and try again."
        rm -rf "$WORK"; rm -f "$PIDF"; exit 1
    fi
    # LIVE CHECK: a cut-off download unpacks into a half-updated install
    want=$(cut -d' ' -f1 < "$zip.sha256")
    got=$(sha256sum "$zip" | cut -d' ' -f1)
    if [ -z "$want" ] || [ "$want" != "$got" ]; then
        say "FAILED: the download is damaged (checksum mismatch). Nothing was changed."
        rm -rf "$WORK"; rm -f "$PIDF"; exit 1
    fi
    say "Installing..."
    if ! unzip -o -q "$zip" -d "$WORK/x" || [ ! -f "$WORK/x/.adds/paperds/paperds" ]; then
        say "FAILED: could not unpack the update. Nothing was changed."
        rm -rf "$WORK"; rm -f "$PIDF"; exit 1
    fi
    # copy, each file through a temp name so a file in use is replaced
    # rather than written into; the owner's ini is kept
    (cd "$WORK/x/.adds" && find . -type f) | while read -r f; do
        src="$WORK/x/.adds/$f"; dst="$ONBOARD/.adds/$f"
        case "$f" in ./paperds/paperds.ini)
            [ -f "$dst" ] && dst="$dst.new" ;;
        esac
        mkdir -p "$(dirname "$dst")"
        cp "$src" "$dst.tmp" && mv -f "$dst.tmp" "$dst" || say "warning: could not update $f"
    done
    chmod +x "$BASE/paperds" "$BASE/paperds.sh" "$BASE/paperds-update.sh" 2>/dev/null
    rm -rf "$WORK"
    say "DONE: updated to paperDS $(installed). Restart the Kobo if the menu entries look old."
    rm -f "$PIDF"
}

if [ "$1" = install ]; then
    do_install "$2"
    exit 0
fi

cur=$(installed)
if running; then
    echo "paperDS $cur: update in progress."
    tail -n 1 "$LOG" 2>/dev/null
    exit 0
fi
# the last run's result, once: shown and then cleared
if [ -s "$LOG" ]; then
    last=$(tail -n 1 "$LOG"); : > "$LOG"
    case "$last" in DONE*|FAILED*) echo "$last"; exit 0 ;; esac
fi

json=$(fetch "$API" - 8 2>/dev/null); rc=$?
if [ $rc = 127 ]; then
    echo "Can't update: this firmware has no curl or wget."; exit 0
fi
tag=$(printf '%s\n' "$json" | sed -n 's/.*"tag_name"[ ]*:[ ]*"\([^"]*\)".*/\1/p' | head -n 1)
if [ $rc != 0 ] || [ -z "$tag" ]; then
    echo "Couldn't reach GitHub. Connect to wifi and try again."; exit 0
fi
latest=${tag#v}
if ! newer "$latest" "$cur"; then
    echo "paperDS $cur is up to date."; exit 0
fi
command -v unzip >/dev/null 2>&1 || { echo "paperDS $latest is out, but this firmware has no unzip. Install it by hand."; exit 0; }
: > "$LOG"
sh "$0" install "$tag" </dev/null >/dev/null 2>&1 &
echo "paperDS $latest is out (you have $cur)."
echo "Downloading in the background. Keep wifi on and tap 'paperDS update' again to see progress."
