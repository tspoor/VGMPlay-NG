# To do

Open items, newest first. Results go to `docs/VERIFICATION.md` once something is tested.

## Fade-out does not always work as expected

Reported on the MiSTer z486 (2026-11-30): with one song the fade did not behave as expected. Which song, and what exactly happened, was not noted.

**When it happens again, note:**

- the file name (and where it came from);
- the "Loop" information on the now-playing line (or the `Format :` line with `VGMPNG FILE.VGZ`);
- what was heard: no fade at all, fade too short or too long, a sudden jump in volume, some instruments fading and others not, or the track cut off.

**Possible causes to check:**

1. **The track has no loop.** By design (as in VGMPlay), only looped tracks fade; a track without a loop plays to its own end and stops. If the music has no ending of its own, this sounds like an abrupt cut. Possible change: an option to fade the last seconds of tracks without a loop too.
2. **Some instruments do not fade.** The fade lowers the total level (TL) of carriers only (`core/oplvol.c`). A mistake in carrier detection for a particular setup (OPL3 4-operator pairs, rhythm mode, dual OPL2, NEW bit changes during the song) would leave some voices at full volume. Test: `/DUMP` the track and look at its C0h, 104h, 105h and BDh writes.
3. **The fade starts late or early.** It starts after the counted loop passes (`vgm_play_samples`); a header with a wrong loop length or loop base/modifier would move it.
4. **The fade ends in a jump.** The attenuation stops at -47 dB (TL 3Fh), then the track ends and the next track's reset silences the chip. With a very loud track or a quiet room this last step may be audible. Possible change: key off with a fast release at the end of the fade.
5. **The track's own volume writes fight the fade.** Music writes to TL are attenuated as they arrive, so this should hold; a driver that rewrites TL very often would make a mistake here audible.

## Measure ISR time and latency beyond one tick

`/STATS` latency and ISR time are read from PIT channel 0 and cannot exceed one tick (227 µs). A free-running PIT channel 2 stopwatch (speaker output kept off) would show real values for long write bursts and late or lost ticks. Check that the z486 PIT implements channel 2, and fall back to the current method if not. See `docs/VERIFICATION.md`, "Limit of the /STATS latency and ISR-time figures".

## Phase 6: release

User documentation (install on FreeDOS and the z486, settings reference, licences), final zip built with `SOURCE_URL`, performance report with every figure marked as emulator or z486, final pass over the acceptance criteria (`docs/ARCHITECTURE.md` §8 and §10).

## Smaller items

- The OPL reset between tracks takes 19 ms on the z486 (about 500 register writes with the z486 delay). Resetting only the registers the track used would shorten it.
- GitHub Actions: the workflow has not been confirmed to pass on GitHub.
