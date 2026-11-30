#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Print build provenance for BUILDINF.TXT in the distribution.
# Usage: tools/buildinfo.sh <dos-cc> <build-id> <cflags>
set -eu
CC=$1
ID=$2
FLAGS=$3
ROOT=$(cd "$(dirname "$0")/.." && pwd)
LD=$(echo "$CC" | sed 's/gcc$/ld/')

echo "VGMPlay-NG build information"
echo "build id     : $ID"
echo "source date  : ${SOURCE_DATE_EPOCH:-unknown}"
echo "compiler     : $("$CC" --version | head -1)"
echo "linker       : $("$LD" --version | head -1)"
echo "cflags       : $FLAGS"
echo "dependencies :"
grep -v '^#' "$ROOT/deps.lock" | awk 'NF { printf "  %-30s sha256 %s\n", $1, $2 }'
