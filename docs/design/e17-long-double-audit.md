# E17 P2 — `long double` and epsilon audit

Step P2 of the platform track ([kickoff](../PLAN-E17-kickoff.md), decision D-E17-12: "numerical code may not depend on the width of `long double`"). Status and gate evidence: [e17-document-workflow-status.md](e17-document-workflow-status.md), P2 entry.

Line numbers below are those of `agent/e17-e18-integration` at `32c63f8`, the base of this step.

## Summary

- `long double` appeared in three files under `native/libs` and `native/apps`: `libs/plate/src/adaptive_geometry.cpp` (the Adaptive CAD adapter), `libs/plate/src/adaptive_channels.cpp` (CAD shell volume and curved-channel sections) and `libs/conduction/src/adaptive_mesh.cpp` (one refinement test). Two more files only mention it in a comment (`libs/plate/src/thin_features.cpp`, `libs/plate/include/cryo/plate/thin_features.hpp`). Nothing else uses `long double`, `numeric_limits<long double>`, an `L`-suffixed floating literal, `fmal`, `hypotl` or another `long double` libm call.
- Every arithmetic site in the three files is width-dependent. Measured: with the type aliased to x87 or to `double`, Adaptive results differ from binary128, and acceptance flips. A Waterblock rotated by a few milliradians prepares with binary128 (Linux aarch64) and is refused as self-intersecting with x87 (the Windows toolchain) and with `double` (MSVC). Section-centroid centrelines differ by one `double` ulp between x87 and binary128 in the existing `plate::adaptive_channels` fixtures. The anchored domain minimum, which every published cell bound inherits, differs by one ulp between x87 and binary128 in 133 of 4 million near-lattice CAD minima.
- Fix: no `long double` remains in numerical code. The geometry predicates and curved-channel sections run in a new portable double-double type (`libs/plate/src/double_double.hpp`, about 106 bits, built from IEEE `double` operations only). The refinement test in `adaptive_mesh.cpp` is decided exactly by an error-free sum of seven doubles. The results are bit-identical on every platform. On Linux aarch64 they equal the old binary128 results for every hashed output of the 112 ctests that reach these files and of 80 transformed procedural meshes.
- `AdaptivePlateField::algorithmVersion` moves from `adaptive-hmm-0.1.0` to `adaptive-hmm-0.1.1`. That one bump covers P1 and P2, as the [F] ruling requires.

## Method

Nothing here is argued without a run. P1's method was used. Scratch copies of the three files were built outside the repo (`/tmp/claude-1000/.../scratchpad/p2-audit/`), with `long double` replaced by an alias `LD` and `std::abs`, `sqrt`, `floor`, `ldexp` and `isfinite` routed through overloads. Each copy was compiled four ways: native binary128; x87 emulated as Boost `cpp_bin_float<64, digit_base_2, void, int16_t, -16382, 16383>` with expression templates off (64-bit significand, x87 exponent range; decimal `L` literals parsed by Boost at 64 bits, as GCC does for x87); `double` (MSVC's `long double`); and the new `DoubleDouble`. Each was linked ahead of the worktree's static libraries into every ctest executable that contains the three files' symbols.

- Corpus: the 112 ctests whose executable or script reaches `prepareAdaptiveGeometry`, `prepareAdaptiveChannels` or `buildMesh`. Each copy logs an FNV-1a hash of every `GeometryPreparation` (partition, classification, normals, diagnostics, counts), every `AdaptiveChannelPreparation` (centreline, axial edges, bin wall areas, exchange areas, `L`, `cadVolume`) and every `MeshBuild`, with sub-hashes per part, so a difference is attributed to the part that moved.
- Probe: four procedural meshes (24-facet cylinder, Waterblock, SamplePlate, BathPot), each rotated by four angle triples (none; `0.3` rad about z; `(0.2, 0.1, 0.7)`; `(10^{-3}, 2\times10^{-3}, 3\times10^{-3})`) and translated by five offsets up to `(12.5, -7.25, 3.0)` m, rounded to float: 80 preparations.
- Targeted searches for single predicates (refinement threshold, domain anchoring), each evaluating the original expression in the three formats against the new rule.

Results with the original code (`32c63f8`):

| Comparison | Corpus: 112 ctests | Corpus: records that differ | Probe: outcomes that differ (of 80) |
| --- | --- | --- | --- |
| binary128 | 112 pass | reference (381 records) | reference |
| x87 (emulated) | 112 pass | 7 channel records: centreline only | 4: three refusals become a false self-intersection, and a rotated Waterblock is refused |
| `double` | 112 pass | 15 geometry records (boundary normals), 11 channel records (centreline, axial edges, bin wall and exchange areas, `L`, `cadVolume`) | 9 |
| `DoubleDouble` | 112 pass | none | none |

`DoubleDouble` matched binary128 on everything only after its zero-sign handling was made IEEE-exact. Before that, 25 geometry records differed by the sign of a zero normal component (for example `-0.0` against `0.0`).

## Sites

Class "dependent (decision)" means a branch, an acceptance or refusal, a tie-break or a refinement count can differ between x87, binary128 and `double`. Class "dependent (value)" means a published `double` can differ. "Independent" means the result is the same in all three formats for every input. H is the scratch harness above.

### `libs/plate/src/adaptive_geometry.cpp`

| Line | What it does | Class | Evidence | Action |
| --- | --- | --- | --- | --- |
| 19 | `V=std::array<long double,3>`, the working type of every predicate below | dependent (carrier) | All rows below | `Real=detail::DoubleDouble` |
| 21 | `eps=128\,\epsilon_{ld}`: `1.4\times10^{-17}` on x87, `2.5\times10^{-32}` on binary128, `2.8\times10^{-14}` on `double` | dependent (decision): every tolerance below scales with it | Values from the format definitions | `eps=128\times2^{-102}` (`Real::relativeError`) on every platform |
| 39–57 | `triangleBox` separating-axis test, tolerance `eps\cdot\max(r,|a|,|b|,|c|)`. Decides which cells a surface cuts, so it drives refinement, `surfaceCells` and `inspectSurfaceCell` | dependent (decision) | H, probe: in `double` 1,347 of 747,754 calls disagree with a double-double evaluation of the same test, and at a 12.5 m offset the published `surfaceCells` is 990 against 1,026 (binary128, x87). x87 agreed with double-double on all 799,846 calls. The error in `a` scales with the world coordinate and the tolerance with the cell size, so binary128's exactness hid it | Double-double |
| 58–71 | `edgeBox` segment–box clip, tolerance already `64\,\epsilon_{d}\cdot\mathrm{scale}` | dependent (decision), near the threshold only | Arithmetic in `long double`; a difference needs the exact clip within one rounding of `\pm\mathrm{tolerance}` | Double-double |
| 72–89 | `triangleTriangle` separating-axis self-intersection test, tolerance `eps\cdot\max(|p|,|q|)` | dependent (decision) | Same structure as `triangleBox`; refusal "Surface triangles intersect…" | Double-double |
| 95–97 | `incidentOverlap` coplanarity `|n\cdot\delta| > eps\sqrt{(n\cdot n)(\delta\cdot\delta)}` | dependent (decision) | With float vertices `|n\cdot\delta|` can be `10^{-21}` of `|n||\delta|`: such a fold is coplanar under x87 and `double` and not under binary128 | Double-double |
| 103 | Shared-edge fold sign `(e\times x)\cdot(e\times y) > 0` with no tolerance | dependent (decision) | Exact for float input in binary128, rounded in x87 and `double` | Double-double |
| 107–121 | `crosses`: barycentric `u, v, t` against `\pm eps`, and the shared-vertex excuse `|t| \le 4\,eps` or `|t-1| \le 4\,eps` | dependent (decision) | H, probe: the rotated Waterblock (`10^{-3}, 2\times10^{-3}, 3\times10^{-3}` rad) and the rotated cylinder (`0.2, 0.1, 0.7` rad) are refused with "Surface triangles intersect beyond their permitted shared edge/vertex." under x87 and `double` at line 117. The edge ends at the shared vertex, so `t=1` exactly. binary128 computes it exactly; `double` gives `|1-t|` of 906 to `1.1\times10^{5}\,eps` and x87 `6.3\times10^{4}` to `2.3\times10^{5}\,eps` | Double-double. Tests: rotated Waterblock prepares, rotated cylinder is never `SelfIntersection` |
| 126–136 | Coplanar vertex fans: dominant-axis projection, `orient` signs with no tolerance | dependent (decision) | Rounded sign of a 2-D orientation in x87 and `double` | Double-double |
| 147, 420–430, 668 | Signed shell volume accumulated per shell; signs decide outward shells, refusals ("zero signed volume", "No outward-oriented solid shell") and the expected solid count | dependent (decision), degenerate shells only | A sign flip needs a shell volume within rounding of zero | Double-double |
| 184–200 | `boundaryOnly`: a flat triangle's plane against the box faces, tolerance in `double` epsilons | dependent (decision), near the threshold only | `plane-box.min` is exact in binary128 and x87 and rounded in `double` | Double-double |
| 201–215 | `boxDistance`, `triangleDistance`: squared distances for the nearest-normal search | dependent (value) feeding the next row | — | Double-double |
| 216–233 | `nearest`: prune at `best(1+eps)`, tie at `|d-best| \le eps\max(d,best)`, tie broken by id, ambiguity when tied normals differ | dependent (decision) | A tie at `10^{-20}` relative is a tie on x87 and not on binary128, so the chosen triangle, the published normal or an "ambiguous at a physical edge/corner" refusal can differ | Double-double |
| 234–239, 396 | Triangle unit normal `n/\sqrt{n\cdot n}`, published as a `double` boundary normal | dependent (value) | H: on the 16-facet test cylinder, `double` differs from binary128 by one ulp in 512 of the 2,088 published components and x87 in none. Corpus: 15 geometry records move in `double`. Downstream exchange areas move with them | Double-double, correctly rounded at the cast |
| 241–265 | `planarCoverage`: clipped area of coplanar CAD triangles on a contact patch | dependent (decision) via the contact test at 632–649 | Arithmetic in `long double` | Double-double |
| 266–270 | `rayBox` slab test for ray traversal | dependent (decision), near the threshold only | A missed box skips triangles | Double-double |
| 271–286 | `ray`: determinant cut-off `eps\cdot\mathrm{scale}`, barycentric `\pm eps`, ambiguity at `eps`, winding sum | dependent (decision) | Decides inside or outside for each cell centre, and "ambiguous" sends the cast to the next direction | Double-double |
| 290–291 | Seven ray directions written as `L`-suffixed decimals | dependent (input): the literal rounds to 64, 113 or 53 bits | Format definitions | Plain `double` literals, the same value everywhere |
| 322 | `static_cast<float>` of a vertex that is already a float | independent | A float is exact in every format | No change needed (type follows `V`) |
| 330–344 | T-junction search: exact collinearity `(b-a)\times(p-a)=0` ("exact, never a heal tolerance") and the order of the parameters `s` | dependent (decision) | Products of float differences are exact in binary128. With an exponent spread over about 7 bits they round in x87 and over about 1 bit in `double`, so a near-collinear vertex can test collinear and split an edge | Double-double: exact on every platform while the coordinates of one edge span at most 28 binary orders (binary128 allowed 31) |
| 553–560 | Domain anchoring `\mathrm{min} = RN(a + \lfloor (c-a)/h \rfloor h)`, which every cell bound and the mesh fingerprint inherit | dependent (value) | H, search over 4 million float CAD minima `c` near the lattice `a + kh` with `h` in {0.1, 0.25, 0.5, 1, 2} mm: x87 differs from binary128 in 133 cases and `double` in 452,324, always by one ulp of the published `domain.min`. Example: `a=-0x1.6bca06p-3`, `c=0x1.00c13ep-3`, `h=0.00025` gives `0x1.00c13d9581063p-3` (binary128, x87) and `0x1.00c13d9581062p-3` (`double`). Double-double equals binary128 in all 4 million | Double-double |
| 559–562 | `required` extent and the doubling of the cubic span until `span \ge required` | dependent (decision), near a power of two only | `cadMax - domain.min` is rounded in `double` only | Double-double |
| 632–649 | Contact coverage: `|covered-area| > areaRoundoff`, tolerance in `double` epsilons | dependent (decision), near the threshold only | Arithmetic in `long double` | Double-double |

### `libs/plate/src/adaptive_channels.cpp`

| Line | What it does | Class | Evidence | Action |
| --- | --- | --- | --- | --- |
| 80–90 | Signed CAD shell volume accumulator. Its sign selects inward shells; its value is published as `cadVolume` and sets the hydraulic diameter, hence `nBins` | dependent (value) | Corpus: `cadVolume` and `L` differ between `double` and binary128 in 11 channel records, by up to 5 ulps (`cadVolume`) and 22 ulps (`L`, which sums the shifted centreline). x87 matched binary128 here | `Real` (double-double) |
| 109–146 | Curved-channel section crossings `p = p_a + f\,(p_b-p_a)` and `pointScale` | dependent (value) | Corpus: published centrelines differ between x87 and binary128 in 7 of 14 channel records, by one `double` ulp (P1 counted 24 coordinates). In `double`, 250 of 256 interior centreline points of the test's curved duct are not the correctly rounded centroid | `Real`. Test: every interior centreline point of the curved duct equals the correctly rounded exact centroid. That fails with x87 (3 points) and `double` (250) and passes with binary128 and double-double |
| 152–153, 174 | `twiceArea`, `cx`, `cy` accumulators; the published centroid and area; the area-ratio refusal | dependent (value, decision) | As above | `Real` |
| 154–172 | P1's turn test: `|turn| > 512\,\epsilon\,(\ldots) + 64\,\epsilon\,S\,(\ldots)` with `\epsilon = \epsilon_{ld}` | dependent (decision) | A twisted wall quad whose relative twist lies between about `10^{-31}` and `5\times10^{-17}` (attainable with float vertices) counts as a concave corner on binary128 only | `\epsilon = 2^{-102}` everywhere. H: the largest sub-threshold artefact on the repo's swept ducts is `0.034\,\epsilon\,S\,(\ldots)` against the threshold 64, and the L-section reflex corners are refused at `2.3\times10^{27}` times `roundoff + pointError` |

### `libs/conduction/src/adaptive_mesh.cpp`

| Line | What it does | Class | Evidence | Action |
| --- | --- | --- | --- | --- |
| 50–64 | `exceedsTarget`: refine while `e > t + (\mathrm{ulp}(lo)+\mathrm{ulp}(hi))2^{-L} + 8\epsilon_{d}e` with `e = (hi-lo)2^{-L}`, evaluated in `long double` | dependent (decision) | Search, 4 mm cubic domains at level 2: with targets within `10^{-16}` relative of the threshold, `double` disagrees with binary128 (for example `[0x1.6fc522ac3aa6p-9, 0x1.be076e8537f2cp-8]`, target `0x1.0624dd2f1a9f2p-10`), and so does x87 once the minimum is small (for example `[0x1.66c3a79da2c76p-37, 0x1.0624dd3a50bdp-8]`, target `0x1.0624dd2f1a9f3p-10`). The result is 64 cells against 512 | Decided exactly: scaled by `2^{L}`, the test is the sign of `hi - lo - 2^{-49}hi + 2^{-49}lo - 2^{L}t - \mathrm{ulp}(lo) - \mathrm{ulp}(hi)`, seven exact doubles summed by an error-free expansion. It equalled the old binary128 result on all 74,231 near-threshold targets searched. Test: both cubes give 512 cells. That fails with `double` (both) and x87 (the second) |

### Not sites

| File | Line | Note |
| --- | --- | --- |
| `libs/plate/src/thin_features.cpp` | 4 | Comment: the file uses `double` only. |
| `libs/plate/include/cryo/plate/thin_features.hpp` | 32 | Comment, same. |
| everything else under `native/libs`, `native/apps` | — | No `long double`, `numeric_limits<long double>`, `L`-suffixed floating literal, or `fmal`/`hypotl`/`sqrtl`. The 48 `std::hypot` and `fma` mentions take `double`. |

## The fix

### `DoubleDouble` (`libs/plate/src/double_double.hpp`)

A value is the unevaluated sum `hi + lo` of two IEEE doubles with `|lo| \le \tfrac12\mathrm{ulp}(hi)`. The type uses Knuth's TwoSum, Dekker's Fast2Sum, and Dekker's split and TwoProduct without FMA. On top of those it has the accurate double-word addition and multiplication analysed by Joldes, Muller and Popescu (ACM TOMS 44(2), 2017), a three-quotient long division, and one Karp–Markstein Newton step for the square root. Every result is a fixed sequence of IEEE `double` operations, so it is bit-identical on any platform with round-to-nearest `double` and no contraction. The repo already guarantees that: `-ffp-contract=off` for GCC, and `/fp:precise` with `cmake/fp_contract_off.h` force-included for MSVC.

- Error bound. `relativeError = 2^{-102} = 16u^2`, with `u = 2^{-53}`, covers the published bounds: `3u^2` for addition, `7u^2` for multiplication, `15u^2` for the weaker two-quotient division. Measured against a 400-bit Boost reference over 2,000,000 random operand pairs (exponents within `\pm30`, a quarter of them near-cancelling): addition `1.30u^2`, subtraction `1.32u^2`, multiplication `1.83u^2`, division `1.58u^2`, square root `2.37u^2`.
- Zeros and infinities follow IEEE `double`: an exact zero sum is `+0` unless both operands are `-0`, a zero factor or dividend keeps its sign, and `abs(-0) = +0`. A non-finite `hi` propagates with `lo = 0`, so the infinity sentinels in `nearest` and `rayBox` compare as before.
- Conversion to `double` returns `hi`, which is the correctly rounded value of `hi + lo`.

`adaptive_geometry.cpp` and `adaptive_channels.cpp` change `long double` to `Real`, which is `detail::DoubleDouble`. Each change is a type and function-name substitution: `std::abs` becomes `detail::abs`, `numeric_limits<long double>::infinity()` becomes `Real::infinity()`, and `epsilon()` becomes `Real::relativeError`. The decision logic is unchanged, except that the ray directions lose their `L` suffix. `eps` stays a `Real`, so `1+eps` keeps its meaning.

### Exact refinement test (`adaptive_mesh.cpp`)

`exceedsTarget` keeps its inequality and its tolerance terms and decides them exactly. `exactSumSign` grows a nonoverlapping expansion with TwoSum, dropping zero components (Shewchuk, 1997), and returns the sign of its largest component. The function is about a dozen lines of plain `double` operations, so `libs/conduction` needs no new dependency.

### Tests (each fails without the fix in at least one format)

Mutation runs: the original source compiled in each format and linked with the new tests through H.

| Test | Original, binary128 | Original, x87 | Original, `double` | This change |
| --- | --- | --- | --- | --- |
| `plate::adaptive_geometry`: rotated Waterblock prepares with the axis-aligned topology; rotated cylinder is never `SelfIntersection`; `DoubleDouble` exactness, error-bound, signed-zero and infinity checks | pass | fail (both rotation cases) | fail (both) | pass |
| `plate::adaptive_channels`: curved-duct centreline points are the correctly rounded section centroids | pass | fail (3 points) | fail (250 points) | pass |
| `cpu::adaptive_mesh`: two near-threshold cubes refine to 512 cells | pass | fail (second cube) | fail (both) | pass |

The binary128 column passes because the old Linux results were already the exact or correctly rounded ones. These tests fail on the Windows toolchain and under MSVC without the fix. On this machine they guard against a regression to a narrower type.

## What moves, and the version

- Linux aarch64: nothing. Every hashed output of the corpus and the probe is identical to the original binary128 build (387 records with the new tests). The only change is the version string.
- Windows (x87), from the emulation: published centrelines of curved Adaptive channels can move by one `double` ulp. In the repo's fixtures that is the 7 channel records of `plate::adaptive_channels`, whose ctest has no byte pin on them. Rotated or tilted CAD that x87 refused as self-intersecting now prepares. A CAD minimum that sits within x87 rounding of a lattice line (133 in 4 million in the search) moves the domain, and every cell bound with it, by one ulp. No repo fixture changes outcome.
- MSVC (`double`): every row above applies with larger effect. Normals, channel values, `surfaceCells` at large world offsets and the probe outcomes all change to the common result. The `native-msvc` check is dispatch-only and was not run.
- `algorithmVersion`: `adaptive-hmm-0.1.0` becomes `adaptive-hmm-0.1.1` (`libs/core/include/cryo/adaptive_field.hpp`), one bump for P1 and P2. P1 changed curved-section acceptance on every platform, and P2 changes Windows and MSVC acceptance and values. No test, fixture or golden pins the string. `export_stamp` (`knownEngineVersions`, `engineStamp`), `plate_cli_json`, the results panel and `adaptive_plate.cpp`'s provenance read it from `AdaptivePlateField{}`, so they follow. Records that mention `0.1.0` are left as written: the P1 evidence entry in the status table, spec 2D's description of the pre-P2 tree, and the E16 evidence files.

To re-record on the owner's Windows machine after P1 and P2 merge:

1. Run the native battery. With the emulation it passes, and nothing in the repo is byte-pinned to an Adaptive channel result.
2. Any locally kept Adaptive output (an export, a `--dump-plate-json` of an Adaptive run, an E16 `qualify-e16.ps1` summary) now carries `adaptive-hmm-0.1.1`, and curved-channel centrelines can differ by an ulp. A new `qualify-e16.ps1` run is the record for 0.1.1. The committed E16 evidence stays as the 0.1.0 history.
3. Measure the preparation cost (see residual risk 3).

## Residual risks

1. Thresholds remain. Double-double is not exact arithmetic. A configuration whose exact predicate value lies within about `2^{-100}` relative of a tolerance can be decided against exact arithmetic. It is decided the same way on every platform, which is what D-E17-12 requires. The T-junction collinearity test is exact only while the coordinates involved span at most 28 binary orders, so that each float difference is an exact `double`; binary128 allowed 31.
2. libm is outside this step. The three files call no transcendental function on the new type. `std::sqrt` is correctly rounded everywhere. `adaptive_channels.cpp` still calls `std::hypot` on `double` for arc length and normals, and `hypot` is not required to be correctly rounded: glibc, mingw-w64 and the MSVC runtime can differ in the last ulp of `L`. The test fixtures build vertices with `std::sin` and `std::cos` and round them to float.
3. Speed. Double-double is faster than aarch64's software binary128 (here `plate::adaptive_geometry` runs in 0.62 s against 0.89 s, `plate::adaptive_channels` in 1.32 s against 1.72 s). It is slower than hardware x87: the same geometry test with `long double` aliased to hardware `double` runs in 0.09 s. Adaptive geometry preparation on Windows may therefore become several times slower. Solves are unaffected, because the conduction and channel solvers never used `long double`. This needs measuring on the Windows machine.
4. Range. The error-free transformations assume no overflow or underflow. Dekker's split overflows above about `2^{996}`, and the exact refinement sum loses exactness for subnormal coordinates. Geometry in metres stays far inside both limits.
5. MSVC is unexecuted. The determinism argument relies on `/fp:precise` with the forced `fp_contract off` pragma, as the rest of the repo does. MSVC compile and run were not checked here; the mingw-w64 cross build compiles the Windows side.
6. x87 emulation is a model. Boost `cpp_bin_float<64>` reproduces x87 rounding of `+ - * / \sqrt{}` and decimal parsing, but not double rounding through the x87 stack or a precision-control word set to 53 bits. Neither matters after this change, because no x87 arithmetic remains.
