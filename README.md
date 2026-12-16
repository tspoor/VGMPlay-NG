# VGMPlay-NG

A native DOS VGM/VGZ player for real OPL2/OPL3 hardware, targeting the MiSTer z486 core running FreeDOS. It writes directly to the chip; there is no software emulation.

*An independent project: not affiliated with VGMPlay or its author ValleyBell, and it shares no code with it.*

**Status: version 1.0.6**, verified on the MiSTer z486 core (see [docs/PERFORMANCE.md](docs/PERFORMANCE.md)). Started without file names, `VGMPNG.EXE` opens an 80x50 text-mode screen with a file browser, a playlist, a now-playing panel and a player view with channel meters; with file names or M3U playlists it plays them with plain text output. It plays VGM/VGZ files for YM3526, YM3812, Y8950 (FM part) and YMF262, including files with two OPL2-family chips on one OPL3. Tracks start before they are fully unpacked, the next file loads in the background, looped tracks fade out, and playback can be paused and moved forward or back. Playlists are M3U files, with shuffle and repeat. `VGMPROBE.EXE` reports the environment.

- User manual: [docs/MANUAL.TXT](docs/MANUAL.TXT) (also in the zip)
- Performance and acceptance status: [docs/PERFORMANCE.md](docs/PERFORMANCE.md)
- Architecture and plan: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- Building: [docs/BUILD.md](docs/BUILD.md)
- Verification log: [docs/VERIFICATION.md](docs/VERIFICATION.md)
- Open items: [docs/TODO.md](docs/TODO.md)
- Licences: [LICENSE](LICENSE) (GPL-3.0-or-later), [THIRD_PARTY.md](THIRD_PARTY.md)

## Releases

- **1.0.6**: "Now playing" shows the file format (VGM version, "gzip" for .VGZ) in place of File, and the chip clock in Hz. Going up out of a folder with an all-capitals name (such as `FADE`) keeps the cursor on that folder (it jumped to the top). New option `/TRACE` shows progress marks in the top-right corner, to find where the PC hangs if it ever does. Otherwise as 1.0.5.
- **1.0.5**: "Now playing" has room for track numbers such as 1007/1234 and for long times (they were cut off at the right edge). Otherwise as 1.0.4.
- **1.0.4**: entry numbers in the playlist and in "Up next" are as wide as the largest number, so names line up in lists of 1,000 entries or more. Otherwise as 1.0.3.
- **1.0.3**: new screen: 80x50 text mode (`/ROWS:25` for 80x25) with framed panels, file types and sizes, a player view with a level meter per channel (T), a help screen (H or F1) and buttons for the main keys. Track changes are faster: the chip reset between tracks writes only what the track changed (19 ms -> 6-7 ms on the z486). On the z486 the default write delay is now 8 µs + 8 µs: with 3 + 3 µs the core lost notes now and then in OPL2-mode music.
- **1.0.2**: Ctrl-Break and Ctrl-C now stop the player cleanly, like Esc (with Ctrl-Break, 1.0.1 and earlier stopped the music but ended with a DJGPP register dump and left the player screen up).
- **1.0.1**: same player as 1.0.0. The manual now states what was tested, what happens to the sound chip on exit (it is reset, not restored) and what a VGMPROBE result means; `SOURCE.TXT` links the source at the exact commit and lists the third-party sources; corrected licence file references. The build ID inside the programs is now always current.
- **1.0.0**: first release.

## Licence

VGMPlay-NG is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE](LICENSE) for the full text.

Every source file carries the SPDX identifier `GPL-3.0-or-later`. Third-party components and their licences are listed in [THIRD_PARTY.md](THIRD_PARTY.md).

## Browsing and playing

Copy `VGMPNG.EXE`, `CWSDPMI.EXE` and (optionally) `VGMPNG.CFG` from the dist zip into one directory.

```
VGMPNG                           browse from the current directory
VGMPNG C:\MUSIC                  browse from C:\MUSIC
```

The screen uses 80x50 text mode (`rows = 25` or `/ROWS:25` keeps 80x25). At the top, "Now playing" shows the GD3 tag, chip and its clock, file format (VGM version), output, state, time and loop of the playing track with a progress bar. Below it, the left side lists folders, music files, playlists (`.m3u`) and drives with type and size; the right side is the playlist, with the shuffle and repeat settings. T switches to the player view: now playing, a level meter per channel (9 for OPL2, 18 for OPL3, separate bars for the rhythm drums) and the next tracks. The meters are worked out from the register writes, not measured from the sound. The header shows the OPL in use and whether long file names are available on the current drive; buttons at the bottom name the main keys. Tab or L switches between the file list and the playlist.

| Key | File list | Playlist |
|---|---|---|
| Enter | open a folder or drive; play a file (and the rest of its folder); load a playlist | play from this entry |
| Ins or + | add the file, all music files of the folder, or the entries of a playlist | |
| Del or - | | remove the entry |
| Ctrl+Up/Down or [ ] | | move the entry |
| F8 | | clear the playlist (asks first) |
| Backspace | parent folder | |
| Up/Down, PgUp/PgDn, Home/End | move | move |

| Key | Anywhere |
|---|---|
| Space | pause / resume |
| Left / Right | 10 seconds back / forward |
| N / P | next / previous |
| S | stop |
| F | shuffle on/off |
| R | repeat: off, all, one |
| F2 | save the playlist (type a name, or edit the suggested one; `.m3u` is added) |
| T | player view / browser view |
| L or Tab | file list / playlist |
| H or F1 | help: all keys |
| Q or Esc | quit (the DOS screen is restored) |

Names and tags that are too long for their space scroll slowly; in the lists, other long names end in `»`. Files that cannot be played are skipped and marked `!` in the playlist; after 10 failures in a row playback stops. Music keeps playing while folders are read, files are loaded and playlists are saved.

**Playlists (M3U).** Reading understands `#EXTM3U`/`#EXTINF`, absolute paths with a drive, paths from the root of the playlist's drive, and paths relative to the playlist's folder (with `..`), with `\` or `/`, CR LF or LF line ends and an optional UTF-8 byte-order mark; URLs are skipped. Saving writes paths relative to the playlist's folder when the file lies below it, absolute otherwise, with `\` and CR LF. Long names are saved as they are; set `m3ushort = yes` (or `/M3USHORT`) to save 8.3 names instead, for playlists that must also work without DOSLFN. Non-ASCII names are stored in the DOS code page.

## Playing files from the command line

With file names or `.m3u` playlists, VGMPNG plays them in order with plain text output (`/SHUFFLE` and `/REPEAT:ALL|ONE` apply):

```
VGMPNG SONG.VGZ                  play with OPL detection at 388h, loop body twice
VGMPNG /L:0 SONG.VGM             loop forever (Esc to stop)
VGMPNG /L:1 A.VGZ B.VGZ C.VGM    play several files in order (N skips to the next)
VGMPNG /P:220 SONG.VGZ           OPL at 220h
VGMPNG /PAN:CENTRE DUAL.VGZ      two-chip files in the centre instead of left/right
VGMPNG /TIME:30 *.VGZ            at most 30 seconds per track
VGMPNG /FADE:0 SONG.VGZ          no fade-out after the last loop (default 5 seconds)
VGMPNG /START:60 SONG.VGZ        start at 1:00
VGMPNG /STATS SONG.VGZ           timer latency, ISR load (average and peak), lost ticks, gaps, memory, drift vs RTC
VGMPNG /DUMP:OUT.TXT SONG.VGZ    write the register stream to a file instead of playing
VGMPNG /?                        all options
```

Keys while playing: **Esc** or **Q** quits, **N** goes to the next file, **Space** pauses and resumes, **Left**/**Right** jump 10 seconds back/forward. Ctrl-C and Ctrl-Break also stop cleanly.

After the last loop a looped track fades out over 5 seconds (`/FADE:s`, 0 = off). Pausing turns the volume of the sounding notes down to about -47 dB and stops the music; notes keep fading naturally while paused. After a jump, notes that were sounding at the new position start again from their attack.

Settings can be kept in `VGMPNG.CFG` (current directory, else the program's directory); command-line options override it. The sample file in the zip lists every setting with its default, all commented out.

**Write delays.** The z486 core loses notes when OPL writes come too close together: it needs about 10 µs per write (address and data together; 8 µs lost notes in an OPL2-mode song). On the core the default is the `Z486` profile: 8 µs after each half, timed with the PIT. On other machines the default follows the detected chip (OPL3 or OPL2 timing). To look for the smallest safe value on a machine, `/DELAY:IO:a,d` waits `a` and `d` status-port reads after the address and data writes (each read takes about 0.24 µs on the z486). `/DELAY:a,d` gives the waits in microseconds.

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
