#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Download the pinned dependencies listed in deps.lock and verify their SHA-256.
# Usage: tools/fetch-deps.sh [name ...]   (no names = all entries)
# Files that are already present and verified are not downloaded again.
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
DL="$ROOT/third_party/dl"
mkdir -p "$DL"

want() {
    [ $# -eq 0 ] && return 0
    n=$1; shift
    for w in "$@"; do [ "$w" = "$n" ] && return 0; done
    return 1
}

grep -v '^#' "$ROOT/deps.lock" | while read -r name sha url; do
    [ -n "$name" ] || continue
    want "$name" "$@" || continue
    f="$DL/$name"
    if [ -f "$f" ] && echo "$sha  $f" | sha256sum -c --status; then
        echo "ok      $name"
        continue
    fi
    echo "fetch   $name"
    curl -fsSL --retry 3 -o "$f.part" "$url"
    if ! echo "$sha  $f.part" | sha256sum -c --status; then
        echo "error: SHA-256 mismatch for $name" >&2
        rm -f "$f.part"
        exit 1
    fi
    mv "$f.part" "$f"
    echo "ok      $name"
done
