#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# font-cache-check.sh [WINE_DIR]: run in the test VM, as an ordinary user, in the desktop session.
# The list of fonts must be the same with and without the cache of patch 0041,
# with a damaged cache, and right after a font is added, replaced or removed.
# Needs WINEPREFIX, a space with samples/start-probe.exe in its C:\ folder.
set -u
[ ! -e /srv/raye ] || { echo "this is the build machine: run it in the test VM"; exit 2; }
: "${WINEPREFIX:?a space with start-probe.exe in C:}"
export WINEPREFIX
wine=${1:-/opt/raye-wine}/bin
tmp=$(mktemp -d); fonts=~/.local/share/fonts; mine=$fonts/raye-font-check.ttf
export XDG_CACHE_HOME=$tmp/cache; mkdir -p "$XDG_CACHE_HOME" "$fonts"
bad=0
trap '"$wine/wineserver" -k; rm -f "$mine"; rm -r "$tmp"; fc-cache' EXIT
list() { WINEDEBUG=+font "$wine/wine" 'C:\start-probe.exe' 2>&1 >/dev/null |
    grep -aE 'dump_gdi_font_list|dump_gdi_font_subst|fsCsb' | sed 's/^[0-9a-f:]*//'; }
check() { if "${@:2}"; then echo "ok    $1"; else echo "WRONG $1"; bad=1; fi; }
new_font() { python3 -I - "$(fc-match -f '%{file}' 'DejaVu Sans')" "$mine" "$1" <<'P'
import sys
data = open(sys.argv[1], "rb").read()
for code in ("utf-16-be", "ascii"):
    data = data.replace("DejaVu".encode(code), sys.argv[3].encode(code))
open(sys.argv[2], "wb").write(data)
P
    fc-cache; }
"$wine/wineserver" -k; "$wine/wineserver" -w
"$wine/wine" 'C:\start-probe.exe' hold >/dev/null 2>&1 &
sleep 5
rm -rf "$XDG_CACHE_HOME/raye-wine"
list > "$tmp/first"
check "fonts are listed" test -s "$tmp/first"
cache=$(ls "$XDG_CACHE_HOME"/raye-wine/fonts-* 2>/dev/null)
check "a cache is written" test -n "$cache"
[ -n "$cache" ] || exit 1
was=$(stat -c '%i %y' "$cache"); list > "$tmp/again"
check "same list from the cache" cmp -s "$tmp/first" "$tmp/again"
check "not written again when nothing changed" test "$was" = "$(stat -c '%i %y' "$cache")"
cp "$cache" "$tmp/good"
for how in short empty noise text; do
    case $how in
        short) head -c 5000 "$tmp/good" > "$tmp/bad" ;;
        empty) : > "$tmp/bad" ;;
        noise) python3 -Ic 'import random, sys
random.seed(5); b = bytearray(open(sys.argv[1], "rb").read())
for _ in range(4000): b[random.randrange(20, len(b))] = random.randrange(256)
open(sys.argv[2], "wb").write(b)' "$tmp/good" "$tmp/bad" ;;
        text) echo hello > "$tmp/bad" ;;
    esac
    cp "$tmp/bad" "$cache.new" && mv "$cache.new" "$cache"
    list > "$tmp/again"
    check "same list after a damaged cache ($how)" cmp -s "$tmp/first" "$tmp/again"
done
new_font DejaXa; list > "$tmp/again"; check "an added font is seen" grep -q DejaXa "$tmp/again"
new_font DejaXb; list > "$tmp/again"; check "a replaced font is seen" grep -q DejaXb "$tmp/again"
check "its old names are gone" test "$(grep -c DejaXa "$tmp/again")" = 0
rm -f "$mine"; fc-cache; list > "$tmp/again"
check "a removed font is gone" cmp -s "$tmp/first" "$tmp/again"
exit $bad
