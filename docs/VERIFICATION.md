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
