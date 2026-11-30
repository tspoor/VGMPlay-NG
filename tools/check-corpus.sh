#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Check the generated corpus against its independent references.
#
# Usage: tools/check-corpus.sh <vgmdump> <corpus dir>
#
#  - every X.ref must equal "vgmdump X.vgm" (and X.vgz, if present);
#  - every X.r2 must equal "vgmdump -2 X.vgm" (OPL2 hardware);
#  - every line "<file> <outcome>" in EXPECT.TXT must match vgmdump's result.
set -eu

DUMP=$1
DIR=$2
fail=0
n=0

for ref in "$DIR"/*.ref; do
    base=${ref%.ref}
    for f in "$base.vgm" "$base.vgz"; do
        [ -f "$f" ] || continue
        n=$((n + 1))
        if ! "$DUMP" "$f" | cmp -s - "$ref"; then
            echo "check-corpus: MISMATCH $f vs $ref"
            "$DUMP" "$f" | diff "$ref" - | head -5
            fail=1
        fi
        if [ -f "$base.r2" ]; then
            n=$((n + 1))
            if ! "$DUMP" -2 "$f" | cmp -s - "$base.r2"; then
                echo "check-corpus: MISMATCH (OPL2) $f vs $base.r2"
                fail=1
            fi
        fi
    done
done

while read -r file outcome; do
    [ -n "$file" ] || continue
    n=$((n + 1))
    set +e
    out=$("$DUMP" "$DIR/$file" 2>&1)
    rc=$?
    set -e
    case $rc in
        0) got=ended ;;
        1) got=failed ;;
        3) got=load-error ;;
        4) got=header-error ;;
        *) got="exit$rc" ;;
    esac
    if [ "$got" != "$outcome" ]; then
        echo "check-corpus: $file expected $outcome, got $got"
        echo "$out" | tail -2
        fail=1
    fi
done < "$DIR/EXPECT.TXT"

if [ $fail -ne 0 ]; then
    echo "check-corpus: FAILED"
    exit 1
fi
echo "check-corpus: OK ($n checks)"
