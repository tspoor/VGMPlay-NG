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

**Limit of the /STATS latency and ISR-time figures:** both are read from PIT channel 0, whose count restarts every tick, so neither can exceed one tick (227 µs at the default rate); a value near 226 µs means "one tick or more". On the z486 this is reached by bursts of register writes: at the Z486 delay of ~7.6 µs per write, 30 simultaneous writes take ~226 µs (laama.vgz: latency max 226 µs, ISR max 226 µs, load 1.72 %, sounds good; user, 2026-11-30). Bursts delay the following ticks but cause no drift, because the timeline catches up. A free-running PIT channel 2 stopwatch would remove the limit (not implemented; the user chose to continue with Phase 5).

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
