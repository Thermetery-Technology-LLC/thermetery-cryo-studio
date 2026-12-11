# W7b: 10900K against DGX Spark, at base 546ef465 (2026-12-11)

The DGX values below were relayed by the DGX Spark E19 worker in a cross-session message; this
machine did not compute them. The 10900K values are this session's own.

## A0, `all_fluids_JSON.h`

| | 10900K | DGX Spark (relayed) |
|---|---|---|
| File | 6,052,201 bytes, 62,398 lines, CRLF | 5,989,803 bytes, 62,398 lines, LF |
| Without line 1 (time stamp) and CR | 5,989,717 bytes, `b3f743375894eeb66b273cf6f6f9522d8666fc18461b588c312faec52f0233df` | 5,989,717 bytes, `241f15b103f71e4c1906f8d13073b12fd348258b35c95909b7aade4817a1ea49` |
| Decoded payload (998,241 bytes with NUL) | `0d647a6cf72a567ecd4c89f19cab93321356a3098706e8abdbb0da8d06688a5a` | `604987d01e5f764448dc30d3d396a94de03ea38651f98077ab2cac0e0dd6f46b` |
| Fluids | 123 | 123 |
| Order (names joined with LF) | `b08b02237968b206cc7afee4cdd5ae20d46466b8ee9076dda2080beb932e4865`, case-insensitive alphabetical | `3abad1e0ff5557ab67d95b11f36953fce7b85f26ac58f121f70750d24d3f5ea3`, directory order |
| Order-free content | `92ef305880d6aaf166ca23ca2aefa22cd397dcd074ce935f986242956400bb3f` | the same |
| Water alone | `87c895fffb323418ec8327c89c021e607ea6df594b85c4a9549fc1930e3c54e9` | the same |

So the fluid data is the same on both machines and only its order in the generated header differs.
`decode_fluids.py` is the decoder used here.

## A1, the coolant table (Water, 200 kPa, 300 to 310 K, 64 knots)

`cmp_tables.py` output (`cmp-output.txt`), this machine's `coolant-out.json` against the DGX
table as relayed (`dgx-table-as-relayed.json`):

- `Tsat` equal (393.3600913279718); `T` equal at all 64 knots; knot hash 10900K `dccf66eed8569a70`,
  DGX `042488112b13e5b5`.
- rho, cp, h and mu differ at knots 38 and 59 only (largest 127, 750, 2730 and 32 ULP); k differs at
  14 knots, 12 of them by 1 or 2 ULP, knot 38 by 128 and knot 59 by 41.
- Knot 0 (300 K) is identical in every property.

Reading, an inference not shown by these runs: the 1 to 2 ULP differences in k look like last-bit
differences of the math library (glibc 2.39 libm on the Spark, the static libmsvcrt `pow`, `exp`,
`log` here); knots 38 and 59 move every property together, which looks like the density iteration
of the flash stopping on a different iterate there. The later stages of the O52 experiment plan were
not run.
