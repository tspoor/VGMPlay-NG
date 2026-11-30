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
