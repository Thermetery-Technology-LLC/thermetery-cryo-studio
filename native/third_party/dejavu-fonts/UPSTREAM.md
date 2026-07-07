# dejavu-fonts (DejaVu Sans)

- Upstream: https://github.com/dejavu-fonts/dejavu-fonts (canonical: https://dejavu-fonts.github.io/)
- Version: 2.37 (verified via the TTF `name` table, nameID 5 = "Version 2.37")
- Files kept: `DejaVuSans.ttf` only (the app UI uses a single face), `LICENSE` (fetched from the
  upstream repo master).
- Provenance: the TTF was obtained from a locally cached poppler distribution's stock font bundle
  (poppler ships unmodified DejaVu); identity confirmed by parsing the `name` table (family
  "DejaVu Sans", version 2.37) and the format-12 cmap.
- Glyph-coverage check (why this font): covers everything the cryostudio chrome + results view
  draw beyond Latin-1 — U+2744 ❄, U+25BE ▾, U+25B6 ▶, U+2026 …, U+2014 —, U+2013 –, U+2019 ',
  U+00B7 ·, U+03C1 ρ, U+0307 combining dot above, U+00B0 °, U+00B3 ³, U+2192 →.
- License: Bitstream Vera Fonts Copyright (permissive, redistribution of the license text
  required) + DejaVu changes in the public domain. See `LICENSE`.

## SHA256

```
7da195a74c55bef988d0d48f9508bd5d849425c1770dba5d7bfc6ce9ed848954  DejaVuSans.ttf
```
