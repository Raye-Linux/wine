#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# known-files-check.sh [WINE_DIR [OLD_WINE_DIR]]: run in the test VM, as an ordinary user.
# A 64-bit program must wake a space without filling the 32-bit list of known
# files (patch 0042), and the list a 32-bit program finds must be complete,
# also when many start at once or the one that fills it is killed.
# With OLD_WINE_DIR, a layer without the patch, both lists must be the same.
# Needs WINEPREFIX, a space with samples/known-list.exe and known-list32.exe in C:\.
set -u
[ ! -e /srv/raye ] || { echo "this is the build machine: run it in the test VM"; exit 2; }
: "${WINEPREFIX:?a space with known-list.exe and known-list32.exe in C:}"
export WINEPREFIX WINEDEBUG=-all
wine=${1:-/opt/raye-wine}/bin; old=${2:-}
tmp=$(mktemp -d); bad=0
trap '"$wine/wineserver" -k; rm -r "$tmp"' EXIT
check() { if "${@:2}"; then echo "ok    $1"; else echo "WRONG $1"; bad=1; fi; }
asleep() { "$wine/wineserver" -k; "$wine/wineserver" -w; }
list() { "$wine/wine" "C:\\known-list$1.exe" ${2:-} 2>/dev/null | tr -d '\r'; }
sections() { grep -c ' Section' "$1"; }
asleep
list '' > "$tmp/64"; list '' 32 > "$tmp/before"
check "the 64-bit list is there" test "$(sections "$tmp/64")" -gt 20
check "every 64-bit entry can be mapped" test "$(grep -c 'cannot' "$tmp/64")" = 0
check "a 64-bit program does not fill the 32-bit list" test "$(sections "$tmp/before")" = 0
list 32 32 > "$tmp/32"; list '' 32 > "$tmp/after"
check "a 32-bit program finds a full list" test "$(sections "$tmp/32")" -gt 20
check "every 32-bit entry can be mapped" test "$(grep -c 'cannot' "$tmp/32")" = 0
check "the marker of a complete list is there" grep -q '^KnownDllPath SymbolicLink' "$tmp/32"
check "64-bit programs see the same list afterwards" cmp -s "$tmp/32" "$tmp/after"
asleep; list 32 32 > "$tmp/first"
check "same list when the first program is 32-bit" cmp -s "$tmp/32" "$tmp/first"
for round in 1 2 3; do
    asleep; list '' >/dev/null
    for i in $(seq 12); do list 32 32 > "$tmp/p$i" & done; wait
    same=0; for i in $(seq 12); do cmp -s "$tmp/32" "$tmp/p$i" && same=$((same + 1)); done
    check "12 at once, round $round: all see the full list" test $same = 12
done
# Kill the first 32-bit program while it fills the list: look for the moment first, then stay around it.
missed=0 middle=0 at=20
for try in $(seq 80); do
    asleep; list '' >/dev/null
    "$wine/wine" 'C:\known-list32.exe' 32 >/dev/null 2>&1 & sleep "$(printf 0.%03d "$at")"
    pkill -KILL -P $$ -f known-list32; wait 2>/dev/null
    list '' 32 > "$tmp/then"
    if grep -q KnownDllPath "$tmp/then"; then at=$((at - 1)); elif [ "$(sections "$tmp/then")" = 0 ]; then at=$((at + 3)); else middle=$((middle + 1)); fi
    list 32 32 > "$tmp/k"
    cmp -s "$tmp/32" "$tmp/k" || missed=$((missed + 1))
done 2>/dev/null
check "the first 32-bit program was killed while it filled the list ($middle of 80 times)" test $middle -gt 0
check "the next one finds a full list every time" test $missed = 0
if [ -n "$old" ]; then
    asleep; "$old/bin/wine" 'C:\known-list32.exe' 32 2>/dev/null | tr -d '\r' > "$tmp/old"
    "$old/bin/wineserver" -k; "$old/bin/wineserver" -w
    check "same 32-bit list as without the patch" cmp -s "$tmp/old" "$tmp/32"
    diff "$tmp/old" "$tmp/32" | head
fi
echo "$(sections "$tmp/64") known 64-bit files, $(sections "$tmp/32") known 32-bit files"
exit $bad
