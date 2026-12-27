#!/bin/sh
# ternreuse.sh C4RDUMP IMAGE -- how often IMAGE refers to each global of
# src/tests/c4lc_ternreuse.c, as c4rdump's patch listing shows it (as
# m4-volatile.sh counts): every IMM of a global's address carries a DATA
# patch. One line, "NAME N" for each.
d=$("$1" -sp "$2") || exit 1
count() {
	off=$(printf '%s\n' "$d" | sed -n "s/.*symbol [0-9]* '$1': .* value [0-9]* (\(0x[0-9a-f]*\)).*/\1/p")
	[ -n "$off" ] || { echo "ternreuse: no symbol $1" >&2; exit 1; }
	printf '%s\n' "$d" | grep -c "patch type DATA .* value $off\$"
	true
}
out=
for g in gp1 sp2 sp3 gp4 arr5 i5 s6 bp7 uc8 gp9 gp10 gp11 vf12 vp13 pv14 gp15 n16 gp17 gp18 l19 l20; do
	out="$out $g $(count $g)" || exit 1
done
echo $out
