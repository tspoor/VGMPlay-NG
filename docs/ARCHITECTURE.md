# VGMPlay-NG for DOS — Technical Analysis, Architecture and Plan

Status: **proposal for review. No implementation yet.**
Date: 2026-11-30
Target: MiSTer z486 core, FreeDOS, native OPL2/OPL3 via direct I/O.

Evidence labels used throughout:

- **[V-SRC]** verified by reading source code (file:line given; repositories cloned 2026-11-30).
- **[V-RTL]** verified by reading the z486 core's FPGA RTL. This is *design intent*, not measured behaviour on hardware.
- **[V-DOC]** verified from a specification or official documentation.
- **[A]** assumption or estimate, still to be measured or checked.

Nothing in this document has been tested on a real MiSTer z486 yet.

---

## 1. Summary of recommendations

| Decision | Recommendation |
|---|---|
| Codebase | **New core, with selected parts reused.** None of the three candidates is a good base to build on directly (§2). Reuse MIT/zlib-licensed pieces from VGMSlap and AdPlay/DOS with attribution. Use VGMPlay only as a reference for how things should behave. |
| Language | **C (C99 subset), no C++.** A few small hand-written assembly routines only where measurements show a need (ISR entry, OPL write loop). |
| Execution model | **32-bit protected mode via DPMI.** |
| Toolchain | **DJGPP cross-GCC on Linux** (pinned build-djgpp release; GCC 12.2.0, the same as AdPlay/DOS CI), `-march=i486`, zlib built from source. Open Watcom v2 + DOS/32A is the documented fallback. |
| DPMI host | CWSDPMI (bundled, ring-0 build with no virtual memory paging) or HDPMI32. Any DPMI 0.9 host should work. |
| Playback engine | The **IRQ0 ISR interprets the VGM directly from RAM.** The whole decompressed track is held in memory, the ISR has no DOS/BIOS calls, all timing is calculated in exact PIT units, and a shadow register file is kept. |
| Scheduler | Phase 1: a **fixed-rate PIT tick** (reference implementation). Phase 3: a **variable-interval scheduler** that uses mode-2 double-buffered reloads, adopted only if measurements show it is better. |
| Default OPL port | **388h**, configurable. |
| Write delays | Configurable profiles calibrated against the PIT. The **z486 profile needs no delays** [V-RTL]. |

---

## 2. Candidate analysis

### 2.1 vgmrips/vgmplay-legacy (HEAD 8262c68, 2025-11-30)

**Licensing [V-SRC].** The repository has no top-level LICENSE. `README.md` and `VGMPlay.txt` contain no licence statement, and `VGMPlay.c`/`ChipMapper.c` have no licence header. The only licence file is `VGMPlay/licenses/mame_license.txt`, the old MAME licence, which forbids sale and commercial use. Several chip cores are GPL/LGPL (`chips/opl.c`, `opll.c`, `ym3438.c`, …).
→ Legally, VGMPlay's own code is "all rights reserved" unless ValleyBell grants permission. **Do not copy code from it.** Use it only as a reference for behaviour.

**Architecture [V-SRC].**
- It is emulator-centric. `FillBuffer()` (`VGMPlay.c:6161`) produces PCM sample by sample and calls `InterpretFile(1)` once per output sample.
- Hardware OPL support is a side path, `ChipMapper.c`. It does port I/O through `ioperm`/`outb` on Linux and PortTalk/inpout on Windows (`ChipMapper.c:139-170`).
- It relies on floats and `INT64` (`OPL_HW_WaitDelay(INT64, float)`, `ChipMapper.c:909`), uses `pow`/`log` in the volume path (`ChipMapper.c:999-1002`), and uses threads, libao/OSS, and QueryPerformanceCounter.
- It has no DOS target at all.

**Behaviour worth replicating:**
- Loop count semantics: `VGMMaxLoopM = (MaxLoop*LoopModifier+8)/16 - LoopBase`, minimum 1 (`VGMPlay.c:957-964`). A LoopModifier of 0 is treated as 0x10 (`VGMPlay.c:1585`). The default MaxLoop is 2 (`VGMPlay.c:451`).
- The OPL hardware reset sequence (`opl_chip_reset`, `ChipMapper.c:179`).
- The `FMPort` config key and the option to suppress redundant writes (`ChipMapper.c:1015`).
- Dual-OPL2-on-OPL3 panning (`FMOPL2Pan`, `ChipMapper.c:734`).
- The delay constants in `ChipMapper.c:103-108`: OPL2 3.3 µs after the address write and 23 µs after the data write. For OPL3 the code comments say 0.28 µs is "fine for ISA" and 13.3 µs is needed for PCI.
- VGM 1.71 spec text: `VGMPlay/vgmspec171.txt`.

**Verdict:** Not suitable as a base, for both licensing and architectural reasons. It is the reference for correct behaviour.

### 2.2 MrKsoft/vgmslap (HEAD 568281c, 2025-10-02, Release 4)

**Licensing [V-SRC].** VGMSlap is MIT (© 2024 MrKsoft). It bundles a prebuilt zlib 1.2.11 `.lib` under the zlib licence (`README.md`). Its code can be reused with attribution.

**Architecture [V-SRC].**
- Open Watcom, 16-bit real mode, **medium model** (`Makefile`: `-bt=dos -mm -otexan`). About 4,600 lines of C.
- **Timing:** the PIT runs at **44,100 Hz**, a divisor of 27 (`timer.c:39-59`). The ISR only increments `tickCounter`. That is 44,100 interrupts per second just to count. On real hardware every IRQ0 costs at least ~100 cycles of ISR overhead, so roughly ~5 % CPU on a 66 MHz 486 is spent before any work is done [A]. The tick also drifts: the divisor of 27 gives 44,191 Hz, which is 0.2 % fast, and nothing corrects for it.
- **The register writes run in the main loop**, `processCommands()` (`vgm.c:1059`), which also handles input and screen drawing (`vgmslap.c:129-157`). Any slow screen update therefore delays OPL writes directly, so timing jitter depends on UI load. The author acknowledges this ("struggle bus" mode, `vgmslap.c:135`).
- **I/O:** each VGM command is read with `fread` of 1–2 bytes through stdio (`vgm.c:1149`), with `fseek` on loop (`vgm.c:1077`). This means DOS calls on the playback path.
- **VGZ:** the whole file is decompressed to a **temporary file on disk** before playback (`vgm.c:752-796`). This blocks, needs a writable disk, and is slow on a 486.
- **Bug [V-SRC]:** `vgm.c:258` `fseek(vgmFilePointer,*((uint32_t *)vgmFileBuffer[2]),SEEK_CUR)` casts a *char value* to a pointer instead of taking `&vgmFileBuffer[2]`. Data-block (0x67) skipping is broken, so mixed-chip VGMs that contain data blocks desync.
- **Playlist:** a custom text format with a header line (`playlist.c:42-55`), not M3U. It is re-opened and re-scanned for each song. There is no LFN handling.
- OPL write delays are counts of `inp(0x80)` (`opl.c:290-303`), which is only valid on ISA-timed buses (see §3.4).

**Worth reusing (MIT, keep attribution):**
- The click-free OPL reset ordering (`resetOPL`, `opl.c:180-280`).
- The OPL2/dual-OPL2/OPL3 detection logic (`opl.c:63-150`).
- Dual-OPL2 → OPL3 pan injection (`vgm.c:1095-1101`).
- Its experience with operator tables.

**Verdict:** Its functionality is the closest match, but the core architecture would have to be replaced: timing, I/O, VGZ and playlists. Only small utility parts would survive, so this is a rewrite in practice. Forking would mostly inherit the 16-bit memory constraints.

### 2.3 adplug/adplay-dos (HEAD d7856de, 2026-08-01) + AdPlug core

**Licensing [V-SRC].**
- The AdPlay frontend and the DJGPP timer library `gcctimer` are under the **zlib licence** (`adplay.cpp:1-20`, `gcctimer.c:1-20`).
- The AdPlug core library is **LGPL-2.1** (`adplug/COPYING`, `src/vgm.cpp:1-17`).
- Static linking of LGPL code into a DOS EXE triggers the LGPL relinking obligation. That is awkward but manageable: ship the object files or the source.

**Architecture [V-SRC].**
- DJGPP 32-bit, C++ (iostream, std::string), and libbinio. It is built with GCC 12.2.0 from build-djgpp v3.4 (`.github/workflows/docker-adplay-build.yml`).
- `readme.txt` says "requires an installed OPL2 audio board".
- **VGM support** is AdPlug's `CvgmPlayer`, by Stas'M (`src/vgm.cpp`):
  - The whole file is held in memory, and VGZ is decompressed in RAM with the built-in `ungzip` (`vgm.cpp:102-112`). This is a good pattern.
  - **Waits shorter than 40 samples are discarded** (`vgm.cpp:320-321`, `if (wait && wait < 40) wait = 0;`) without being accumulated. Tempo drifts, and timing-sensitive passages are wrong.
  - It loops forever, with no loop count (`vgm.cpp:325-326`).
- **Timing:** `poll_player()` runs inside the timer ISR, calls `p->update()`, and **reprograms the PIT rate from a float** after each event (`adplay.cpp:137-178`: `timer_setrate((unsigned short)(1192737/(oldfreq*(wait+1))))`). Each reprogramming truncates, so error accumulates. Floats are used inside the ISR, and the PIT constant 1192737 is wrong; the PIT runs at 1193182 Hz.
- The OPL hardware backend is `CRealopl` (`src/realopl.cpp:55-56`), with `SHORTDELAY 6` / `LONGDELAY 35` port reads.

**Worth reusing (zlib licence):**
- The text-mode window library (`window/`), as a reference for the file browser (`filewnd.cpp`).
- The DJGPP ISR installation pattern from `gcctimer`.

**Verdict:** Its toolchain and protected-mode approach are right. Its VGM timing is inaccurate by design, and the LGPL core plus C++ is heavier than needed.

### 2.4 Overall decision

**Rewrite the core (engine, timing, file handling, playlists, LFN).** Port specific MIT/zlib routines with their copyright notices kept. Treat VGMPlay strictly as a behavioural specification. The three candidates do not share an architecture that could be extended without replacing its timing and I/O core, and that core *is* the product.

---

## 3. MiSTer z486 investigation

Source: `nand2mario/z486_MiSTer` HEAD c1b99f3 (2026-10-25). The README states roughly 486DX2-66-class performance, that an SDRAM module is required, that MiSTer main `MiSTer_20260823` or newer is required, and that x87 support is "experimental, incomplete". The repository has no LICENSE file [V-SRC]. The CPU itself is a separate repository (`nand2mario/z486`), and its submodule was not inspected.

### 3.1 OPL3 implementation [V-RTL]
- The core uses Greg Taylor's **OPL3 FPGA** (LGPL-3), in `src/soc/sound/opl3/`. This is an independent reimplementation, **not** the Nuked or MAME cores. Small sonic differences from a real YMF262 are therefore possible [A].
- The OPL clock is **24.576 MHz**, and the sample rate is 24.576 MHz / 494 = **49.749 kHz** (`opl3_pkg.sv:44-52`). The real chip runs at 14.318 MHz / 288 = 49.716 kHz. The resulting **+0.07 % pitch/tempo deviation is in the FPGA** and cannot be fixed by the player.
- Host interface (`host_if.sv`):
  - Every I/O write goes into a **64-entry asynchronous FIFO** (`LGFIFO(6)`), and one entry is drained per 24.576 MHz clock.
  - The FIFO's `o_wr_full` output is **unconnected**, so in theory writes could be lost if the FIFO overflowed. The CPU cannot sustain more than ~24 M OUTs/s, so in practice it will not overflow [A].
  - The RTL reading suggested that **no software write delays are required** on z486. **This is wrong in practice:** on the core, dense music loses notes without delays and plays correctly with the OPL3 (≈0.84 µs) or OPL2 profile (verified 2026-11-30, see R5). The likely cause is a slower write path inside or behind the FIFO than this reading assumed; it was not investigated further.
- **NEW-bit aliasing** is implemented: with NEW=0, port A1 aliases bank 0 except for register 105h (`host_if.sv`, address write branch).
- **Detection hack** (`trick_sw_detection.sv`): after timer 1 is started, a number of status reads force a timer overflow. This lets "read N times" detection loops pass even on a fast CPU. Our detection will wait using the PIT, so it works whether or not the hack is present.

### 3.2 Port decoding (`sound.v:162-167`) [V-RTL]
- OPL is reachable at **388h–389h** and at **220h–221h / 228h–229h**. In OPL3 mode it is also at **38Ah–38Bh** and **222h–223h**.
- `fm_mode` is an OSD option, **OPL2 or OPL3**. In OPL2 mode the second bank ports are *not decoded*, and status reads are ORed with `06h`, so standard detection reports "OPL2" (`sound.v:90`). The player must detect this and adapt.
- **When CMS (Game Blaster) is enabled, writes to 220h–227h go to the SAA1099s instead of the OPL** (`cms_wr = ~address[3] & sb_cs & cms_en`, `opl_wr = write && !cms_wr`). **This is why 388h is the safe default.** (Observed 2026-11-30: the OSD of the tested core build has no CMS option, so whether `cms_en` can be switched by the user is unconfirmed.)

### 3.3 PIT [V-RTL]
- Counter input is exactly **105/88 MHz = 1,193,181.818 Hz**, generated by a 32-bit phase accumulator from the 85 MHz system clock with <1e-9 error (`pit.v:50-56`, `z486_mister.sv:105`).
- **Mode 2/3 reload semantics match the 8254:** a new count written while a counter is running takes effect at the next reload, not immediately (`pit_counter.v:202-209`). This is what makes the double-buffered variable scheduler in §6.3 possible.
- The OSD CPU speed settings (Full/56/30/15/6/5/4/3 MHz) **throttle execution, not peripheral clocks** (`doc/sysctl.md`). PIT-based timing is therefore unaffected by the speed setting, but CPU busy-loops are not.

### 3.4 I/O bus timing [V-RTL]
- `iobus_adapter.sv:51-54`: a byte I/O write takes an ISSUE cycle plus a gap cycle, and a read takes 3 cycles, at 85 MHz. That puts an `IN AL,DX` at roughly **35–50 ns** [A: plus CPU pipeline cost]. An ISA bus cycle takes ~1 µs.
- **Consequence:** every "N × `in al,80h`" delay loop in VGMSlap/AdPlug/VGMPlay is roughly **20× shorter on z486** than on a real PC. All delays must therefore be calibrated against the PIT, never counted in port reads.
- **16-bit OUT to 388h** is split into two byte cycles, one to 388h and one to 389h, by the same FSM. Do not rely on this: it would break the OPL2 delay rules on real hardware.
- IDE data-port reads can stall the CPU while HPS-backed data arrives (`ide_hold`, `iobus_adapter.sv:44,277-278`). An I/O instruction cannot be interrupted while it is stalled, so the worst-case IRQ0 latency during disk I/O is **unknown and must be measured** (risk R1).

### 3.5 Core identification [V-DOC]
`doc/sysctl.md` specifies these byte reads:
- `888Ah–888Dh` return `"Z486"`.
- `888Eh` returns the ABI revision (1).
- `888Fh` returns the speed mask.

The player can use this to auto-select the "z486" write-delay profile and to tag diagnostics. It will be an optional probe that can be disabled in the config.

### 3.6 Other relevant observations
- The core also has CMS (SAA1099) and an MT32-pi interface (`tests/tb_mt32pi.sv`). Both are natural future targets for the chip abstraction: VGM command `0xBD` is SAA1099.
- The z486 CPU is 486-class: **no RDTSC and no CMOV** [A: CPU submodule not inspected; documented as a 486]. Timing must use the PIT.
- **MISTERFS** shared folders use a DOS redirector (`doc/misterfs.md`). DOSLFN supports only FAT drives it accesses directly, so **LFN on MISTERFS drives is probably unavailable** [A]. To be tested.

---

## 4. Language, toolchain and memory model

### 4.1 Real mode vs protected mode

| Criterion | 16-bit real mode (Watcom/ia16-gcc) | 32-bit DPMI (DJGPP / OW + DOS/32A) |
|---|---|---|
| Holding a decompressed track | Limited to ≤ ~550 KB conventional memory. More needs EMS/XMS, and **XMS moves cannot be used from an ISR**, which forces a foreground-fed ring buffer. | The whole track sits in linear RAM. The z486 has 16–128 MB. |
| Robustness against foreground stalls | Poor. A ring underruns during long DOS calls (floppy access, slow directory scans, redirector). | Good. Once loaded, the ISR has no dependency on the foreground. |
| IRQ latency | Lowest: direct real-mode ISR. | An IRQ arriving during a DOS/BIOS call costs a mode switch through the host's reflection [A: ~5–20 µs on a 486-66, to be measured]. This is negligible at ≤ 5 kHz. |
| Pointer/segment complexity | far/huge pointers, 64 KB segments | flat |
| LFN | Hand-written INT 21h/71xxh wrappers | DJGPP libc does it transparently (see below) |
| Binary size | Smallest (~60–100 KB) | ~150–250 KB plus a DPMI host [A] |
| Runtime dependency | none | DPMI host (CWSDPMI can be bundled) |

**Recommendation: 32-bit DPMI.** Memory and robustness are the deciding factors. The requirement for uninterrupted playback while browsing and loading is only reliable when the ISR never depends on foreground progress.

### 4.2 Compiler

| | DJGPP (GCC 12.2.0 via build-djgpp) | Open Watcom v2 + DOS/32A | ia16-elf-gcc |
|---|---|---|---|
| Linux cross-compile | yes (prebuilt, used by AdPlay CI) | yes | yes |
| Code quality | best | good | moderate |
| LFN in libc | **yes**: `_use_lfn()` auto-detects INT 21h/71A0h; `open`, `opendir`/`readdir`, `findfirst`, `_fixpath` use the LFN API | no (32-bit DOS RTL is 8.3 only) | no |
| ISR support | `_go32_dpmi_*` / `__dpmi_*`, memory locking | `#pragma aux` interrupt, DOS/32A | real-mode only |
| zlib | builds from source unmodified | builds | builds (16-bit) |
| Licence of runtime | DJGPP libc: modified GPL with a runtime exception, so no obligation on our binary [V-DOC: DJGPP COPYING.DJ] | OW: Sybase OSL; DOS/32A: own free licence | GPL with runtime exception |

**Recommendation: DJGPP**, pinned to build-djgpp **v3.4 (GCC 12.2.0)**, the same release AdPlay/DOS CI uses. Building inside a pinned Docker image gives reproducible builds.

Proposed flags:
`-march=i486 -mtune=i486 -O2 -fno-strict-aliasing -ffunction-sections -Wall -Wextra`
linked with `-Wl,--gc-sections -s`.

The ISR source file adds:
`-fno-omit-frame-pointer -mgeneral-regs-only`
`-mgeneral-regs-only` stops the compiler from emitting x87/SSE code there.

A post-build check will **disassemble the EXE and fail on any instruction newer than the 486**, for example `cmov*`, `rdtsc`, `fcomi`, `sysenter`, MMX/SSE.

**Fallback:** Open Watcom v2 + DOS/32A. This would mean writing our own LFN layer, and the code is kept portable enough to allow it.

### 4.3 Floating point
- No float/double anywhere in the playback path or the UI.
- Time conversions use integer arithmetic (§6.2).
- Fades use TL step tables, not `pow`/`log` as VGMPlay does.
- This avoids depending on the z486's x87, which is "experimental, incomplete".
- DJGPP's startup FPU probe (fninit/fnstsw) is still executed. Risk R6.

---

## 5. Reuse and licensing obligations

| Component | Licence | Obligation |
|---|---|---|
| Our code | **GPL-3.0-or-later**, © 2026 Toshio Spoor (decided 2026-11-30; MIT had been proposed first) | SPDX and copyright header in every source file; binary zips must give access to the source (`SOURCE.TXT`). |
| Ported VGMSlap routines | MIT | None were ported (own implementation). MIT code would be compatible and would keep its notice. |
| AdPlay window/gcctimer ideas | zlib | Mark altered sources. Keep the notice if code is copied. |
| zlib | zlib | Keep the notice in docs. |
| DJGPP libc | GPL + runtime exception | none for our binary; document |
| CWSDPMI (if bundled) | CWSDPMI licence (free binary redistribution, unmodified) [A: re-verify the exact terms before release] | ship its docs |
| VGMPlay | none stated | **no code copied**; behaviour referenced only |
| AdPlug core | LGPL-2.1 | **not used**, which avoids the relinking obligation |

---

## 6. Proposed architecture

```
 ┌────────────────────────── foreground (main loop, never blocks long) ──────────────────────────┐
 │  ui/          browser.c  playlist_view.c  nowplaying.c  screen.c (B800h dirty-cell writer)    │
 │  app/         main.c  config.c  keys.c  commands.c (play/pause/next/shuffle/repeat…)          │
 │  lib/         m3u.c  path.c (LFN/8.3, drive, relative resolve)  dirscan.c (incremental)       │
 │               gd3.c (UTF-16LE → CP437)  vgmhdr.c (header parse/validate)                      │
 │  load/        loader.c: step-wise file read + zlib inflate into track slots (current / next)  │
 └─────────────────────────────────────────┬─────────────────────────────────────────────────────┘
                                           │ lock-free single-producer/consumer state:
                                           │  track slot ptr, valid_len, cmds (play/pause/stop)
 ┌─────────────────────────────────────────▼──────── interrupt context (IRQ0) ───────────────────┐
 │  sched/   pit.c: fixed-rate or variable-interval; BIOS-clock chaining; EOI                    │
 │  engine/  vgm_exec.c: interprets VGM bytes from RAM via per-track 256-entry dispatch table    │
 │  map/     chipmap.c: VGM chip/instance → output device + transforms (dual-OPL2 pan, filters)  │
 │  dev/     dev_opl.c: write(bank,reg,val), shadow[512], reset/silence/mute/unmute, detect      │
 │           (future: dev_saa1099.c, dev_sn76489.c, dev_mpu401.c …)                              │
 └───────────────────────────────────────────────────────────────────────────────────────────────┘
 sys/   dpmi.c (lock, vectors), cleanup.c (atexit, SIGINT/Ctrl-Break, INT 24h, exceptions)
```

### 6.1 Data flow and memory
1. **Load.** The loader opens the file and reads the first 64 KB.
   - Gzip magic `1F 8B` means VGZ. The gzip trailer `ISIZE` gives the uncompressed size, mod 2³².
   - The loader allocates one linear buffer of that size and locks it with `__dpmi_lock_linear_region`.
2. **Progressive decode.** Each main-loop iteration reads and inflates a bounded chunk (16–32 KB) and advances `valid_len`.
   - Playback may begin as soon as the header plus a safety margin are valid.
   - If the ISR reaches `valid_len`, it **pauses the timeline** rather than skipping, and counts an underrun. That should only happen if decompression is slower than real time [A: zlib inflate on a 486-66 is estimated at ≥ 2 MB/s, versus OPL VGM data rates of a few KB/s].
3. **Preload.** While the current track plays, the loader fills a second "next track" slot, so track changes are gapless apart from the deliberate OPL reset.
   - *Implemented in Phase 2:* the buffer is allocated once at its final size (file size, or the gzip ISIZE trailer), so it never moves while the ISR reads it; a VGZ whose real size differs from ISIZE is rejected. Playback starts at data start + 64 KB. A track is fully loaded before the next one is preloaded.
4. **Loops.** Loops are a pointer reset inside RAM. There is no seeking and no DOS access.
5. **Memory budget.** Worst-case resident memory is two track slots plus playlist and directory caches.
   - Typical OPL VGMs are 50 KB–2 MB uncompressed [A, to be surveyed on a test corpus].
   - A configurable cap, default 32 MB per slot, rejects larger files gracefully.

### 6.2 Timing arithmetic (integer only)
- VGM time is in samples at 44,100 Hz. The PIT runs at 105,000,000/88 Hz.
- So PIT counts = samples × 43,750 / 1,617, which is exact after reduction.
- The ISR keeps a **32-bit remainder accumulator**: `acc += wait*43750; delta = acc/1617; acc %= 1617;`.
- With wait ≤ 65,535 the product is below 2³², so there is no long-term drift.
- Playback position is tracked as a 64-bit count of PIT ticks, split into two 32-bit halves. Elapsed time is derived from this in the foreground.

### 6.3 Scheduling options (to be evaluated by measurement)

**A. Fixed-rate tick (Phase 1 reference).**
- PIT channel 0 runs in mode 2 with an integer divisor D. The default is D = 271, about 4.40 kHz, a quantisation of ≤ 227 µs; it is configurable.
- Each IRQ adds D to "now" and executes every VGM event whose PIT timestamp ≤ now.
- Because the accounting is in PIT units, the divisor's rounding causes **no drift**, only bounded jitter of ≤ 1 period.
- Simple, robust, and works on every emulator.

**B. Variable-interval, double-buffered (Phase 3 candidate).**
- Mode 2 is kept running. In the ISR for event *k*, the count for interval *k+1→k+2* is written; the 8254 latches it at the next reload ([V-RTL] `pit_counter.v:202-209`).
- Timing resolution is 0.84 µs, and there are fewer interrupts during sparse passages.
- Intervals shorter than a configurable minimum (default ≈ 30 µs) are merged into the next burst and **accumulated, not dropped** (compare AdPlug's flaw).
- Intervals longer than 65,535 counts are split.
- Risk: emulators may implement mode-2 reloads differently. Option A stays available as a fallback, selectable in config.

**Decision (Phase 3, 2026-11-30): stay on scheduler A; B is not implemented.**
- Measured on the real MoonDriver OPL3 track (3,777 write instants): with A at the default 4,403 Hz, events are late by 112 µs on average and 226 µs at most, and the spacing between consecutive events is off by at most ±0.22 ms on ~16 ms frames. That is far below what can be heard; rhythmic timing differences become noticeable at several milliseconds.
- A has no drift (verified on the z486 against the RTC), costs 0.85-1.9 % CPU on the z486, and behaves identically in every emulator.
- B would add per-event lookahead in the ISR and depends on mode-2 reload behaviour that differs between emulators (R3), for a gain that is not audible.
- Finer quantisation is still available without new code: `/HZ:18000` gives 55 µs steps at about 4× the ISR count.
- Revisit only if a test file shows audible timing problems.

**Rejected options:**
- **Main-loop polling** (VGMSlap): timing depends on the UI.
- **PIT reprogramming from floats** (AdPlay): drifts.
- **RTC IRQ8:** only power-of-two rates and an extra IRQ path, with no advantage.
- **OPL internal timers as the time base:** the FPGA detection hack in §3.1 makes them unreliable.

**BIOS clock.** Elapsed PIT counts are accumulated. Each time they cross 65,536 the ISR chains to the previous INT 8 vector, which sends the EOI and updates 0040:006C; otherwise it sends EOI 20h itself. DOS time therefore stays correct, and the floppy motor timeout and other INT 8 users keep working.

**ISR rules.**
- No DOS/BIOS calls and no floats.
- All code and data it touches are locked. The ISR is written in C with a small asm wrapper, or uses DJGPP's IRET wrapper.
- A re-entrancy guard is used, and interrupts stay disabled for the whole burst [A: bursts are short; measure the worst case].
- Hard bounds on work per IRQ, for example ≤ 2,048 writes. Beyond that the ISR yields and continues on the next tick, so malformed files cannot hang the machine.

### 6.4 VGM engine
- **Header parsing** is version-aware:
  - The data offset is at 0x34 from version 1.50; earlier versions use 0x40.
  - Fields beyond the header size are treated as zero.
  - Relevant clocks are YM3526 (0x54), YM3812 (0x50), Y8950 (0x58) and YMF262 (0x5C), with bit 30 meaning dual chip.
  - Loop offset (0x1C), loop samples (0x20), loop base (0x7E), loop modifier (0x7F) and volume modifier (0x7C) are read.
  - GD3 is at 0x14 + offset. Every offset is bounds-checked against the buffer.
- **Dispatch.** A 256-entry command table is built per track. Each entry has a length and a handler.
  - Handlers: OPL write → device, wait, end/loop, data block skip (0x67, 32-bit length, bounds-checked), and generic skip for every other command, with lengths from the 1.71 spec.
  - Unknown or reserved opcodes are skipped by their spec-defined lengths (0x30–0x3F: 1; 0x40–0x4E: 2 from v1.60, else 1; 0xA0–0xBF: 2; 0xC0–0xDF: 3; 0xE0–0xFF: 4).
- **OPL command coverage:**
  - Phase 1: 0x5A (YM3812), 0x5B (YM3526), 0x5E/0x5F (YMF262 ports 0/1).
  - Phase 2: 0xAA/0xAB (second YM3812/YM3526), 0xAE/0xAF (second YMF262 → unsupported on one OPL3, so the second chip is skipped with a warning), and 0x5C/0xAC (Y8950 FM part, with the ADPCM/DAC registers 07h, 09h–12h, 15h–1Ah filtered out).
  - Later: 0xD0 YMF278B ports 0/1, mapped to OPL3.
- **Chip mapping (`chipmap.c`, implemented in Phase 2; the interpreter reports logical ports chip×bank and the map turns them into device writes):**
  - OPL2/OPL1 VGM on OPL3: bank 0, NEW kept at 0.
  - Dual OPL2 on OPL3: chip 2 → bank 1 with NEW=1, and C0h pan forced to left/right (VGMSlap/VGMPlay behaviour).
  - OPL3 VGM on OPL2 hardware: port 1 writes are dropped, with a visible warning.
  - A VGM that contains no supported chip is rejected with a message and the playlist advances.
  - OPL2-family behaviour on an OPL3 (Phase 2): waveform select (E0-F5) only applies while the chip's WSE bit is set (YM3812) and never on YM3526/Y8950; reg 01 is consumed by the map. Y8950 ADPCM registers are filtered.
  - Dual on OPL3: chip-2 writes to registers with no bank-1 equivalent (timers, CSM/NOTE-SEL, rhythm BDh, NEW, 4-op) are dropped and counted.
- **Shadow register file** (512 bytes per device), updated on every write. It holds the music's own values; the chip may hold attenuated TL values. Implemented in Phase 3 (`core/oplvol.c`, `dev/opl.c`): only carriers are attenuated, following CNT, OPL3 4-op pairs and rhythm mode, and the attenuation is re-applied when a write changes which operators are carriers. It is used for:
  - pause/mute: carrier attenuation 63 (about -47 dB) and the timeline held; resume restores it (notes keep their envelopes, so long-held notes may have decayed);
  - fade-out: integer TL offset applied to carriers, derived from the CNT/4-op/rhythm state;
  - seek: run silently into the shadow (from the start when going back), then send the whole shadow (`opl_flush`); notes sounding at the target restart from their attack;
  - optional suppression of redundant writes (off by default; VGMPlay does it).
- **Loop and end handling:**
  - Loop count uses VGMPlay semantics (§2.1), configurable from 0 to ∞. Fade-out (Phase 3): after the last counted pass the loop keeps running while the carrier attenuation rises linearly in dB to 63 over the fade time (default 5 s, like VGMPlay); the track ends when the fade is complete. Tracks without a loop end without a fade.
  - End of track means silence, then signal to the foreground, which advances the playlist.
  - Zero-sample loops are ignored.

### 6.5 OPL device (`dev_opl.c`)
- **Ports:** configurable base (default 388h). Bank 1 is at base+2.
- **Detection:** the classic timer-1 overflow test, with the wait measured with the PIT (≥ 100 µs). This is followed by the status `& 06h` test for OPL3, and the z486 signature probe (§3.5). OPL2 mode on the OSD is reported as such.
- **Write delay profiles**, configurable, all PIT-calibrated busy-waits; the latched PIT counter gives 0.84 µs resolution:
  - `z486`: 8 µs / 8 µs (the core needs about 10 µs per write, R5; 3 µs / 3 µs until 1.0.2)
  - `opl3`: ~0.3 µs / ~0.3 µs
  - `opl2`: 3.3 µs / 23 µs
  - `custom`
- **Reset/silence:** a click-free sequence (own implementation; VGMSlap's ordering was studied, no code copied): key-off, fast release, TL max, clear rhythm, clear 4-op (104h), then zero the ADSR. It runs on stop, track change, error, exit and Ctrl-Break.
- On exit the chip is left in **OPL2-compatible state**, with NEW (105h) = 0, so other programs work afterwards.

### 6.6 Foreground responsiveness
- **The main loop does bounded work per iteration.** Each pass:
  - polls the keyboard (INT 16h AH=11h, non-blocking);
  - runs one loader chunk;
  - runs one directory-scan batch of ≤ N `findnext` calls;
  - refreshes the screen at ≤ 20 Hz, writing only changed cells (dirty flags) directly to B800h.
- There are no BIOS video calls in the loop.
- Even a slow DOS call, such as floppy access, only freezes the UI. **Audio is unaffected**, because the ISR only reads RAM.
- **Idle CPU measurement:** the main loop counts iterations per second, compared with a calibrated baseline. HLT is not used, because it causes a GPF in ring 3 under some hosts.

### 6.7 Filenames / LFN
- **Detection:** DJGPP's `_use_lfn(path)` per drive, which uses INT 21h/71A0h and honours the `LFN=n` environment variable. The status (LFN / 8.3) is shown in the UI.
- Paths are handled internally as byte strings of up to 260 characters (LFN) or 80 (8.3), with case-insensitive comparison and no assumptions about spaces.
- Directory enumeration goes through `opendir`/`readdir`, which use 714Eh/714Fh when LFN is available. Sorting is directories-first, then case-insensitive.
- Drive list comes from INT 21h/440Eh or a probe loop, skipping empty floppies. Critical errors are caught by an INT 24h handler that fails the call instead of printing "Abort, Retry, Fail".
- **Playlists saved with long names do not resolve without DOSLFN.** An option "save M3U with 8.3 paths" will use INT 21h/7160h CL=1 to get short paths.

### 6.8 M3U
- **Read:**
  - `#EXTM3U` / `#EXTINF:secs,title`; other `#` lines are ignored. A UTF-8 BOM is stripped. CR/LF and LF are both accepted.
  - Both `\` and `/` are accepted as separators.
  - Absolute paths with a drive (`C:\…`), drive-relative paths (`\…`) and relative paths are supported. Relative paths are resolved against the **playlist's directory**.
  - URLs are skipped.
  - Missing files are marked, not fatal.
- **Write:** `#EXTM3U` with `#EXTINF` duration from the header or -1. Paths are written relative when the file is below the playlist directory, otherwise absolute.
- **Storage:** paths are kept in a string pool, which scales to over 10,000 entries.
- **Playlist editor:** add file / add marked files / add whole directory, remove, move up/down, clear, load/save.
- **Modes:** sequential, shuffle (permutation, no repeats until exhausted), repeat-one, repeat-all.
- **Failures:** missing, invalid or unsupported files are skipped automatically. A consecutive-failure limit prevents spinning through a playlist where every entry is bad.
- **Phase 5 implementation notes:**
  - `lib/playlist.c` (portable, host-tested): entries are separate heap strings (10,000 entries tested); paths are stored absolute with `/`; `path_normalize` resolves `.`/`..` and never goes above the root.
  - Paths too long for DOS (≥ 260 bytes) are skipped and counted like URLs.
  - 8.3 saving uses INT 21h AX=7160h CL=1 (`lfn_short_path`); without LFN services the path is written unchanged.
  - `#EXTINF` lengths: kept from a loaded playlist; otherwise filled in (one pass, from the header) when the entry has played, else -1.
  - Shuffle is a Fisher-Yates permutation started with the chosen entry; with repeat-all a new permutation starts each round, never with the entry that just played. Editing the playlist while it plays rebuilds the order around the playing entry; removing the playing entry continues with the entry that took its place.
  - The CLI accepts M3U arguments (expanded in order) and honours `/SHUFFLE` and `/REPEAT`.

### 6.9 UI (80×25 text mode, optional 80×50)
- Panes:
  - file browser (left)
  - playlist (right)
  - now-playing bar: title/game/system/author/date from GD3, chip type, VGM version, elapsed/total, loop n/N, status
  - key help line
- Tab switches panes.
- Keys: Enter play/add, Ins mark, Space pause, S stop, N/P next/previous, F shuffle, R repeat mode, +/- loop count, Del remove, Ctrl-↑/↓ move, F2 save, F3 load, Esc/Q quit.
- **GD3:** UTF-16LE → CP437 via a lookup table, Latin-1 range mapped and others shown as `?`. English fields are preferred, falling back to Japanese.
- **Phase 4 implementation notes:**
  - The playback core moved to `app/player.c` with a non-blocking API (`player_play`, `player_set_next`, `player_poll` returning events); the CLI (`app/cli.c`) and the UI (`ui/ui.c`) are front ends on it.
  - Screen: off-screen buffer, rows that changed are copied with DJGPP `ScreenUpdateLine`; the DOS screen, cursor and video mode are saved and restored.
  - Directory scan: `opendir`/`readdir` in batches of 32 per main-loop pass; DJGPP's `readdir` gives `d_type` from the find attributes (no `stat` per entry) and uses the LFN API when available; `closedir` frees the LFN search handle when a scan is abandoned. Sorting: parent, folders, files, drives; case-insensitive natural order.
  - Drives: INT 21h AX=4409h per letter (no media access; works for redirector drives such as MISTERFS).
  - Critical errors: DJGPP's startup installs a protected-mode INT 24h handler that answers "Fail" (`__djgpp_i24`: `mov al,3; iret`, [V-SRC] libc `exceptn.o`), and DPMI reflects real-mode INT 24h to it, so an empty floppy drive gives an error message, not an "Abort, Retry, Fail" prompt.
  - Play queue: the music files of the folder where playback was started (replaced by playlists in Phase 5).
  - Keys: DJGPP `getkey()` (INT 16h AH=10h) returns 100h + scan code when the BIOS reports AL=E0h. The z486 BIOS reports Enter in a form other than plain 0Dh, so Enter is accepted as 0Dh, 0Ah, 11Ch and 1E0h; unused keys show their code on the message line.
  - Phase 5 will put the playlist in the right half; the now-playing panel then moves.
- **Screen redesign (after 1.0.2):**
  - 80×50 by default (mode 3, then INT 10h AX=1112h, the 8×8 ROM font); `ROWS`/`/ROWS:25` keeps 80×25. On exit the old mode is set again (with the 8×8 font if DOS was in 50-line mode) and the saved screen and cursor are put back.
  - Framed panels on blue with black rows between them; labels white, values yellow, the focused selection on magenta. `get_layout()` places the panels for 50 or 25 rows.
  - Two views, switched with T (V also works): the browser view (now playing, file list with type and size, playlist, status line) and the player view (now playing, channel meters, up next, shuffle and repeat). The list keys are ignored in the player view. H or F1 shows a help panel with all keys.
  - Bottom: a message line (the start-up hint, messages, prompts, /STATS figures) and four framed "buttons" that name the main keys, the key letter in yellow: Help (H/F1), Toggle player (T), Playlist (L: the playlist, from either view), Quit (Q/Esc). No mouse support. The now-playing panel stays empty until a track plays.
  - File sizes: the directory scan uses `findfirst`/`findnext` (LFN-aware in DJGPP) instead of `opendir`/`readdir`, because `readdir` gives no size; an abandoned LFN search is closed with INT 21h AX=71A1h, as `closedir` does.
  - Channel meters (`core/oplmeter.c`, portable, host-tested): `opl_write()` counts key-ons per channel and per rhythm drum; the UI reads the register shadow and those counts about 25 times a second and models each carrier's envelope (TL plus the player's attenuation, decay to the sustain level, release) with the OPL's rate timing, in integer arithmetic. 9 bars per bank; in rhythm mode channels 1-6 and BD SD TT CY HH.
  - The screen is redrawn at most every 40 ms (it was every ~3 ms), still only copying changed rows.

### 6.10 System resource restoration (`cleanup.c`)
Saved at startup and restored by every exit path (atexit, SIGINT/Ctrl-Break via `__djgpp_set_ctrl_c(0)` plus our handler, fatal error, and DJGPP exception signals SIGSEGV/SIGFPE/SIGILL):
- the INT 8 PM vector;
- PIT ch0 (mode 3, count 0);
- the OPL state (silence plus OPL2-compatible);
- the video mode, cursor shape and position;
- the INT 23h/1Bh/24h handlers;
- the current drive and directory;
- locked memory.

Cleanup is idempotent and guarded against re-entry. A hard CPU lock-up cannot be recovered from; this is documented.

### 6.11 Extending to other chips
- Adding a chip means three steps:
  1. a `dev_*.c` with `detect / reset / silence / write / mute`;
  2. `chipmap.c` entries that bind VGM opcodes and header clocks to it;
  3. config keys.
- The engine and scheduler are chip-agnostic.
- Writes go through a per-device inline write function looked up once per command. This is a function-pointer call and costs a few cycles [A].
- First candidates on z486: SAA1099/CMS (0xBD) and MPU-401 for MT32-pi (not VGM).

---

## 7. Risks and open questions

| # | Risk / question | Mitigation / how resolved |
|---|---|---|
| R1 | Worst-case IRQ0 latency on z486 during IDE (HPS-backed) and MISTERFS I/O is unknown. **Phase 2 data (z486):** 10-20 us typical, max 156 us while loading a 539 KB VGZ from disk; no drift over 80 s. MISTERFS drives not yet measured. | Measure with an instrumented build: latch the PIT in the ISR, histogram the lateness. Phase 0 data point: one status read from 388h takes about 236 ns on z486. If the latency is large, the timeline still catches up without drift. **rc1 (z486):** the timeline does catch up after late ticks, but ticks merged while one interrupt ran longer than two ticks were lost for good (up to 0.7 % slow on a busy track, and the BIOS clock fell behind). Fixed with a per-tick time budget: a write burst is spread over ticks (`play_tick()` in `app/player.c`). |
| R2 | DPMI reflection overhead and behaviour under JEMM/EMM386 (V86 mode) versus a clean boot. | Benchmark CWSDPMI, CWSDPR0 and HDPMI32, each with and without EMM386. Document the recommended config. |
| R3 | Emulator differences in PIT mode-2 reload (scheduler B). | **Closed (Phase 3):** scheduler B is not implemented (see §6.3 decision), so this no longer applies. |
| R4 | OPL3 FPGA sounds different from a real YMF262 (envelope/rhythm details). | Out of our control. Compare against Nuked-OPL3 renders and report upstream. Phase 1 on z486: small audible differences remain with correct write delays; the user attributes them to the FPGA OPL3 (by ear, not yet compared against a render). |
| R5 | The OPL FIFO has no full flag (`o_wr_full` unconnected). | **Occurred (Phase 1, z486):** `/DELAY:NONE` lost notes in a dense track; `/DELAY:OPL3` and `/DELAY:OPL2` fixed it. The z486 default is now the OPL3 profile. **Measured (Phase 2, z486, MoonDriver OPL3 demo):** `/DELAY:IO:8,8` (≈1.9 µs per half) is the shortest that plays every note; 4,4 (≈0.95 µs) loses notes, and the OPL3 profile was intermittent because its real wait was 0.7-1.5 µs (a `pit_delay()` rounding flaw, since fixed). New `Z486` profile: 3 µs / 3 µs, PIT-timed, the default when the core is detected; **confirmed complete by ear on the core**. **Occurred again (2026-12-04, z486):** an OPL2-mode song (Abstract 64, "Error 56 - Samples are not required…") lost notes and instrument settings at random with 3/3 µs. Only the total per write mattered: 3+3 and 4+4 µs lost writes; 5+5, 3+10, 10+3 and 4+24 µs were clean. The core seems to need about 10 µs per write, at least in OPL2 mode. Z486 profile raised to 8 µs / 8 µs. The cause inside the core was not investigated. |
| R6 | Incomplete x87 on z486 versus DJGPP's startup FPU probe. | **Resolved (Phase 0):** VGMPROBE starts and runs on z486, and the FPU is reported present (docs/VERIFICATION.md). |
| R7 | LFN on MISTERFS redirector drives. | Test. Fall back to 8.3 automatically. LFN on a FAT32 drive verified on z486 (Phase 0). |
| R8 | Licensing of the z486 core repo (no LICENSE file) is irrelevant to the player, but **no RTL code may be copied**. | Noted. |
| R9 | CWSDPMI redistribution terms. | **Resolved (Phase 0):** `cwsdpmi.doc` r7 permits redistribution of the unmodified binaries without source, provided users are told where to get the source. See THIRD_PARTY.md. |
| Q1 | Should VGM files containing *non-OPL* chips alongside OPL play the OPL part only? | Proposed: yes, with a warning. |
| Q2 | Is a channel visualiser (as in VGMSlap) wanted later? | Proposed: out of scope for v1. The shadow registers make it cheap later. |
| Q3 | Should the second YMF262 in dual-OPL3 VGMs be dropped, or rejected? | Proposed: drop it with a warning. |

---

## 8. Acceptance criteria (measurable)

| ID | Criterion | Measured how |
|---|---|---|
| AC1 | Event timing error ≤ 1 tick period in scheduler A (≤ 227 µs at default) and ≤ 50 µs p99 in B, with **zero cumulative drift** over 30 min | Instrumented build logs scheduled vs actual PIT time; a 30-minute loop file checked against wall clock (RTC) to within ±1 s |
| AC2 | Timing unchanged (same histogram) while browsing a 1,000-file directory, loading a 2 MB VGZ and saving an M3U | as AC1 under scripted key input |
| AC3 | Byte-exact register write stream: the sequence of (bank, reg, val) emitted equals a reference derived from the VGM | Capture via a logging device driver (`dev_log`), compared with a Linux host-side reference tool built from the same sources |
| AC4 | ISR CPU time ≤ 5 % average and ≤ 15 % peak (1-second window) on z486 for the 95th-percentile-dense test file | Idle-loop counter versus baseline; ISR cycle cost from PIT latch deltas |
| AC5 | Resident memory ≤ 2 × track size + 1 MB | DPMI free-memory query before and after |
| AC6 | Track transition gap ≤ 50 ms (excluding the deliberate reset) with preload | Timestamped log |
| AC7 | After exit: PIT at 18.2 Hz, INT 8 restored, OPL silent with NEW=0, DOS clock within ±1 s of the RTC after a 30-minute session | Post-exit checker tool plus `TIME` versus RTC |
| AC8 | Malformed corpus (truncated, bad offsets, huge data blocks, zero loops, garbage): no hang, no crash, an error message is shown, and the playlist continues | Fuzzed file set |
| AC9 | LFN: names with spaces and long names browse, play and round-trip through M3U with DOSLFN loaded; 8.3 fallback works without it | Test matrix §9 |
| AC10 | EXE contains no post-486 opcodes | CI disassembly check |

---

## 9. Test strategy

**Environments (results always reported per environment; hardware compatibility is claimed only after testing on a real z486):**
1. Host unit tests (Linux, same C sources): header parser, dispatch lengths, loop math, M3U and path resolution, GD3 conversion, timing arithmetic, write-stream reference (AC3).
2. DOSBox-X (OPL3 emulation, fast iteration).
3. 86Box with a 486 machine and Nuked OPL (closest to real-hardware timing semantics).
4. **MiSTer z486 core**, a specific release (rbf version recorded), on FreeDOS 1.3/1.4. Tested in OSD OPL2 mode and OPL3 mode, port 388h and 220h, and CMS on and off where the build's OSD offers it.
5. Optional: real 486 + YMF262/YM3812 card (validates the delay profiles).

**Test corpus:** from vgmrips, documented in `tests/CORPUS.md` with source and hash. Coverage:
- VGM versions 1.00/1.01/1.10/1.50/1.51/1.60/1.70/1.71;
- YM3526, YM3812, dual YM3812, YMF262, and an OPL3 file using 4-op and rhythm;
- different composers and drivers (e.g. id/Apogee IMF-derived, Sierra, LucasArts iMUSE, Westwood, Japanese PC-98-era OPL3 sets);
- files with and without loops, and with and without GD3;
- long tracks (> 10 min) and the densest files in the corpus;
- VGZ and VGM versions of each.

**Specific tests:**
- **Timing:** AC1/AC2 instrumentation. A metronome test VGM (generated by tool: key-on every exact N samples) recorded from the MiSTer audio output and analysed for onset jitter on the host.
- **Write timing:** a `opl2` profile scope or logic-analyser check on real hardware only. The z486 FIFO stress test (R5).
- **Looping:** loop count 0/1/2/∞, LoopBase/LoopModifier variants, fade, and loop point at data start.
- **Transitions:** next/previous spam, end-of-playlist, repeat modes, shuffle coverage.
- **LFN matrix:** {FreeDOS without DOSLFN, FreeDOS + DOSLFN, MISTERFS drive} × {8.3 names, long names, spaces, deep paths ~250 characters, non-ASCII CP437}.
- **M3U compatibility:** playlists from Winamp/foobar2000/VLC/vgmrips packs (relative, absolute, forward slashes, BOM, CRLF).
- **Scale:** a 10,000-entry playlist, a 2,000-file directory, and 20 MB+ VGM.
- **Malformed files:** AC8 fuzz set (generated by a host tool).
- **Cleanup:** quit, Ctrl-C, Ctrl-Break, fatal load error, and a forced exception (debug key). Then run the AC7 checker.

---

## 10. Phased implementation plan

| Phase | Scope | Exit criteria |
|---|---|---|
| **0. Foundations** | Repo, Dockerised DJGPP build, Makefile, host unit-test build, CI opcode check, licence files, `tests/CORPUS.md` | Reproducible `make` from a clean container; hello-world EXE runs in DOSBox-X and on z486 (also checks R6) |
| **1. Engine MVP (CLI)** | `vgmplay-ng file.vgz`: header/GD3 parse, zlib in RAM, OPL detect/reset/silence, scheduler A, OPL2/OPL3/OPL1, loops with count, cleanup on all exits, instrumentation build | AC1 (A), AC3, AC7, AC8 in emulators; **first z486 measurements: R1, R2, R5** |
| **2. Robustness & mapping** | Progressive decode, preload slot, dual OPL2, Y8950 FM, OPL3-on-OPL2 fallback, delay profiles, z486 probe, config file | AC4, AC5, AC6 on z486 |
| **3. Timing refinement** | Scheduler B (if R3 allows), fade-out, pause via shadow, optional seek | AC1 (B) on all environments, or a documented decision to stay on A. *Result: decision to stay on A (§6.3); fade, pause and seek implemented.* |
| **4. UI** | Text-mode framework, browser with incremental scan, now-playing, LFN detection/status | AC2 on z486. *Implemented: see §6.9 notes.* |
| **5. Playlists** | Editor, M3U load/save, relative resolve, 8.3 save option, shuffle/repeat, error skipping | AC9, M3U compatibility suite. *Implemented: `lib/playlist.c` (M3U, order), UI playlist pane; see §6.8 notes.* |
| **6. Release** | Docs (install for FreeDOS and z486, config reference, licences), binary zip, performance report clearly marked as emulator or hardware | All ACs pass, with verification environment stated. *Released as 1.0.0: `docs/MANUAL.TXT`, `docs/PERFORMANCE.md` (figures and AC status by environment), PIT channel 2 stopwatch for `/STATS`; the z486 runs found lost ticks on write bursts and fade steps, both fixed (per-tick budget, TL cache); all ACs met on the z486.* |

---

## 11. Build and distribution (planned)
- `docker/Dockerfile`: Ubuntu LTS plus build-djgpp v3.4 (GCC 12.2.0) tarball with SHA-256 verified, and zlib (pinned version, tarball SHA-256).
- `make` → `VGMPNG.EXE`; `make test-host`; `make dist` → zip with EXE, `CWSDPMI.EXE`, sample config, README, LICENSES.
- Compiler, binutils and DJGPP versions are printed into a `BUILDINFO.TXT` inside the zip.
- **FreeDOS/z486 install:** copy the folder; optionally `LH DOSLFN`. Set the port in `VGMPNG.CFG`, default 388h; 220h only if it is verified to reach the OPL on your core build (CMS can claim 220h–227h). In the OSD, select OPL3 mode. Avoid EMM386 (or JEMM exclusions) per the R2 results.

---

## 12. References
- vgmrips/vgmplay-legacy @8262c68 — `VGMPlay/ChipMapper.c`, `VGMPlay/VGMPlay.c`, `VGMPlay/vgmspec171.txt`, `VGMPlay/licenses/mame_license.txt`
- MrKsoft/vgmslap @568281c — `timer.c`, `opl.c`, `vgm.c`, `playlist.c`, `LICENSE`
- adplug/adplay-dos @d7856de — `adplay.cpp`, `build.MD`, `.github/workflows/docker-adplay-build.yml`; adplug/adplug (master) — `src/vgm.cpp`, `src/realopl.cpp`, `COPYING`; adplug/gcctimer — `gcctimer.c`
- nand2mario/z486_MiSTer @c1b99f3 — `README.md`, `doc/sysctl.md`, `doc/misterfs.md`, `src/soc/sound/sound.v`, `src/soc/sound/opl3/{host_if,opl3_pkg,trick_sw_detection}.sv`, `src/soc/pit.v`, `src/soc/pit_counter.v`, `src/iobus_adapter.sv`
- z486 forum thread: https://misterfpga.org/viewtopic.php?t=10667 ; design blog: https://nand2mario.github.io/posts/2026/z486/
- Greg Taylor OPL3 FPGA: https://github.com/gtaylormb/opl3_fpga
- Yamaha YMF262 / YM3812 application manuals (register map, write timing); Intel 8254 datasheet (mode 2 reload); DPMI 0.9 specification (hardware interrupt reflection); Microsoft LFN API (INT 21h/71xxh); DJGPP libc reference (`_use_lfn`, `_go32_dpmi_*`).
