# VGMPlay-NG

A native DOS VGM/VGZ player for real OPL2/OPL3 hardware, targeting the MiSTer z486 core running FreeDOS. It writes directly to the chip; there is no software emulation.

**Status: Phase 3 (command-line player).** `VGMPNG.EXE` plays VGM/VGZ files for YM3526, YM3812, Y8950 (FM part) and YMF262, including files with two OPL2-family chips, which share one OPL3. Tracks start before they are fully unpacked, and the next file loads in the background. Looped tracks fade out; playback can be paused and moved forward or back. `VGMPROBE.EXE` reports the environment. The text-mode UI, playlists and file browser come in later phases (see the plan).

- Architecture and plan: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- Building: [docs/BUILD.md](docs/BUILD.md)
- Verification log: [docs/VERIFICATION.md](docs/VERIFICATION.md)
- Licences: [LICENSE](LICENSE) (MIT), [THIRD_PARTY.md](THIRD_PARTY.md)

## Playing files

Copy `VGMPNG.EXE`, `CWSDPMI.EXE` and (optionally) `VGMPNG.CFG` from the dist zip into one directory, then:

```
VGMPNG SONG.VGZ                  play with OPL detection at 388h, loop body twice
VGMPNG /L:0 SONG.VGM             loop forever (Esc to stop)
VGMPNG /L:1 A.VGZ B.VGZ C.VGM    play several files in order (N skips to the next)
VGMPNG /P:220 SONG.VGZ           OPL at 220h
VGMPNG /PAN:CENTRE DUAL.VGZ      two-chip files in the centre instead of left/right
VGMPNG /TIME:30 *.VGZ            at most 30 seconds per track
VGMPNG /FADE:0 SONG.VGZ          no fade-out after the last loop (default 5 seconds)
VGMPNG /START:60 SONG.VGZ        start at 1:00
VGMPNG /STATS SONG.VGZ           timer latency, ISR load, gaps, memory and drift vs RTC
VGMPNG /DUMP:OUT.TXT SONG.VGZ    write the register stream to a file instead of playing
VGMPNG /?                        all options
```

Keys while playing: **Esc** or **Q** quits, **N** goes to the next file, **Space** pauses and resumes, **Left**/**Right** jump 10 seconds back/forward. Ctrl-C and Ctrl-Break also stop cleanly.

After the last loop a looped track fades out over 5 seconds (`/FADE:s`, 0 = off). Pausing turns the volume of the sounding notes down to about -47 dB and stops the music; notes keep fading naturally while paused. After a jump, notes that were sounding at the new position start again from their attack.

Settings can be kept in `VGMPNG.CFG` (current directory, else the program's directory); command-line options override it. The sample file in the zip lists every setting with its default, all commented out.

**Write delays.** The z486 core loses notes when OPL writes come closer than about 1.9 µs per half (address and data), so on the core the default is the `Z486` profile: 3 µs after each half, timed with the PIT. On other machines the default follows the detected chip (OPL3 or OPL2 timing). To look for the smallest safe value on a machine, `/DELAY:IO:a,d` waits `a` and `d` status-port reads after the address and data writes (each read takes about 0.24 µs on the z486). `/DELAY:a,d` gives the waits in microseconds.

**Test files.** The zip contains a `TESTS` folder with generated files. `METRO.VGM` clicks once per second (a higher click every 10 s): `VGMPNG /STATS /L:6 TESTS\METRO.VGM` plays one minute and compares the music timeline with the RTC. `LONG.VGZ` is a 5-minute busy OPL3 track for load and timing measurements. `DUAL2.VGM` uses two YM3812s (left and right). The `.REF` files are the expected `/DUMP` output for each file (loop count 2), so `VGMPNG /DUMP:X.TXT TESTS\OPL3.VGM` followed by `FC X.TXT TESTS\OPL3.REF` checks the interpreter on the target machine.

## Running the probe

Copy `VGMPROBE.EXE` and `CWSDPMI.EXE` from the dist zip into one directory, then:

```
VGMPROBE                 probe with OPL at 388h
VGMPROBE /P:220          OPL at 220h (on z486, CMS may claim this range; 388h is safer)
VGMPROBE /NOZ486         skip the z486 signature read (ports 888Ah-888Fh)
VGMPROBE > PROBE.TXT     keep a record for docs/VERIFICATION.md
```

The probe briefly switches PIT channel 0 from mode 3 to mode 2 at the same 18.2 Hz rate, and restores it on exit.
