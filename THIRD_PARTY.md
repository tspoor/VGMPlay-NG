# Third-party components and licensing obligations

VGMPlay-NG itself is licensed under the **GNU General Public License, version 3 or later** (`GPL-3.0-or-later`, full text in `LICENSE`; `LICENSE.TXT` in the zip). The components below are compatible with that: zlib's licence and DJGPP's runtime licences are GPL-compatible, and CWSDPMI is a separate program shipped alongside VGMPlay-NG, not linked into it.

**Binary distributions** must give access to the corresponding source (GPL-3.0 section 6). `make dist` writes `SOURCE.TXT` into the zip with the repository address (`SOURCE_URL`), the exact commit and a link to the source at that commit, and names the unmodified third-party sources used (zlib, with its download address and SHA-256 from `deps.lock`); set `SOURCE_URL` when building a release. The repository holds everything needed to rebuild: sources, `Makefile`, `tools/`, `docker/` and `deps.lock`. For a GitHub release, also attach the zlib source tarball next to the binary zip, so that all of the corresponding source is available from one place.

| Component | Version | Licence | Where used | Obligation |
|---|---|---|---|---|
| zlib (Jean-loup Gailly, Mark Adler) | 1.3.1 | zlib licence | statically linked (inflate only) into DOS and host builds | Keep the notice below in the documentation. Mark any altered source (we use it unmodified). |
| CWSDPMI (Charles W Sandmann) | r7 (`csdpmi7b.zip`) | GPL **or** binary redistribution without source if unmodified (see `cwsdpmi.doc`) | shipped next to the EXE in binary distributions | Ship it unmodified. Tell users they have the right to the source, available at <http://www.delorie.com/pub/djgpp/current/v2misc/csdpmi7s.zip>. |
| DJGPP C library (DJ Delorie et al.) | 2.05 (via build-djgpp v3.4) | GPL with runtime exception (`COPYING.DJ`) | statically linked runtime | None for our binary; acknowledged here. |
| GCC runtime (libgcc) | 12.2.0 | GPL-3 with GCC Runtime Library Exception | statically linked | None for our binary. |

Projects used **only as references** (no code copied):

- VGMPlay legacy (ValleyBell et al.): no licence is stated, so **no code may be copied** from it. Its behaviour is described in our own words in `docs/ARCHITECTURE.md`.
- AdPlug (LGPL-2.1): not linked and not copied.
- z486_MiSTer RTL (no licence file): read for hardware behaviour only.

- VGMSlap (MrKsoft, MIT licence): studied for its OPL handling; **no code was copied**. The OPL detection, reset and silence routines in `src/dev/` are our own implementation of documented OPL behaviour. (Had code been ported, its MIT notice would have to be kept.)

Test material:

- The generated test files (`tests/tools/vgmgen.c`, `build/corpus/`, `TESTS\` in the zip) are original and covered by this project's licence.
- Real music files used for testing are **not** in the repository (`.gitignore` excludes `*.vgm`, `*.vgz` and `tests/corpus/`); they belong to their composers and rippers and are listed only by name, source and SHA-256 in `tests/CORPUS.md`.

---

## zlib licence

```
Copyright (C) 1995-2024 Jean-loup Gailly and Mark Adler

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```
