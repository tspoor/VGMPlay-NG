# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Toshio Spoor
# VGMPlay-NG build
#
#   make              DOS build (build/dos/VGMPNG.EXE, VGMPROBE.EXE) + post-486 opcode check
#   make test         host unit tests + generated-corpus reference check (native cc)
#   make dist         binary distribution zip in dist/
#   make deps         fetch and verify pinned dependencies (deps.lock)
#   make clean
#
# Toolchain: DJGPP cross-GCC 12.2.0 (build-djgpp v3.4). Override DJGPP_PREFIX if it
# is not installed in /usr/local/djgpp. See docs/BUILD.md.

DJGPP_PREFIX ?= /usr/local/djgpp
DOS_CROSS    ?= $(DJGPP_PREFIX)/bin/i586-pc-msdosdjgpp-
DOS_CC       := $(DOS_CROSS)gcc
DOS_OBJDUMP  := $(DOS_CROSS)objdump
DOS_STRIP    := $(DOS_CROSS)strip
HOST_CC      ?= cc

ZLIB_VER     := 1.3.1
ZLIB_TGZ     := third_party/dl/zlib-$(ZLIB_VER).tar.gz
ZLIB_DIR     := build/src/zlib-$(ZLIB_VER)
ZLIB_STAMP   := $(ZLIB_DIR)/.extracted
ZLIB_MODS    := adler32 crc32 inffast inflate inftrees zutil      # inflate side only
CWS_ZIP      := third_party/dl/csdpmi7b.zip
CWS_DIR      := build/src/cwsdpmi

# Where the source of a release can be obtained (GPL-3.0 section 6). Written to
# SOURCE.TXT in the dist zip; set it when building a release, e.g.
#   make dist SOURCE_URL=https://github.com/<owner>/vgmplayng
SOURCE_URL   ?=

# Build identity. SOURCE_DATE_EPOCH (from git when available) keeps dist zips reproducible.
BUILD_ID     := $(shell git describe --always --dirty --tags 2>/dev/null || echo nogit)
SOURCE_DATE_EPOCH ?= $(shell git log -1 --format=%ct 2>/dev/null || echo 1795996800)
export SOURCE_DATE_EPOCH
# The build ID is compiled into the programs, so objects must be rebuilt when
# it changes (for example after a commit): tools/buildid.sh rewrites this
# file only then, and every DOS object depends on it.
BUILD_ID_FILE := build/buildid.txt
BUILD_ID_SYNC := $(shell tools/buildid.sh $(BUILD_ID_FILE) "$(BUILD_ID)")

WARN         := -Wall -Wextra -Wno-unused-parameter
COMMON       := -std=gnu99 -O2 -fno-strict-aliasing -Isrc -I$(ZLIB_DIR) \
                -DVGM_BUILD_ID=\"$(BUILD_ID)\"
DOS_CFLAGS   := $(COMMON) $(WARN) -march=i486 -mtune=i486
# Code that runs inside the timer ISR must never touch x87/SSE state.
ISR_CFLAGS   := -mgeneral-regs-only
HOST_CFLAGS  := $(COMMON) $(WARN) -g -fsanitize=address,undefined -fno-omit-frame-pointer
ZLIB_CFLAGS  := -O2 -I$(ZLIB_DIR)

# Sources
CORE_SRC     := src/core/timebase.c src/core/gzcheck.c src/core/vgmhdr.c src/core/gd3.c \
                src/core/vgmexec.c src/core/vgmload.c src/core/vgmdump.c src/core/chipmap.c \
                src/core/oplvol.c src/core/oplmeter.c src/lib/path.c src/lib/dirlist.c \
                src/lib/playlist.c
SYS_SRC      := src/sys/pit.c src/sys/cpu.c src/sys/lfn.c src/sys/z486.c src/sys/timer.c \
                src/dev/opl_detect.c src/dev/opl.c
ISR_SRC      := src/app/player.c src/core/vgmexec.c src/core/chipmap.c src/core/oplvol.c src/core/timebase.c src/sys/pit.c src/sys/timer.c src/dev/opl.c
TEST_SRC     := tests/host/test_main.c tests/host/test_timebase.c tests/host/test_gzcheck.c \
                tests/host/test_vgm.c tests/host/test_load.c \
                tests/host/test_oplvol.c tests/host/test_lib.c \
                tests/host/test_playlist.c tests/host/test_opl.c tests/host/test_oplmeter.c

ZLIB_DOS_OBJ := $(patsubst %,build/dos/zlib/%.o,$(ZLIB_MODS))
ZLIB_HOST_OBJ:= $(patsubst %,build/host/zlib/%.o,$(ZLIB_MODS))
LIB_DOS_OBJ  := $(patsubst %.c,build/dos/%.o,$(CORE_SRC) $(SYS_SRC)) $(ZLIB_DOS_OBJ)
LIB_HOST_OBJ := $(patsubst %.c,build/host/%.o,$(CORE_SRC)) $(ZLIB_HOST_OBJ)
TEST_OBJ     := $(patsubst %.c,build/host/%.o,$(TEST_SRC))
APP_OBJ      := $(patsubst %.c,build/dos/%.o,src/app/vgmpng.c src/app/options.c src/app/player.c \
                src/app/cli.c src/ui/screen.c src/ui/ui.c)
DOS_OBJ      := $(LIB_DOS_OBJ) build/dos/src/app/vgmprobe.o $(APP_OBJ)
HOST_OBJ     := $(LIB_HOST_OBJ) $(TEST_OBJ) \
                build/host/tests/tools/vgmgen.o build/host/tests/tools/vgmdump.o

PROBE        := build/dos/VGMPROBE.EXE
PLAYER       := build/dos/VGMPNG.EXE
PROBE_DIST   := build/dos/dist/VGMPROBE.EXE
PLAYER_DIST  := build/dos/dist/VGMPNG.EXE
HOST_TEST    := build/host/run_tests
HOST_GEN     := build/host/vgmgen
HOST_DUMP    := build/host/vgmdump
CORPUS       := build/corpus
CORPUS_STAMP := $(CORPUS)/.generated

.PHONY: all dos test corpus check486 check486-selftest dist deps clean distclean
.SUFFIXES:

all: dos check486

dos: $(PROBE) $(PLAYER)

deps:
	tools/fetch-deps.sh zlib-$(ZLIB_VER).tar.gz csdpmi7b.zip

$(ZLIB_TGZ) $(CWS_ZIP):
	tools/fetch-deps.sh $(notdir $@)

$(ZLIB_STAMP): $(ZLIB_TGZ)
	rm -rf $(ZLIB_DIR)
	mkdir -p build/src
	tar -xzf $(ZLIB_TGZ) -C build/src
	touch $@

# --- DOS ---------------------------------------------------------------------
# Every DOS object is compiled to assembly first and then assembled from it.
# tools/check486.sh (gate A) scans exactly the .s files that produce the objects.
DOS_ASM      := $(DOS_OBJ:.o=.s)

build/dos/%.s: %.c $(ZLIB_STAMP) $(BUILD_ID_FILE)
	@mkdir -p $(dir $@)
	$(DOS_CC) $(DOS_CFLAGS) $(if $(filter $<,$(ISR_SRC)),$(ISR_CFLAGS)) -MMD -MP -MT $@ -S $< -o $@

build/dos/zlib/%.s: $(ZLIB_STAMP)
	@mkdir -p $(dir $@)
	$(DOS_CC) $(ZLIB_CFLAGS) -march=i486 -mtune=i486 -S $(ZLIB_DIR)/$*.c -o $@

build/dos/%.o: build/dos/%.s
	$(DOS_CC) -c $< -o $@

$(PROBE): $(LIB_DOS_OBJ) build/dos/src/app/vgmprobe.o
	$(DOS_CC) -Wl,-Map,$(@:.EXE=.MAP) -o $@ $^

$(PLAYER): $(LIB_DOS_OBJ) $(APP_OBJ)
	$(DOS_CC) -Wl,-Map,$(@:.EXE=.MAP) -o $@ $^

build/dos/dist/%.EXE: build/dos/%.EXE
	@mkdir -p $(dir $@)
	$(DOS_STRIP) -o $@ $<

check486: $(PROBE) $(PLAYER) check486-selftest
	tools/check486.sh $(DOS_OBJDUMP) $(PROBE) tools/check486.allow $(DOS_ASM)
	tools/check486.sh $(DOS_OBJDUMP) $(PLAYER) tools/check486.allow

# The checker must reject a program with known post-486 instructions, in both gates.
check486-selftest:
	@mkdir -p build/check486
	$(DOS_CC) -O2 -march=i486 -S tests/check486/bad.c -o build/check486/bad.s
	$(DOS_CC) -c build/check486/bad.s -o build/check486/bad.o
	$(DOS_CC) build/check486/bad.o -o build/check486/BAD.EXE
	@if tools/check486.sh $(DOS_OBJDUMP) build/check486/BAD.EXE tools/check486.allow build/check486/bad.s > build/check486/both.log 2>&1; then \
	    echo "check486-selftest: FAIL - checker accepted bad.c"; cat build/check486/both.log; exit 1; fi
	@if tools/check486.sh $(DOS_OBJDUMP) $(PROBE) tools/check486.allow build/check486/bad.s > build/check486/a.log 2>&1; then \
	    echo "check486-selftest: FAIL - gate A accepted bad.s"; cat build/check486/a.log; exit 1; fi
	@if tools/check486.sh $(DOS_OBJDUMP) build/check486/BAD.EXE tools/check486.allow > build/check486/b.log 2>&1; then \
	    echo "check486-selftest: FAIL - gate B accepted BAD.EXE"; cat build/check486/b.log; exit 1; fi
	@for m in cmov rdtsc nopl emms; do \
	    grep -q "$$m" build/check486/a.log || { echo "check486-selftest: gate A missed $$m"; exit 1; }; \
	    grep -q "$$m" build/check486/b.log || { echo "check486-selftest: gate B missed $$m"; exit 1; }; \
	done
	@echo "check486-selftest: OK - both gates reject cmov, rdtsc, nopl, emms"

# --- Host tests ----------------------------------------------------------------
build/host/%.o: %.c $(ZLIB_STAMP)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -MMD -MP -c $< -o $@

build/host/zlib/%.o: $(ZLIB_STAMP)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(ZLIB_CFLAGS) -c $(ZLIB_DIR)/$*.c -o $@

# src/dev/opl.c on the host: port I/O goes to the simulated OPL in
# tests/host/test_opl.c (tests/host/stub/sys/io.h replaces src/sys/io.h).
build/host/opl_sim/opl.o: src/dev/opl.c $(ZLIB_STAMP)
	@mkdir -p $(dir $@)
	$(HOST_CC) -Itests/host/stub $(HOST_CFLAGS) -MMD -MP -c $< -o $@

$(HOST_TEST): $(LIB_HOST_OBJ) $(TEST_OBJ) build/host/opl_sim/opl.o
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $^

$(HOST_GEN): build/host/tests/tools/vgmgen.o
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $^

$(HOST_DUMP): $(LIB_HOST_OBJ) build/host/tests/tools/vgmdump.o
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $^

# Synthetic corpus with independent reference streams (tests/tools/vgmgen.c).
# The generator overwrites every file it owns on each run.
$(CORPUS_STAMP): $(HOST_GEN)
	mkdir -p $(CORPUS)
	$(HOST_GEN) $(CORPUS)
	for f in opl2loop opl3 dual2 long; do gzip -n -9 -c $(CORPUS)/$$f.vgm > $(CORPUS)/$$f.vgz; done
	rm -f $(CORPUS)/long.vgm
	touch $@

corpus: $(CORPUS_STAMP)

test: $(HOST_TEST) $(HOST_DUMP) $(CORPUS_STAMP)
	$(HOST_TEST)
	tools/check-corpus.sh $(HOST_DUMP) $(CORPUS)

# --- Distribution ------------------------------------------------------------
DIST_NAME    := vgmpng-$(BUILD_ID)
DIST_STAGE   := build/dist/$(DIST_NAME)

$(CWS_DIR)/bin/CWSDPMI.EXE: $(CWS_ZIP)
	rm -rf $(CWS_DIR)
	mkdir -p $(CWS_DIR)
	unzip -q $(CWS_ZIP) -d $(CWS_DIR)
	touch $@

dist: $(PROBE_DIST) $(PLAYER_DIST) check486 $(CWS_DIR)/bin/CWSDPMI.EXE $(CORPUS_STAMP)
	rm -rf $(DIST_STAGE)
	mkdir -p $(DIST_STAGE)/TESTS dist
	cp $(PLAYER_DIST) $(DIST_STAGE)/VGMPNG.EXE
	cp $(PROBE_DIST) $(DIST_STAGE)/VGMPROBE.EXE
	cd $(CORPUS) && for f in *.vgm *.vgz; do cp $$f ../../$(DIST_STAGE)/TESTS/$$(echo $$f | tr a-z A-Z); done
	cd $(CORPUS) && for f in *.ref *.r2 EXPECT.TXT; do sed 's/$$/\r/' $$f > ../../$(DIST_STAGE)/TESTS/$$(echo $$f | tr a-z A-Z); done
	cp $(CWS_DIR)/bin/CWSDPMI.EXE $(DIST_STAGE)/CWSDPMI.EXE
	cp $(CWS_DIR)/bin/cwsdpmi.doc $(DIST_STAGE)/CWSDPMI.DOC
	sed 's/$$/\r/' docs/VGMPNG.CFG > $(DIST_STAGE)/VGMPNG.CFG
	sed 's/$$/\r/' docs/MANUAL.TXT > $(DIST_STAGE)/MANUAL.TXT
	tools/mkbig.sh | sed 's/$$/\r/' > $(DIST_STAGE)/TESTS/MKBIG.BAT
	tools/sourceinfo.sh "$(SOURCE_URL)" "$(BUILD_ID)" | sed 's/$$/\r/' > $(DIST_STAGE)/SOURCE.TXT
	sed 's/$$/\r/' LICENSE > $(DIST_STAGE)/LICENSE.TXT
	sed 's/$$/\r/' THIRD_PARTY.md > $(DIST_STAGE)/THIRDPTY.TXT
	tools/buildinfo.sh "$(DOS_CC)" "$(BUILD_ID)" "$(DOS_CFLAGS)" | sed 's/$$/\r/' > $(DIST_STAGE)/BUILDINF.TXT
	find $(DIST_STAGE) -exec touch -h -d @$(SOURCE_DATE_EPOCH) {} +
	rm -f dist/$(DIST_NAME).zip
	cd $(DIST_STAGE) && find . -type f | LC_ALL=C sort | zip -q -X -D ../../../dist/$(DIST_NAME).zip -@
	@echo "dist: dist/$(DIST_NAME).zip"
	@sha256sum dist/$(DIST_NAME).zip

clean:
	rm -rf build dist

distclean: clean
	rm -rf third_party/dl

-include $(DOS_ASM:.s=.d) $(HOST_OBJ:.o=.d)

# Keep the generated assembly: gate A scans it.
.SECONDARY: $(DOS_ASM)
