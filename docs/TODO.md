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
6. **Fixed in 1.0.0, possibly related:** before 1.0.0 every fade step rewrote all 36 TL registers in one interrupt and lost a timer tick per step on the z486 (63 per fade). Check whether the problem still occurs with 1.0.0.

## Smaller items

- **Shorter reset between tracks (done, not released):** the reset now writes only the registers the track changed and silences only the banks it used; the fixed 10 ms wait became 5 ms, needed only when something was silenced. DOSBox-X and z486: 6-7 ms instead of 19 ms; clean by ear on the z486 (no clicks or hanging notes).
