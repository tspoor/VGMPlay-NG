#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Text for SOURCE.TXT in the dist zip: where the source of this build is.
# Usage: tools/sourceinfo.sh <source url or empty> <build id>
set -eu
URL=$1
ID=$2
COMMIT=$(git rev-parse HEAD 2>/dev/null || echo unknown)
LOCK=$(dirname "$0")/../deps.lock

if [ -z "$URL" ]; then
    echo "sourceinfo: warning - SOURCE_URL is not set; SOURCE.TXT has no download address" >&2
    URL="(not set: this is a development build)"
    AT="(not set)"
else
    # GitHub and GitLab both serve a commit's tree at <repo>/tree/<commit>.
    AT="${URL%/}/tree/$COMMIT"
fi

# "name sha256 url" lines from deps.lock
lock() {
    awk -v n="$1" '$1 == n { print "  " $3; print "  SHA-256 " $2 }' "$LOCK"
}

cat <<TXT
VGMPlay-NG - source code
========================

VGMPlay-NG is free software, licensed under the GNU General Public License,
version 3 or (at your option) any later version. See LICENSE.TXT.

The complete corresponding source code of this build is available at:

  $URL

Build:  $ID
Commit: $COMMIT

The source at exactly this commit:

  $AT

It includes everything needed to rebuild these programs: the Makefile,
the build scripts (tools/, docker/) and deps.lock, which pins the
toolchain and libraries by SHA-256. docs/BUILD.md explains the build.

Third-party source used, unmodified:

zlib 1.3.1 (statically linked; zlib licence, see THIRDPTY.TXT):
$(lock zlib-1.3.1.tar.gz)

CWSDPMI r7 (shipped as a separate program; source of the binaries):
  http://www.delorie.com/pub/djgpp/current/v2misc/csdpmi7s.zip

Build toolchain (binary package): build-djgpp v3.4, GCC 12.2.0, DJGPP 2.05:
$(lock djgpp-linux64-gcc1220.tar.bz2)
DJGPP 2.05 C library source (statically linked runtime):
  http://www.delorie.com/pub/djgpp/current/v2/djlsr205.zip

If you received this program and cannot obtain the source there, ask the
person or site you got it from; the GPL requires them to provide it.
TXT
