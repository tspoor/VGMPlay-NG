# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# Reproducible build environment for VGMPlay-NG.
#
#   docker build -t vgmpng-build docker/
#   docker run --rm -v "$PWD":/src -w /src vgmpng-build make all test dist
#
# Toolchain: build-djgpp v3.4 (DJGPP 2.05, GCC 12.2.0, binutils 2.30), hash-pinned.
# The host compiler is used only for unit tests and does not affect DOS binaries.
FROM ubuntu:24.04

ARG DJGPP_URL=https://github.com/andrewwutw/build-djgpp/releases/download/v3.4/djgpp-linux64-gcc1220.tar.bz2
ARG DJGPP_SHA256=8464f17017d6ab1b2bb2df4ed82357b5bf692e6e2b7fee37e315638f3d505f00

RUN apt-get update \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      ca-certificates curl bzip2 make gcc libc6-dev gawk zip unzip git \
 && rm -rf /var/lib/apt/lists/*

RUN curl -fsSL --retry 3 -o /tmp/djgpp.tar.bz2 "$DJGPP_URL" \
 && echo "$DJGPP_SHA256  /tmp/djgpp.tar.bz2" | sha256sum -c - \
 && tar -xjf /tmp/djgpp.tar.bz2 -C /usr/local \
 && rm /tmp/djgpp.tar.bz2 \
 && /usr/local/djgpp/bin/i586-pc-msdosdjgpp-gcc --version | head -1

# The mounted source tree belongs to the host user.
RUN git config --global --add safe.directory /src

ENV DJGPP_PREFIX=/usr/local/djgpp
WORKDIR /src
