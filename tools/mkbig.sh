#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Writes TESTS\MKBIG.BAT (to stdout): run from the TESTS folder, it creates
# BIG\ with 1,000 copies of METRO.VGM, for browsing a large folder while
# music plays (acceptance criterion AC2). DOS batch files have no counting
# loop in FreeDOS, so every copy is a line of its own.
echo '@ECHO OFF'
echo 'REM Creates BIG\ with 1000 copies of METRO.VGM (4-32 MB of disk space, by cluster size). Run in TESTS.'
echo 'IF NOT EXIST METRO.VGM GOTO NOFILE'
echo 'IF NOT EXIST BIG\NUL MD BIG'
echo 'ECHO Copying 1000 files to BIG ...'
i=1
while [ $i -le 1000 ]; do
    printf 'COPY METRO.VGM BIG\\T%04d.VGM >NUL\n' $i
    i=$((i + 1))
done
echo 'ECHO Done.'
echo 'GOTO END'
echo ':NOFILE'
echo 'ECHO Run MKBIG in the TESTS folder.'
echo ':END'
