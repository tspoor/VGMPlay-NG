#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Run a DOS command headless in DOSBox-X and capture its output.
#
# Usage: tools/dosbox-run.sh <profile> <dir> "<dos command line>"
#   profile: opl3 | opl2 | opl3-lfn | none
#   dir:     host directory mounted as C: (output files land there)
#
# The DOS command should redirect its own output, e.g. "VGMPROBE > PROBE.TXT".
# This is an emulator run: results are recorded as such in docs/VERIFICATION.md.
set -eu

PROFILE=$1
DIR=$(cd "$2" && pwd)
CMD=$3

OPLMODE=opl3; LFN=false; VER=5.0; SB=sb16
case "$PROFILE" in
    opl3)     ;;
    opl2)     OPLMODE=opl2; SB=sb1 ;;
    opl3-lfn) LFN=true; VER=7.1 ;;
    none)     OPLMODE=none; SB=none ;;
    *) echo "unknown profile $PROFILE" >&2; exit 2 ;;
esac

CONF=$(mktemp --suffix=.conf)
trap 'rm -f "$CONF"' EXIT
cat > "$CONF" <<EOF
[sdl]
output=surface
[dosbox]
machine=svga_s3
memsize=32
[cpu]
cputype=486
core=normal
cycles=fixed 60000
[sblaster]
sbtype=$SB
sbbase=220
oplmode=$OPLMODE
oplemu=nuked
[dos]
ver=$VER
lfn=$LFN
[autoexec]
mount c "$DIR"
c:
$CMD
exit
EOF

SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout -k 5 ${DOSBOX_TIMEOUT:-60} \
    dosbox-x -conf "$CONF" -nopromptfolder -fastlaunch >/dev/null 2>&1 || true
