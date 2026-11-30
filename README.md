# VGMPlay-NG

A native DOS VGM/VGZ player for real OPL2/OPL3 hardware, targeting the MiSTer z486 core running FreeDOS. It writes directly to the chip; there is no software emulation.

**Status: Phase 0 (build foundations).** The only program so far is `VGMPROBE.EXE`, an environment probe. It reports the CPU, DPMI host, memory, LFN services, z486 signature, OPL type at a given port, and the measured port-read cost.

- Architecture and plan: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- Building: [docs/BUILD.md](docs/BUILD.md)
- Verification log: [docs/VERIFICATION.md](docs/VERIFICATION.md)
- Licences: [LICENSE](LICENSE) (MIT), [THIRD_PARTY.md](THIRD_PARTY.md)

## Running the probe

Copy `VGMPROBE.EXE` and `CWSDPMI.EXE` from the dist zip into one directory, then:

```
VGMPROBE                 probe with OPL at 388h
VGMPROBE /P:220          OPL at 220h (on z486, CMS may claim this range; 388h is safer)
VGMPROBE /NOZ486         skip the z486 signature read (ports 888Ah-888Fh)
VGMPROBE > PROBE.TXT     keep a record for docs/VERIFICATION.md
```

The probe briefly switches PIT channel 0 from mode 3 to mode 2 at the same 18.2 Hz rate, and restores it on exit.
