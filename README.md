# VGMPlay-NG

A native DOS VGM/VGZ player for real OPL2/OPL3 hardware, targeting the MiSTer z486 core running FreeDOS. It writes directly to the chip; there is no software emulation.

**Status: Phase 1 (command-line player).** `VGMPNG.EXE` plays VGM/VGZ files for YM3526, YM3812 and YMF262 from the command line. `VGMPROBE.EXE` reports the environment. The text-mode UI, playlists and file browser come in later phases (see the plan).

- Architecture and plan: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- Building: [docs/BUILD.md](docs/BUILD.md)
- Verification log: [docs/VERIFICATION.md](docs/VERIFICATION.md)
- Licences: [LICENSE](LICENSE) (MIT), [THIRD_PARTY.md](THIRD_PARTY.md)

## Playing files

Copy `VGMPNG.EXE` and `CWSDPMI.EXE` from the dist zip into one directory, then:

```
VGMPNG SONG.VGZ                  play with OPL detection at 388h, loop body twice
VGMPNG /L:0 SONG.VGM             loop forever (Esc to stop)
VGMPNG /L:1 A.VGZ B.VGZ C.VGM    play several files in order (N skips to the next)
VGMPNG /P:220 SONG.VGZ           OPL at 220h
VGMPNG /STATS SONG.VGZ           also report timer latency, ISR load and drift (vs RTC)
VGMPNG /DUMP:OUT.TXT SONG.VGZ    write the register stream to a file instead of playing
VGMPNG /?                        all options
```

Keys while playing: **Esc** or **Q** quits, **N** goes to the next file. Ctrl-C and Ctrl-Break also stop cleanly.

The zip contains a `TESTS` folder with generated test files. `METRO.VGM` clicks once per second (a higher click every 10 s) and is useful for timing checks: `VGMPNG /STATS /L:6 TESTS\METRO.VGM` plays one minute and compares the music timeline with the RTC. The `.REF` files are the expected `/DUMP` output for each test file (loop count 2), so `VGMPNG /DUMP:X.TXT TESTS\OPL3.VGM` followed by `FC X.TXT TESTS\OPL3.REF` checks the interpreter on the target machine.

## Running the probe

Copy `VGMPROBE.EXE` and `CWSDPMI.EXE` from the dist zip into one directory, then:

```
VGMPROBE                 probe with OPL at 388h
VGMPROBE /P:220          OPL at 220h (on z486, CMS may claim this range; 388h is safer)
VGMPROBE /NOZ486         skip the z486 signature read (ports 888Ah-888Fh)
VGMPROBE > PROBE.TXT     keep a record for docs/VERIFICATION.md
```

The probe briefly switches PIT channel 0 from mode 3 to mode 2 at the same 18.2 Hz rate, and restores it on exit.
