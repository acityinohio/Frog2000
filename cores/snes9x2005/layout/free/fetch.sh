#!/bin/bash
# SPDX-License-Identifier: MIT
# fetch.sh: the free Super NES programs of roms.tsv (28 downloads, 17 MB, each checked against its sha256) and the ones that
# our own generators make (scenes.tsv, lines "=") into $FREE.  What is there is not fetched again.  None of it goes into the
# repository; roms.tsv says what may be passed on.
. "$(dirname "$0")/env.sh"; set -eu; mkdir -p "$FREE/gen"; bad=0
sum() { sha256sum "$1" 2> /dev/null | cut -c1-64; }
while IFS=$'\t' read -r f s _ u _; do
	case $f in \#*|'') continue ;; esac
	[ "$(sum "$FREE/$f")" = "$s" ] && continue
	curl -fsSL --retry 3 -o "$FREE/part" "$u" || { echo "fetch.sh: cannot get $u" >&2; bad=1; continue; }
	[ "$(sum "$FREE/part")" = "$s" ] || { echo "fetch.sh: $f is not the file we know ($u)" >&2; bad=1; continue; }
	mv "$FREE/part" "$FREE/$f"; echo "$f"
done < "$FD/roms.tsv"
while IFS=$'\t' read -r k f c; do
	[ "$k" = = ] || continue
	set -- $c; p=$1; shift; a=(); for x in "$@"; do [ "$x" = @ ] && x=$FREE/$f; a+=("$x"); done
	python3 -I "$C/test/$p" "${a[@]}" > /dev/null
done < "$FD/scenes.tsv"
[ $bad = 0 ] && echo "fetch.sh: $(ls "$FREE"/*.s?c | wc -l) programs and $(ls "$FREE"/gen | wc -l) of our own in $FREE"
exit $bad
