#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# buildid.sh FILE ID - write ID to FILE unless FILE already holds it, so that
# FILE's timestamp changes only when the build ID does (Makefile dependency).
file=$1
id=$2
mkdir -p "$(dirname "$file")"
if [ -f "$file" ] && [ "$(cat "$file")" = "$id" ]; then
    exit 0
fi
printf '%s\n' "$id" > "$file"
