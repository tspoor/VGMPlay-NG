# Performance report and acceptance status

Version 1.0.0 (measured with release candidate builds of the same code line; the 1.0.0 code is the "current" build below). Every figure names the environment it was measured in:

- **z486**: the MiSTer z486 core on FreeDOS. These are the only hardware results.
- **DOSBox-X**: DOSBox-X 2024.03.01, `cputype=486`, `cycles=fixed 60000`, Nuked OPL3. Emulator timing (I/O cost, interrupt delivery, ticks lost during long bursts) does **not** predict the core's behaviour.
- **Host**: Linux unit tests and tools, built from the same C sources.

The details and dates of each measurement are in [VERIFICATION.md](VERIFICATION.md).

## Figures

### Timer and interrupt (scheduler A, 4,403 Hz, divisor 271)

Builds measured: **rc1** ran a write burst to its end inside one interrupt. **rc1 + budget** spreads bursts over ticks, reading the PIT every tick. **rc1 + budget v2** reads the PIT only during bursts (z486 figures in the text below the table). **Current** (= 1.0.0) also spreads fade steps over ticks; its z486 fade figures are under "Fade steps", the table shows DOSBox-X.

| Figure | z486, rc1 | z486, rc1 + budget (60 s per track) | DOSBox-X, current (30 s per track) |
|---|---|---|---|
| ISR entry latency, typical | 10-20 µs (all but ~0.1 % of ticks in every run) | 10-20 µs (99.8 %) | < 5 µs |
| ISR entry latency, max | METRO 72 µs; busy tracks 2.2-4.0 ms (behind a long burst) | LONG.VGZ 733 µs (once, while loading; not our ISR), MoonDriver 109 µs, laama 26 µs | LONG.VGZ 205 µs, MoonDriver 6 µs |
| ISR time, max | METRO 258 µs; LONG.VGZ 4.16 ms, MoonDriver 3.48 ms, laama 2.37 ms | 170-178 µs | 155 µs |
| Average ISR load (with /STATS) | METRO 1.73 %, MoonDriver 2.11 %, LONG.VGZ 3.69 %, laama 4.22 % | MoonDriver 2.84 %, LONG.VGZ 4.60 %, laama 4.99 % | LONG.VGZ 4.33 % (5.81 % with the PIT read every tick), MoonDriver 2.57 % (4.05 %) |
| Busiest 1-second load | METRO 1.76 %, MoonDriver 3.63 %, LONG.VGZ 4.25 %, laama 4.78 % | MoonDriver 3.48 %, LONG.VGZ 5.22 %, laama 5.67 % | LONG.VGZ 4.70 %, MoonDriver 3.04 % |
| Lost ticks | METRO 0 in 30 min; LONG.VGZ 39, MoonDriver 534, **laama 4,836 (1.1 s)** | MoonDriver 0, laama 0, LONG.VGZ 3 (the 733 µs late entry while loading) | 0 |
| Music vs RTC | METRO: 1800.000 s music = 1800.000 s timer, RTC 1800 s. Busy session: timer 674.1 s, RTC 675 s (the lost ticks) | session: music 180.069 s, timer 180.161 s, RTC 180 s | no drift |

**Lost ticks (found with the new stopwatch, z486).** When one interrupt runs for longer than two ticks, the interrupt controller merges the ticks it missed. The timeline advances per handled tick, so every lost tick (227 µs) makes the music that much later for good, and the BIOS clock, which the same interrupt drives, falls behind as well. On laama.vgz this was 1.1 s over 2:33 (0.7 % slow); the earlier statement here that the timeline "catches up without drift" held only for bursts shorter than two ticks. **Fix (current build):** commands run in chunks of four, and a tick stops when less than a third of the period is left before the next reload; the rest continues on the next tick with its time credit kept. Write order and the register stream are unchanged; a burst simply takes several ticks, as it effectively did before. On the z486 the ISR now stays under 180 µs and the busy tracks lose no ticks. With the PIT read only during bursts (v2, z486, 60 s each): average load LONG.VGZ 3.86 %, MoonDriver 2.11 %, laama 4.23 % (was 4.99 %); peak 4.49 / 2.73 / 4.91 %; lost ticks 3 / 0 / 0 (LONG.VGZ again one late entry of 720 µs while loading); session music 180.069 s, timer 180.160 s, RTC 180 s. The current build reads the PIT only once a tick has used a chunk of commands, so quiet ticks cost no extra port reads (DOSBox-X: 1.5 percentage points less load on LONG.VGZ).

The scheduler places every write within one tick (227 µs) of its exact time when no burst is in progress: on MoonDriver OPL3 DEMO 001, events are 112 µs late on average and 226 µs at most (host analysis of the real file). On the z486 the Z486 delays make a write cost about 7.6 µs, so a burst of 20 writes fills the per-tick budget; a 300-write burst takes about 15 ticks (3.4 ms).

**Stopwatch.** Until rc1, `/STATS` read latency and ISR time from PIT channel 0, which restarts every tick, so neither could exceed 227 µs. From rc1 it uses PIT channel 2 as a free-running stopwatch when the channel works (it does on the z486 and in DOSBox-X), and reports the true ISR time, the busiest one-second load and lost ticks. Where channel 2 does not count, `/STATS` says "stopwatch PIT ch0" and keeps the old limits. The stopwatch itself costs about 2 µs per tick on the z486 (METRO average load 0.85 % before, 1.73 % with it).

**Fade steps.** A fade step used to rewrite all 36 TL registers in one tick, modulators and unused operators included. On the z486 that took 632 µs and lost one tick per step (METRO with a 5 s fade: 63 lost ticks, about 14 ms). Now the TL value last sent is kept per operator, only changed values are written (a step changes only the carriers), and at most 6 are written per tick, so a step with 18 carriers takes three ticks of a 78 ms step. DOSBox-X: METRO fade 0 lost ticks (was 63), MoonDriver fade 0 (was 10), ISR max 269 µs. **z486:** METRO fade 0 lost (was 63), MoonDriver fade 0, ISR max 166 / 286 µs.

### Real hardware: Pentium III 600, Sound Blaster 16 CT2940 (Yamaha YMF289B, OPL3-L), FreeDOS, JEMMEX

| Figure | METRO | LONG.VGZ / MoonDriver / laama (60 s each) |
|---|---|---|
| ISR entry latency | < 5 µs typical, max 25 µs | < 5 µs typical; 200-500 µs during file loading |
| ISR time, max | 182 µs | 200-206 µs |
| Average / peak load | 1.44 % / 1.51 % | 3.20-3.52 % / up to 4.09 % |
| Lost ticks | 0 | 72 / 37 / 0, only while files load (disk BIOS holding interrupts off; see VERIFICATION.md) |
| Music vs RTC | 65.000 s, RTC 65 s | session 180.069 s, RTC 180 s |

### OPL writes

| Figure | z486 |
|---|---|
| Port read (status, incl. loop) | 236 ns |
| Shortest safe write delay | OPL3-mode song (MoonDriver): ≈ 1.9 µs per half (`/DELAY:IO:8,8`). OPL2-mode song (Abstract 64, "Error 56"): 10 µs per write (`/DELAY:5,5`); 6 and 8 µs lose notes now and then |
| Default on the core | Z486 profile, 8 µs + 8 µs, PIT-timed (until 1.0.2: 3 µs + 3 µs, which lost notes in the OPL2-mode song) |
| Densest burst in the test file | 198 writes at one instant (MoonDriver OPL3 DEMO 001): about 1.5 ms |

### Tracks and memory

| Figure | z486 | DOSBox-X |
|---|---|---|
| Gap between tracks (with preload) | 1.0.2: 21 ms, of which the OPL reset 19 ms; shorter reset (unreleased): 8-9 ms, of which reset 6-7 ms | 1.0.2: 20 ms, of which reset 19 ms; shorter reset (unreleased): 7 ms, of which reset 6-7 ms |
| Memory for a 539 KB VGZ (990 KB unpacked) plus the next track | 967 KB | 967-1008 KB |
| Playback start | before the file is fully unpacked (64 KB) | same |
| Loader underruns, LONG.VGZ | 0 | 0 |

## Acceptance criteria

Criteria from [ARCHITECTURE.md §8](ARCHITECTURE.md#8-acceptance-criteria-measurable). "Met" names where; anything not yet measured on the core is listed as open.

| ID | Criterion | Status | Evidence |
|---|---|---|---|
| AC1 | Timing error ≤ 1 tick (scheduler A), no cumulative drift over 30 minutes | **Met on the z486.** 30-minute METRO session: music = timer = RTC (1800 s), 0 lost ticks. Busy tracks with the tick budget: 0 lost ticks from the player; session music 180.07 s, timer 180.16 s, RTC 180 s. | rc1 without the budget lost ticks on busy tracks (up to 0.7 % slow). Scheduler B was not built (§6.3), so its 50 µs p99 target does not apply. |
| AC2 | Timing unchanged while browsing a 1,000-file directory, loading a 2 MB VGZ and saving an M3U | **Met on the z486** (browsing and loading a large VGZ, by `/STATS` and ear; directory size not recorded). **DOSBox-X:** 1,000-file folder (`TESTS\MKBIG.BAT`) browsed while LONG.VGZ plays: peak load, ISR max and lost ticks identical to playing alone. | Optional on the z486: the same with MKBIG. |
| AC3 | Byte-exact register stream | **Met** on host and DOSBox-X (`/DUMP` identical to independent references, and to the host dump on a 20,928-write real file). | Optional on the z486: `FC` against `TESTS\*.REF`. |
| AC4 | ISR load ≤ 5 % average, ≤ 15 % peak (1 s) on the z486 | **Met on the z486:** with the tick budget, average at most 4.99 % and peak at most 5.67 % (laama), measured with the /STATS stopwatch running (about 1 percentage point of its own). | The current build removes the per-tick PIT read; expected lower. |
| AC5 | Memory ≤ 2 × track + 1 MB | **Met on the z486** (967 KB for a 990 KB track plus preload). | |
| AC6 | Track gap ≤ 50 ms excluding the reset | **Met on the z486** (2 ms plus a 19 ms reset). | |
| AC7 | After exit: PIT at 18.2 Hz, INT 8 restored, OPL silent, DOS clock within ±1 s of the RTC after 30 minutes | **Met on the z486:** "PIT start: mode 3" after every session; the DOS clock moved by 0.16 s against the RTC over a 3-minute busy session with the tick budget (8.70 s -> 8.86 s behind). | The existing lag (6.94 s, later 8.70 s) built up between test sessions, partly from rc1's lost ticks; its other causes were not investigated. INT 8 and the OPL are restored by the same exit path; no hang or stuck note has been reported. |
| AC8 | Malformed files: no hang or crash, an error, playback continues | **Met** on host (50,000-case fuzz under ASan/UBSan) and DOSBox-X (12 damaged files + 1 missing). | Optional on the z486: `VGMPNG TESTS\BAD*.*`. |
| AC9 | LFN: long names browse, play and round-trip through M3U; 8.3 fallback | **Met:** long names on the **z486**; M3U round trip with LFN and the 8.3 playlist without LFN in **DOSBox-X**. | MISTERFS drives not tested. |
| AC10 | No post-486 opcodes | **Met:** two-gate check in every build, locally and in GitHub Actions (passing). | |

### Remaining checks on the z486

Nothing left: all criteria are met on the core by measurement, and the fade and pause during a fade were confirmed by ear.

Optional: AC3 (`FC`), AC8 (`TESTS\BAD*`), AC2 with `TESTS\MKBIG.BAT`.

## Known limits

- The z486 OPL3 is an FPGA re-implementation; small sound differences and a +0.07 % pitch/tempo deviation are the core's (ARCHITECTURE.md §3.1).
- DPMI hosts other than CWSDPMI r7 and memory managers (EMM386, JEMM) were not tested (risk R2).
- MISTERFS drives were not tested (R7).
- The OPL reset between tracks takes 19 ms on the z486 in 1.0.2; the unreleased shorter reset takes 6-7 ms there. Printing to the screen between tracks adds to the gap (36 ms seen with screen output, 8-9 ms with output to a file).
