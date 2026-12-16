# Verification log

Every claim about runtime behaviour names the environment it was observed in. **"z486" means the actual MiSTer z486 core.** Results from emulators are never presented as hardware results.

Record `VGMPROBE > PROBE.TXT` output for each environment, together with:

- the core or emulator version and settings (OPL2/OPL3 mode, CMS on/off, CPU speed);
- the DOS version;
- the memory manager (none / JEMMEX / EMM386);
- the DPMI host;
- whether DOSLFN is loaded.

## Phase 0

| Date | Environment | Build | Result | Notes |
|---|---|---|---|---|
| 2026-11-30 | Linux host (Ubuntu 24.04, WSL2) | nogit | `make all test dist` pass; check486 gates A+B and self-test pass; dist zip reproducible | Local DJGPP install matching build-djgpp v3.4. Docker image and CI workflow **not run yet**. |
| 2026-11-30 | **Emulator:** DOSBox-X 2024.03.01, cputype=486, Nuked OPL, `tools/dosbox-run.sh` profiles opl3 / opl2 / opl3-lfn / none | nogit | VGMPROBE runs under CWSDPMI r7 (DPMI 0.90, V86 mode, ring 3). OPL detected as OPL3 (status 00h→C0h), OPL2 (06h→C6h), none (FFh). LFN detected only in the lfn=true profile (FAT, 255/260). PIT 10 ms wait = 11944 clocks (minimum 11932). PIT read-back after exit: mode 3. zlib self-test OK. | Port read ≈ 1.1–1.5 µs is DOSBox-X's emulated I/O cost, **not** a hardware figure. z486 signature absent (FFh), as expected. |
| 2026-11-30 | **MiSTer z486** (FreeDOS; core release, CPU speed setting and memory manager not recorded) | nogit | OPL detection correct in both OSD modes (OPL3 → OPL3, OPL2 → OPL2). Full probe in OPL3 mode, see below: all checks pass. | **Phase 0 exit criterion met.** The OSD of this core build has no CMS option, so CMS on/off and port 220h are untested. |

### z486 probe output (2026-11-30, OSD OPL3 mode, port 388h)

```
VGMPlay-NG probe 0.0.0-phase0 (build nogit)
Compiler   : GCC 12.2.0, zlib 1.3.1
CPU        : 486 or later, no CPUID
FPU        : present (not used by VGMPlay-NG)
DPMI       : 0.90, 32-bit host, V86 mode, VM supported, CPU 4, ring 3
Memory     : largest free block 253232 KB
LFN        : available (FAT32, max name 255, max path 260, flags 4006h), libc uses LFN, LFN env=(unset)
z486       : detected, SYSCTL ABI 1, speed mask FFh
OPL @388h  : OPL3 (status 00h -> C0h)
Port read  : 236.3 ns per status read (PIT-timed, incl. loop)
PIT        : 10 ms wait took 11937 clocks (expect >= 11932)
PIT restore: mode 2 -> 3 (OK, BIOS mode 3)
zlib test  : OK (0)
```

Interpretation:

- **CPU/FPU (R6):** DJGPP's startup FPU probe passes and the program runs, so R6 is resolved for this build. No CPUID, so the player must not rely on it (it does not).
- **DPMI:** CWSDPMI r7 runs. "V86 mode" was also reported under DOSBox-X without a memory manager, so the flag does **not** show whether EMM386/JEMM is loaded. Record the memory manager separately.
- **z486 signature:** present, ABI 1. The detection path works on hardware.
- **Port read:** 236 ns per `in` from 388h, including the loop around it. That is several times the 35–50 ns bus-cycle estimate from the RTL, but negligible for playback: a dense OPL tick of about 20 register writes (two `out`s each) costs roughly 10 µs. This is a status read with interrupts off, not IRQ latency, so **R1 stays open** until the Phase 1 instrumented ISR.
- **PIT:** the 10 ms wait came in 5 clocks (about 4 µs) over the minimum, so the PIT runs at the expected rate relative to the CPU, and mode 2 is honoured and restored.
- **LFN:** available on the current drive (a FAT32 drive). MISTERFS drives are still untested (R7).

## Phase 1

| Date | Environment | Build | Result | Notes |
|---|---|---|---|---|
| 2026-11-30 | Linux host | f7fe592-dirty | `make all test dist` pass. Unit tests incl. 50,000 mutated files under ASan/UBSan: no memory errors, every run terminates. Generated corpus: 20 checks against independent references pass. check486 gates A+B pass for both EXEs. | Gate B now skips switch jump tables (12 tables, 698 words). |
| 2026-11-30 | **Emulator:** DOSBox-X 2024.03.01, profile opl3 (Nuked OPL), cycles fixed 60000 | f7fe592-dirty | `VGMPNG /DUMP` output **byte-identical** to the references for OPL2LOOP.VGM/.VGZ, OPL3.VGZ, OPL3.VGM with /HW:OPL2, OPL1.VGM and METRO.VGM. | Same interpreter code as live playback; the DOS build of it agrees with the host build and with the generator. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | f7fe592-dirty | `VGMPNG /STATS /L:2 METRO.VGM`: music timeline 20.000 s, timer 20.000 s, RTC 20 s (±1). 88,058 ticks at divisor 271, 364 passed to the BIOS (= 88,058 × 271 / 65,536). ISR load 1.48 %. Entry latency < 5 µs for 99.98 % of ticks, max 13 µs. | AC1 (A) and the AC7 clock part in the emulator. Emulator timing says nothing about z486 latency (R1). |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | f7fe592-dirty | /HZ:18000 with OPL2 write delays: 3.271 s timeline = 3.271 s timer, ISR load 6.1 %. | Exercises PIT-timed write delays inside the ISR. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | f7fe592-dirty | 12 malformed files + 1 missing file: each reports an error or plays what is valid, playback continues with the next file, exit code 1, no hang. | AC8 in the emulator. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl2 and none | f7fe592-dirty | OPL2 detected: OPL3 file plays bank 0, "24 port-1 writes dropped". No OPL: clear error, exit code 1. | |
| 2026-11-30 | **Emulator:** DOSBox-X | f7fe592-dirty | VGMPROBE run after each VGMPNG run reports "PIT start: mode 3 (BIOS default)". | AC7 (PIT) in the emulator. |
| — | **Emulator:** not tested | — | Esc / Q / N keys, Ctrl-C, Ctrl-Break, CPU-exception exit path (Esc and Ctrl-C since confirmed on z486). | Headless DOSBox-X has no keyboard input. To be tested interactively. |
| 2026-11-30 | **MiSTer z486** (FreeDOS) | f7fe592-dirty | Esc and Ctrl-C during playback: work (user). Listening: `laama.vgz` (abstract64) sounds good; `moondr~1.vgz` (naruto) has **missing notes**. | Follow-up: with `/DELAY:OPL3` and `/DELAY:OPL2` it plays better (user), so writes are lost without delays (**R5 occurred**). Default on z486 changed to the OPL3 profile. METRO /STATS run still to do. Remaining differences judged by the user to come from the core's FPGA OPL3 (R4), not the player; overall the music "sounds pretty good". |
| — | **MiSTer z486** | — | not yet tested | METRO.VGM with /STATS (R1, AC1). Disk activity during playback is not possible with the CLI player; deferred to Phase 2 (progressive loading) / Phase 4 (UI). |

`/STATS` latency is measured from the PIT counter at ISR entry. An interrupt delayed by more than one tick period (227 µs at the default rate) cannot be seen this way; it shows up as the music timeline running behind the RTC.

## Phase 2

| Date | Environment | Build | Result | Notes |
|---|---|---|---|---|
| 2026-11-30 | Linux host | 772a972-dirty | `make all test dist` pass. New unit tests: chip map (OPL3 on OPL2), progressive execution (byte-by-byte delivery gives the same writes and time as a full load), chunked loader (1-byte to 64-byte steps, wrong ISIZE both ways, truncation, empty and missing files). Fuzz now also starts with partly loaded data. Corpus: 27 checks pass. | New corpus files: dual2, dual3, y8950, long. |
| 2026-11-30 | **Emulator:** DOSBox-X 2024.03.01, opl3 | 772a972-dirty | `/DUMP` byte-identical to the references for DUAL2.VGM/.VGZ, DUAL2 with /HW:OPL2, DUAL3 (OPL3 and OPL2), Y8950, OPL2LOOP.VGZ, OPL3 with /HW:OPL2, OPL1. | Includes the new chip map in the DOS build. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | 772a972-dirty | Session of 4 short tracks with /STATS: gap between tracks 10-11 ms, of which the deliberate OPL reset is 9-10 ms. | AC6 (≤ 50 ms excluding the reset) in the emulator. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | 772a972-dirty | LONG.VGZ (539 KB -> 990 KB) with /TIME:20: playback started before the file was fully unpacked (tags printed later), 0 underruns, ISR load 1.97 %, then METRO.VGM preloaded and played. Session: music 40.000 s, timer 40.060 s, RTC 40 s. Memory: 967 KB for the tracks. | Progressive loading and preloading work; AC5 (≤ 2 x track + 1 MB) in the emulator. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | 772a972-dirty | Config file: `pan = centre` takes effect ("two chips on one OPL3, centred"); an unknown key gives "line 1: invalid setting" and exit code 2; the shipped sample VGMPNG.CFG loads without errors. | |
| 2026-11-30 | **Emulator:** DOSBox-X | 772a972-dirty | Found and fixed: DOSBox-X can return 0 from a mode-2 PIT read at the reload instant; /STATS treated it as 65536 and reported a 354 ms latency. A count of 0 or above the period is now taken as "just reloaded". | Affected only the statistics and pit_delay() rounding, not playback timing. |
| 2026-11-30 | **MiSTer z486** | 772a972-dirty | LONG.VGZ: "no output at all" (user). `moondr~1.vgz`: missing notes again with the default (OPL3) delay. | LONG.VGZ as generated never keyed a note on, so it was silent by design (test-file flaw, fixed: now audible). Moondr: OPL3 delay probably still too short on the core; comparison with /DELAY:OPL2 and /DELAY:IO pending. |
| 2026-11-30 | **MiSTer z486** | 772a972-dirty | `moondr~1.vgz` = "MoonDriver for OPL3 DEMO 001" (naruto, ripped by MrKsoft): VGM 1.51, single YMF262, OPL3 native mapping. Complete with `/DELAY:OPL2`; shortest complete setting `/DELAY:IO:8,8` (≈1.9 µs per half); 4,4 loses notes; `/DELAY:OPL3` was complete in one run but the default (also OPL3) missed notes in another (user). | R5 quantified. The OPL3 result varies because `pit_delay(1)` actually waited 0.7-1.5 µs (the first counted PIT decrement can follow the start immediately), right at the core's limit. Fixed: `pit_delay(n)` now waits at least n full clocks. New default on the core: `Z486` profile, 3 µs / 3 µs (PIT). To confirm by ear with the new build. |
| 2026-11-30 | **MiSTer z486** | 772a972-dirty (Z486 profile, fixed pit_delay) | `moondr~1.vgz` with no options ("write delays z486 (3/3 us)"): **complete** (user). | **R5 resolved** for this build. |
| 2026-11-30 | **MiSTer z486** | 772a972-dirty | `VGMPNG /STATS /L:1 METRO.VGM DUAL2.VGM OPL2LOOP.VGZ` (user, GAP.TXT): **gap between tracks 21 ms, of which the OPL reset 19 ms** (twice). DUAL2 mapped "chip 1 left / chip 2 right", 3 chip-2 writes dropped as expected. Latency 10-20 us typical, max 148 us; ISR load 0.85-0.96 %. Session: music 12.135 s, timer 12.229 s, RTC 12 s. | **AC6 met on z486** (2 ms excluding the reset; limit 50 ms). The reset itself takes 19 ms with the Z486 write delays (~500 writes). Stereo split of a real dual-OPL2 track: see next row. |
| 2026-11-30 | **MiSTer z486** | 772a972-dirty | Real dual-OPL2 track "That Funky Beat" (Ygor, freely available): "sounds really good" (user). | Dual YM3812 on one OPL3 with the left/right split confirmed by ear. |
| — | **MiSTer z486** | — | Y8950 playback not tested on the core, by choice (user). | The player maps the Y8950's FM part onto the OPL3, so this would test the mapping, not core support for a Y8950. Verified on the host and in DOSBox-X only. |
| 2026-11-30 | Linux host + **Emulator:** DOSBox-X | 772a972-dirty | `MoonDriver for OPL3 DEMO 001.vgz` analysed: 20,928 writes, 3,777 write instants, frames ~706 samples apart, 175 bursts of 20+ writes, largest 198. DOS `/DUMP /L:2` is byte-identical to the host dump (41,600 lines). | AC3 on a real file. The bursts explain why too-short delays lose notes on the core; at the Z486 profile the 198-write burst keeps the ISR busy for about 1.5 ms, which the timeline absorbs (it catches up without drift). |
| 2026-11-30 | **MiSTer z486** | 772a972-dirty | `VGMPNG /STATS /TIME:60 LONG.VGZ METRO.VGM` (user, P2.TXT). LONG.VGZ (539 KB -> 990 KB, loading while playing): ISR entry latency 10-20 us for 99.7 % of 264,101 ticks, max 156 us (36 ticks > 50 us, during loading); ISR time max 200 us; **average ISR load 1.91 %**; **0 underruns**; tracks 967 KB in memory. METRO.VGM: latency 10-20 us for all 88,058 ticks, load 0.85 %. **Session: music 80.000 s, timer 80.156 s, RTC 80 s (+-1).** | First hardware timing data. **R1:** worst latency (156 us) stays below one tick (227 us) while loading from disk. **AC1 (A):** no drift against the RTC over 80 s. **AC4:** 1.9 % average on a busy track (limit 5 %). **AC5:** met. Baseline IRQ entry cost on the core is about 10-20 us (no tick under 10 us). AC6 (gap) not measured: the first track ended by the time limit. |
| — | **MiSTer z486** | — | not yet tested | To do: dual-OPL2 music by ear (stereo split), `VGMPNG /STATS /TIME:60 TESTS\LONG.VGZ` (AC4 ISR load, AC5 memory), a multi-file session with /STATS (AC6 gap), METRO.VGM drift vs RTC (AC1), and `/DELAY:IO:a,d` on the track that lost notes, to find the smallest safe delay (R5). |

**Limit of the /STATS latency and ISR-time figures:** both are read from PIT channel 0, whose count restarts every tick, so neither can exceed one tick (227 µs at the default rate); a value near 226 µs means "one tick or more". On the z486 this is reached by bursts of register writes: at the Z486 delay of ~7.6 µs per write, 30 simultaneous writes take ~226 µs (laama.vgz: latency max 226 µs, ISR max 226 µs, load 1.72 %, sounds good; user, 2026-11-30). Bursts delay the following ticks; the timeline catches up as long as no tick is lost (correction from Phase 6: bursts longer than two ticks did lose ticks, and with them time; see the Phase 6 rows). A free-running PIT channel 2 stopwatch would remove the limit (not implemented; the user chose to continue with Phase 5).

The music time printed by /STATS counts a wait as played when it starts, so it can lead the timer by up to one wait (for example 17 ms for a 1/60 s frame).

## Phase 3

| Date | Environment | Build | Result | Notes |
|---|---|---|---|---|
| 2026-11-30 | Linux host | e876abc-dirty | `make all test dist` pass, incl. new carrier tests (2-op FM/additive, rhythm, all four OPL3 4-op connections, bank 1, NEW off) and TL saturation. | |
| 2026-11-30 | Linux host | e876abc-dirty | Scheduler A quantisation on MoonDriver OPL3 DEMO 001 (3,777 write instants, 4,403 Hz): events late by 112 µs on average, 226 µs at most; spacing between consecutive events off by -221..+204 µs on ~16 ms frames. | Basis for the decision to stay on scheduler A (ARCHITECTURE.md §6.3). |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | e876abc-dirty | Fade: METRO.VGM /L:1 /FADE:3 ends at 13.000 s (10 s + 3 s). `/START:6` with the default 5 s fade plays 6 -> 15 s in 8.99 s of timer time. `/START` past the end of a track without a loop, or past the end of the fade, ends the track at once. LONG.VGZ /START:4 /TIME:8 plays 4 -> 8 s (timer 3.98 s). PIT in BIOS mode afterwards. | Seek is exercised through `/START`; the fade is audible only on real hardware. |
| — | **Emulator:** not tested | — | Space (pause) and Left/Right (seek) keys. | Headless DOSBox-X has no keyboard input; confirmed on the z486 instead. |
| 2026-11-30 | **MiSTer z486** | e876abc-dirty | Fade-out at the end of a looped track, Space pause/resume and Left/Right seek: all good (user). | Phase 3 features confirmed on the core, including the keys that headless DOSBox-X could not test. |

## Phase 4

| Date | Environment | Build | Result | Notes |
|---|---|---|---|---|
| 2026-11-30 | Linux host | b61470f-dirty | `make all test dist` pass; new tests for paths (join, parent, root, display, extension, natural order) and the browser list (sort order, next/previous file, 3,000 entries). | |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | b61470f-dirty | CLI regression after moving playback into `player.c`: `/DUMP` byte-identical to the references (DUAL2.VGZ, OPL3, OPL3 /HW:OPL2, Y8950); 3-track session with /STATS: gap 20 ms of which OPL reset 19 ms, session music 18.138 s = timer 18.157 s = RTC 18 s; malformed files reported and skipped, exit code 1; /START + /TIME on LONG.VGZ correct. | |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3-lfn (`lfn=true`), keys sent with DOSBox-X `AUTOTYPE` | b61470f-dirty | UI: listing of a folder with a long-named subfolder and files ("Sub Folder", "Track 2 metro.vgm", "Track 10 long name.vgm"), natural order (2 before 10), drives listed; Enter opens the folder and plays; playback continues to the next file and shows "End of the directory"; Esc quits and restores the DOS screen; title shows "LFN C: on (FAT)". Session timer 30.4 s = RTC 30 s. | Screen checked through the test option `/SCRDUMP:file`. Pause/seek key timing could not be judged from the headless run. |
| 2026-11-30 | **MiSTer z486** | b61470f-dirty | First UI build: Enter did nothing ("Select a file and press Enter" stayed), arrows worked (user). Fixed: the browser accepted only key code 0Dh; it now also accepts 0Ah, 11Ch (BIOS reporting Enter with AL=E0h, which DJGPP `getkey()` turns into 100h + scan code) and 1E0h, and shows the code of unused keys. With the fix: **Enter plays** (user). | Which code the core's BIOS sends was not recorded. Also fixed while investigating: Enter during a folder scan is no longer silently ignored, the selection survives the final sort, and the reason a file could not be played stays on the message line. |
| 2026-11-30 | **MiSTer z486** | b61470f-dirty | UI keys (Space, Left/Right, N/P, S, Backspace, Esc with screen restore): good. Long file names on the FAT32 drive: shown and played. **AC2:** with /STATS, timing stayed good while browsing and while a large VGZ loaded (user). | **Phase 4 exit criterion met on z486.** Remark: long titles and file names were cut off at the panel edge (addressed next). |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3-lfn | b61470f-dirty | Long names: the selected browser entry and now-playing fields that do not fit scroll (hold 2 s, 5 characters/s, hold 2 s, restart); other long browser entries end in a `»` marker. Screen dumps show the scrolled end of a 69-character name. | Confirmed on the z486: "works perfectly" (user). |

## Phase 5

| Date | Environment | Build | Result | Notes |
|---|---|---|---|---|
| 2026-11-30 | Linux host | 686b427-dirty | `make all test dist` pass. M3U compatibility suite: Winamp style (CR LF, #EXTINF), foobar2000 style (absolute paths with drive), UTF-8 BOM with LF, forward slashes and `..`, drive-root paths, URLs skipped, going above the root, empty and comment-only files, an over-long line; write -> read round trip; editing; 10,000 entries; shuffle (every entry once per round, chosen entry first, no immediate repeat across rounds) and repeat off/all/one. | Two bugs found by these tests and fixed: `path_normalize` overran its string when the last component was copied in place, and handled `../..` wrongly. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | 686b427-dirty | CLI with an M3U containing a relative name, `..\`, an absolute `C:\` path, a drive-root `\` path, a missing file and a URL: four files played, the missing file reported, the URL skipped. | |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3-lfn, keys by `AUTOTYPE` | 686b427-dirty | UI: three long-named files added with Ins, played from the playlist through to the third, saved with F2 as `my list.m3u` (relative long names, CR LF), file appeared in the browser; second run: Enter on the M3U loads it, F/R set shuffle and repeat one, F2 with `/M3USHORT` saved `short.m3u` with 8.3 paths (`FIRSTL~1.VGM`), F8 + Y cleared the list. | |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 (`lfn=false`) | 686b427-dirty | The 8.3 playlist saved with LFN on plays all three files with LFN off. | **AC9** in the emulator (long names round trip with LFN; 8.3 fallback without). |
| 2026-11-30 | **MiSTer z486** | 686b427-dirty | Playlist building, editing, saving, loading, shuffle and repeat: "everything works" (user). | Phase 5 confirmed on the core. M3U from another program and the 8.3 save option without DOSLFN not separately reported. |

DOSBox-X did not always exit on SIGTERM when the 60-second limit was reached; `tools/dosbox-run.sh` now kills it 5 s later (`timeout -k 5`), and `DOSBOX_TIMEOUT` sets the limit.

## Phase 6 (release 1.0.0)

The builds below are the release candidate (version string 1.0.0-rc1) at successive stages; 1.0.0 is the last of them with only the version number changed.

| Date | Environment | Build | Result | Notes |
|---|---|---|---|---|
| 2026-11-30 | Linux host | b32e40c-dirty | `make all test dist` pass (2,087,675 unit checks, 27 corpus checks, both 486 gates). | Gate B: zlib's `z_errmsg` pointer table added to the data allowlist after the new code moved its addresses into a pattern that decodes as MMX. |
| 2026-11-30 | GitHub Actions (ubuntu-24.04, Docker toolchain) | e2ab2eb, b32e40c | **Pass**, including the second clean build giving an identical zip. | First confirmation of the CI workflow (AC10 in CI). |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | b32e40c-dirty | `/STATS` with the new PIT channel 2 stopwatch: channel 2 found. LONG.VGZ 15 s: ISR time max 4,189 µs (previously shown as at most 226 µs), average 4.23 %, peak 4.55 %, 17 lost ticks. METRO.VGM alone (no fade): 0 lost, music 10.000 s = timer 10.000 s. METRO with its 5 s fade after LONG.VGZ: 63 lost ticks, latency 200-500 µs each. | The fade loses about one tick per fade step in the emulator (each step rewrites all carriers; 0.4-0.6 ms of emulated I/O). About 14 ms over a fade; inaudible. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3, keys by `AUTOTYPE` | b32e40c-dirty | **AC2:** `TESTS\MKBIG.BAT` created 1,000 files; the UI browsed that folder (open, PgDn, End, Home, back, reopen) while LONG.VGZ played: ISR max, peak load (4.55 %) and lost ticks (17) the same as playing alone; the session ran 130 s with music continuous. | |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | b32e40c-dirty | VGMPROBE's new clock line: "DOS behind RTC by 0.06 s". VGMPROBE now shows the program version (was a fixed 0.0.0-phase0). | For the AC7 check after a 30-minute session. |
| 2026-11-30 | **MiSTer z486** | b32e40c-dirty | `VGMPNG /STATS /L:180 /FADE:0 TESTS\METRO.VGM`, then `VGMPROBE` (user, LONGRUN.TXT): 30:00 played; **music 1800.000 s, timer 1800.000 s, RTC 1800 s**; PIT ch2 stopwatch works on the core; 0 lost ticks; latency 10-20 µs for all but 1 of 7,925,193 ticks (max 72 µs); ISR max 258 µs; load 1.73 % average, 1.76 % peak. Probe afterwards: "PIT start: mode 3"; **DOS clock 6.94 s behind the RTC**. | **AC1 met for a 30-minute session** (no drift). AC7: PIT restored; the DOS clock lag was not caused by this run (no lost ticks, every BIOS tick passed on) and is probably left from earlier sessions with busy tracks; see next row. |
| 2026-11-30 | **MiSTer z486** | b32e40c-dirty | `VGMPNG /STATS TESTS\LONG.VGZ MOONDR~1.VGZ LAAMAA~1.VGZ` (user, BUSY.TXT): ISR time max 4.16 / 3.48 / 2.37 ms; average load 3.69 / 2.11 / 4.22 %; peak 4.25 / 3.63 / 4.78 %; **lost ticks 39 / 534 / 4,836**; gaps 21 ms (reset 19 ms); 0 underruns. Session timer 674.137 s vs RTC 675 s. | **AC4 met** (≤ 5 % average, ≤ 15 % peak). **Found: lost ticks.** Bursts that held the interrupt for more than two ticks made the interrupt controller merge ticks; each lost tick delays the music for good (laama 1.1 s, 0.7 % slow) and the BIOS clock too. The 5,409 lost ticks (1.23 s) account for the timer-RTC difference. Fixed: per-tick time budget (next row). |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | b32e40c-dirty + tick budget | `/STATS /TIME:30 LONG.VGZ MOON.VGZ`: 0 lost ticks (LONG.VGZ was 17), ISR time max 158 µs (was 4,189 µs), peak load 6.2 % / 4.5 %; session music 60.031 s, timer 60.078 s, RTC 60 s. Host tests and corpus unchanged (the register stream does not depend on timing). | To confirm on the z486, including by ear. |
| 2026-11-30 | **MiSTer z486** | b32e40c-dirty + tick budget (PIT read every tick) | `VGMPROBE`, `VGMPNG /STATS /TIME:60 TESTS\LONG.VGZ MOONDR~1.VGZ LAAMAA~1.VGZ`, `VGMPROBE` (user): **lost ticks: MoonDriver 0 (was 534), laama 0 (was 4,836)**, LONG.VGZ 3; ISR time max 170-178 µs (was up to 4.16 ms); average load 2.84 / 4.60 / 4.99 %, peak 3.48 / 5.22 / 5.67 %; session music 180.069 s, timer 180.161 s, RTC 180 s. DOS clock 8.70 s -> 8.86 s behind the RTC across the session. | **Fix confirmed on the core; AC1 and AC7 met.** LONG.VGZ's 3 lost ticks coincide with a single 733 µs late entry while the file loaded, when our ISR was short (max 178 µs): interrupts were held off elsewhere (disk), not by the player. Not yet reported: listening. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | b32e40c-dirty + budget, PIT read only in bursts | LONG.VGZ / MoonDriver / METRO 30 s each: lost 0 / 0 / 63 (METRO: the fade, ~0.6 ms per step in the emulator); average load 4.33 / 2.57 / 2.45 % (LONG.VGZ and MoonDriver were 5.81 / 4.05 % with the PIT read every tick). | |
| 2026-11-30 | **MiSTer z486** | b32e40c-dirty + budget v2 (PIT read only in bursts) | Busy tracks, 60 s each (user, BUSY3.TXT): lost ticks 3 / 0 / 0 (LONG.VGZ / MoonDriver / laama), ISR max 167-176 µs, average load 3.86 / 2.11 / 4.23 %, peak 4.49 / 2.73 / 4.91 %; session music 180.069 s, timer 180.160 s, RTC 180 s. METRO with its 5 s fade (FADE.TXT): **63 lost ticks, ISR max 632 µs** at latency 200-500 µs each. | v2 confirmed (laama 4.99 % -> 4.23 %). Fade steps lose a tick each on the core too: a step rewrote all 36 TL registers (~17 µs per write with the Z486 delays). Fixed next row. |
| 2026-11-30 | **Emulator:** DOSBox-X, opl3 | b32e40c-dirty + fade spread | TL values last sent are cached; a fade step writes only changed carriers, at most 6 per tick. METRO /L:1 fade: 0 lost (was 63), ISR max 219 µs. MoonDriver /START:205 (last 10 s + fade): 0 lost (was 10), ISR max 269 µs. Seek alone (/START:205 /FADE:0): 0 lost. | To confirm on the z486, by ear. |
| 2026-11-30 | **MiSTer z486** | b32e40c-dirty + fade spread | `VGMPNG /STATS /L:1 TESTS\METRO.VGM` and `/START:205 MOONDR~1.VGZ` (user, FADE2.TXT): **0 lost ticks in both fades** (METRO was 63); ISR max 166 / 286 µs; latency all under 100 µs; load 2.24 / 2.78 %, peak 2.81 / 3.70 %. | Fade fix confirmed on the core. By ear: the fade is smooth and ends in silence; pause and resume during a fade work (user). |
| 2026-12-03 | **Emulator:** DOSBox-X, opl3 | v1.0.2-2-g2bd7165-dirty (shorter reset) | `/STATS /L:1 /FADE:0 /TIME:4 MOON OPL3 METRO OPL2LOOP MOON DUAL2`: **gap 7 ms, of which the OPL reset 6-7 ms**; the same session with 1.0.2: gap 20 ms, reset 19 ms. 0 lost ticks. New host test `opl` (simulated chip with NEW-bit aliasing): after random tracks, fades, pauses, stops, seeks and bank-1 writes with NEW = 0, the reset always leaves the full reset state, never lowers a TL below 3Fh, and clears release rates only after the 5 ms wait. | Measured on the z486 in the next row. |
| 2026-12-03 | **MiSTer z486** | v1.0.2-2-g2bd7165-dirty (shorter reset) | `VGMPNG /STATS /L:1 METRO.VGM DUAL2.VGM OPL2LOOP.VGZ > GAP2.TXT` (user): **gap 8 / 9 ms, of which the OPL reset 6 / 7 ms** (1.0.2: 21 ms, reset 19 ms). 0 lost ticks; session music 27.145 s, timer 27.156 s, RTC 27 s. A run with output to the screen showed a 36 ms gap with a 7 ms reset: the rest is screen output. | AC6 met with margin. Track changes clean by ear (user). |
| 2026-12-04 | **MiSTer z486** | v1.0.2-3-g1301ff5 | "Error 56 - Samples are not required to play this module silly xD.vgz" (Abstract 64, Scream Tracker 3, YM3812, OPL2 mode): with the default z486 delays (3/3 µs) **notes go missing and an instrument sounds wrong, at random** (also in 1.0.2). By ear (user): `/DELAY:3,3` and `/DELAY:4,4` bad; `/DELAY:5,5`, `/DELAY:3,10`, `/DELAY:10,3` and `/DELAY:OPL2` (4/24 µs) clean. Same register stream every run (DOSBox-X: 1:49, 0 lost ticks). | Writes lost inside the core (R5): it needs about 10 µs per write. Z486 profile raised to 8/8 µs; **confirmed clean by ear on the z486 with no options** (user). |
| 2026-12-05 | **MiSTer z486** | v1.0.2-4-g49661a7-dirty (new UI) | 80x50 screen with framed panels, browser and player view with channel meters: "overall look and feel excellent" (user). Follow-up changes (empty panel until a track plays, buttons Help / Toggle player / Playlist / Quit, help screen, shuffle and repeat in the player view): "looks very good" (user). DOSBox-X: both views in 80x50 and 80x25 checked from screen dumps; MoonDriver in the player view with /STATS: 0 lost ticks, load 2.58 %, peak 3.07 %. | Released as 1.0.3. |
| 2026-12-05 | **Emulator:** DOSBox-X, opl3 | v1.0.3-dirty | Reported on the z486 (user): names in "Up next" shifted right. Cause: numbers padded to 3 digits, so 1000+ pushed the name one column. Now padded to the width of the largest number (playlist panel too). Folder of 1,005 files: numbers 1001-1005 and their names line up. | Released as 1.0.4. |
| 2026-12-05 | **Emulator:** DOSBox-X, opl3 | v1.0.4-dirty | Reported on the z486 (user, photo): "Track 1007/" cut off at the right edge of "Now playing". The right column now has 9 places per value (was 5), the middle column 15 (was 18); progress bar 60 wide. Folder of 1,005 files: "Track 1001/1005" fits in 80x50 and 80x25. | Released as 1.0.5. |
| 2026-12-09 | **MiSTer z486** | v1.0.5-1-g55a79dc-dirty | "Now playing": Format (VGM version, gzip) in place of File, chip clock in Hz. DOSBox-X: OPL2, OPL3, dual OPL2, OPL1 and Y8950 in 80x50 and 80x25 checked from screen dumps; every chip line fits in 28 places. Works on the z486 (user). | Released as 1.0.6. |
| 2026-12-11 | **Emulator:** DOSBox-X, opl3 and opl3-lfn | v1.0.5-2-ga447ef0-dirty | Reported on the z486 (user): going up out of `FADE` put the cursor at the top, out of `ACat` it stayed on the folder. Cause: `_fixpath` lowercases all-capitals 8.3 names, and the folder name was compared case-sensitively. Reproduced with and without LFN; after the fix the cursor stays on `FADE`. | Released as 1.0.6. |

## Real hardware: Pentium III with a Sound Blaster 16

Environment (VGMPlay-NG 1.0.0): Pentium III 600 (CPUID family 6 model 8 stepping 3), Sound Blaster 16 **CT2940** (ISA) with a Yamaha **YMF289B** (OPL3-L, the low-power OPL3, register-compatible with the YMF262), FreeDOS (kernel 2043), **JEMMEX** loaded, CWSDPMI r7, LFN available (FAT32). OPL3 detected at 388h; default write delays OPL3 (about 1 µs per half, PIT-timed). Version 1.0.0.

| Date | Test | Result | Notes |
|---|---|---|---|
| 2026-12-01 | `VGMPROBE` | OPL3 (status 00h -> C0h); port read 1,416 ns (ISA bus); PIT 10 ms = 11,940 clocks; PIT start mode 3; DOS clock 0.99 s behind the RTC; z486 not detected. | First run under a memory manager (JEMMEX, V86 mode): starts and runs. |
| 2026-12-01 | `VGMPNG /STATS /L:6 TESTS\METRO.VGM` | 1:05 played; **0 lost ticks**; latency < 5 µs for 96.7 % of ticks, max 25 µs; ISR max 182 µs; load 1.44 %, peak 1.51 %; music 65.000 s, timer 64.990 s, RTC 65 s. | AC1 (short run) on real hardware. |
| 2026-12-01 | `VGMPNG /STATS /TIME:60 LONG.VGZ MOONDR~1.VGZ LAAMAA~1.VGZ` | ISR max 200-206 µs; average load 3.20 / 1.73 / 3.52 %, peak 3.48 / 2.12 / 4.09 %; **lost ticks 72 / 37 / 0**; session music 180.069 s, timer 180.058 s, RTC 180 s. | The lost ticks come with entry latencies of 200-500 µs while our ISR was short, during file loading only: LONG.VGZ loads itself and MoonDriver, laama loads during MoonDriver, nothing loads during laama. About one lost tick per 4 KB read: the disk BIOS (or JEMMEX) holds interrupts off for ~400 µs per read. 16 ms in total; inaudible. Not caused by the player. |
| 2026-12-01 | Listening | Everything plays correctly, including stereo OPL (user). | Default OPL3 write delays complete on the YMF289B; no `/DELAY` needed. A YMF262 and a YM3812 (OPL2, which needs the longer OPL2 delays) are still untested. |
| 2026-12-01 | Ctrl-Break (1.0.1) | **Failed:** during playback in the screen player, DJGPP printed "Exiting due to signal SIGINT, Control-Break Pressed" with a register dump, and the player's screen stayed up (music stopped). | SIGINT was handled as a fatal signal: cleanup, then DJGPP's default handler. Fixed: the first SIGINT only requests a quit, which the front ends take like Esc; an ordinary Ctrl-C key (code 3) quits too; a second SIGINT still forces the exit. |
| 2026-12-01 | Ctrl-Break and Ctrl-C (fixed build), screen player and command line | Clean DOS screen, music silent; VGMPROBE afterwards "PIT start: mode 3" (user). | |

### MiSTer z486: Ctrl-C (fixed build)

| Date | Test | Result | Notes |
|---|---|---|---|
| 2026-12-01 | Ctrl-C during playback, screen player and command line | Clean DOS screen, music silent; VGMPROBE afterwards "PIT start: mode 3" (user). | 1.0.0 also left a clean screen on Ctrl-C here (route not determined). Ctrl-Break could not be produced on the core's keyboard. |

## MiSTer ao486 core

Environment (VGMPlay-NG 1.0.2): MiSTer ao486 core (core version not recorded), CPUID GenuineIntel family 4 model 5 stepping 11, **no FPU**, CWSDPMI r7, DOS and memory manager not recorded, LFN available (FAT). OPL3 detected at 388h; default write delays OPL3 (the z486 profile is not used: no z486 signature).

| Date | Test | Result | Notes |
|---|---|---|---|
| 2026-12-01 | `VGMPROBE` | FPU none; OPL3 (status 00h -> C0h); port read 200 ns; PIT 10 ms = 11,940 clocks; PIT start mode 3; DOS clock 1.44 s behind the RTC; largest free block 138,480 KB. | **First run without an FPU: VGMPROBE and VGMPNG start and run** (no FPU instruction is executed). |
| 2026-12-01 | `VGMPNG /STATS /L:1 TESTS\METRO.VGM` | 0:15 with fade; 0 lost ticks; latency 5-10 µs for all but 1 tick; ISR max 229 µs; load 3.66 %, peak 4.32 %; music 15.000 s, timer 14.990 s, RTC 15 s. | Higher load than on the z486 (slower CPU, longer per-write cost). |
| 2026-12-01 | `VGMPNG /STATS /TIME:60 MOONDR~1.VGZ LAAMAA~1.VGZ` | MoonDriver: ISR max 176 µs, load 3.66 % / peak 4.08 %, **148 lost ticks, 5 entries >= 500 µs, max 17.6 ms late**. Laama: ISR max 167 µs, load 5.83 % / peak 6.51 %, 0 lost. Session music 120.069 s, timer 120.154 s, RTC 120 s. | The lost ticks fall while laama (154 KB) loads from drive D: during MoonDriver; our ISR stays short, so the core's disk emulation holds interrupts off for up to ~17 ms per stall (P3: ~0.4 ms, z486: ~0.7 ms). About 34 ms in total. Listening not yet reported. |
| 2026-12-01 | `VGMPNG /STATS MOONDR~1.VGZ` (whole track, 3:40 with fade; no other file loading) | **1 lost tick**; latency max 253 µs; ISR max 349 µs; load 3.72 %, peak 5.19 %; music 220.143 s, timer 220.238 s, RTC 220 s. **Sounds good** (user). | Confirms that the 148 lost ticks above came from loading the next file. With the default OPL3 delays the ao486's OPL plays MoonDriver completely. |
