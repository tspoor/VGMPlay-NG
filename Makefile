# VGMPlay-NG build
#
#   make              DOS build (build/dos/VGMPROBE.EXE) + post-486 opcode check
#   make test         host unit tests (native cc)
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

# Build identity. SOURCE_DATE_EPOCH (from git when available) keeps dist zips reproducible.
BUILD_ID     := $(shell git describe --always --dirty --tags 2>/dev/null || echo nogit)
SOURCE_DATE_EPOCH ?= $(shell git log -1 --format=%ct 2>/dev/null || echo 1795996800)
export SOURCE_DATE_EPOCH

WARN         := -Wall -Wextra -Wno-unused-parameter
COMMON       := -std=gnu99 -O2 -fno-strict-aliasing -Isrc -I$(ZLIB_DIR) \
                -DVGM_BUILD_ID=\"$(BUILD_ID)\"
DOS_CFLAGS   := $(COMMON) $(WARN) -march=i486 -mtune=i486
DOS_LDFLAGS  := -Wl,-Map,build/dos/VGMPROBE.MAP
HOST_CFLAGS  := $(COMMON) $(WARN) -g -fsanitize=address,undefined -fno-omit-frame-pointer
ZLIB_CFLAGS  := -O2 -I$(ZLIB_DIR)

# Sources
CORE_SRC     := src/core/timebase.c src/core/gzcheck.c
DOS_SRC      := $(CORE_SRC) src/sys/pit.c src/sys/cpu.c src/sys/lfn.c src/sys/z486.c \
                src/dev/opl_detect.c src/app/vgmprobe.c
TEST_SRC     := tests/host/test_main.c tests/host/test_timebase.c tests/host/test_gzcheck.c

DOS_OBJ      := $(patsubst %.c,build/dos/%.o,$(DOS_SRC)) \
                $(patsubst %,build/dos/zlib/%.o,$(ZLIB_MODS))
HOST_OBJ     := $(patsubst %.c,build/host/%.o,$(CORE_SRC) $(TEST_SRC)) \
                $(patsubst %,build/host/zlib/%.o,$(ZLIB_MODS))

PROBE        := build/dos/VGMPROBE.EXE
PROBE_DIST   := build/dos/dist/VGMPROBE.EXE
HOST_TEST    := build/host/run_tests

.PHONY: all dos test check486 check486-selftest dist deps clean distclean
.SUFFIXES:

all: dos check486

dos: $(PROBE)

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

build/dos/%.s: %.c $(ZLIB_STAMP)
	@mkdir -p $(dir $@)
	$(DOS_CC) $(DOS_CFLAGS) -MMD -MP -MT $@ -S $< -o $@

build/dos/zlib/%.s: $(ZLIB_STAMP)
	@mkdir -p $(dir $@)
	$(DOS_CC) $(ZLIB_CFLAGS) -march=i486 -mtune=i486 -S $(ZLIB_DIR)/$*.c -o $@

build/dos/%.o: build/dos/%.s
	$(DOS_CC) -c $< -o $@

$(PROBE): $(DOS_OBJ)
	$(DOS_CC) $(DOS_LDFLAGS) -o $@ $(DOS_OBJ)

$(PROBE_DIST): $(PROBE)
	@mkdir -p $(dir $@)
	$(DOS_STRIP) -o $@ $<

check486: $(PROBE) check486-selftest
	tools/check486.sh $(DOS_OBJDUMP) $(PROBE) tools/check486.allow $(DOS_ASM)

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

$(HOST_TEST): $(HOST_OBJ)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $(HOST_OBJ)

test: $(HOST_TEST)
	$(HOST_TEST)

# --- Distribution ------------------------------------------------------------
DIST_NAME    := vgmpng-$(BUILD_ID)
DIST_STAGE   := build/dist/$(DIST_NAME)

$(CWS_DIR)/bin/CWSDPMI.EXE: $(CWS_ZIP)
	rm -rf $(CWS_DIR)
	mkdir -p $(CWS_DIR)
	unzip -q $(CWS_ZIP) -d $(CWS_DIR)
	touch $@

dist: $(PROBE_DIST) check486 $(CWS_DIR)/bin/CWSDPMI.EXE
	rm -rf $(DIST_STAGE)
	mkdir -p $(DIST_STAGE) dist
	cp $(PROBE_DIST) $(DIST_STAGE)/VGMPROBE.EXE
	cp $(CWS_DIR)/bin/CWSDPMI.EXE $(DIST_STAGE)/CWSDPMI.EXE
	cp $(CWS_DIR)/bin/cwsdpmi.doc $(DIST_STAGE)/CWSDPMI.DOC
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
