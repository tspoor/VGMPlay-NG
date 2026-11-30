#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Text for SOURCE.TXT in the dist zip: where the source of this build is.
# Usage: tools/sourceinfo.sh <source url or empty> <build id>
set -eu
URL=$1
ID=$2
COMMIT=$(git rev-parse HEAD 2>/dev/null || echo unknown)
if [ -z "$URL" ]; then
    echo "sourceinfo: warning - SOURCE_URL is not set; SOURCE.TXT has no download address" >&2
    URL="(not set: this is a development build)"
fi
cat <<TXT
VGMPlay-NG - source code
========================

VGMPlay-NG is free software, licensed under the GNU General Public License,
version 3 or (at your option) any later version. See LICENSE.TXT.

The complete corresponding source code of this build is available at:

  $URL

Build:  $ID
Commit: $COMMIT

If you received this program and cannot obtain the source there, ask the
person or site you got it from; the GPL requires them to provide it.
TXT
