# E17 P2 — `long double` and epsilon audit

Step P2 of the platform track ([kickoff](../PLAN-E17-kickoff.md), decision D-E17-12: "numerical code may not depend on the width of `long double`"). Status and gate evidence: [e17-document-workflow-status.md](e17-document-workflow-status.md), P2 entry.

Line numbers below are those of `agent/e17-e18-integration` at `32c63f8`, the base of this step.

## Summary

- `long double` appeared in three files under `native/libs` and `native/apps`: `libs/plate/src/adaptive_geometry.cpp` (the Adaptive CAD adapter), `libs/plate/src/adaptive_channels.cpp` (CAD shell volume and curved-channel sections) and `libs/conduction/src/adaptive_mesh.cpp` (one refinement test). Two more files only mention it in a comment (`libs/plate/src/thin_features.cpp`, `libs/plate/include/cryo/plate/thin_features.hpp`). Nothing else uses `long double`, `numeric_limits<long double>`, an `L`-suffixed floating literal, `fmal`, `hypotl` or another `long double` libm call.
- Every arithmetic site in the three files is width-dependent. Measured: with the type aliased to x87 or to `double`, Adaptive results differ from binary128, and acceptance flips. A Waterblock rotated by a few milliradians prepares with binary128 (Linux aarch64) and is refused as self-intersecting with x87 (the Windows toolchain) and with `double` (MSVC). Section-centroid centrelines differ by one `double` ulp between x87 and binary128 in the existing `plate::adaptive_channels` fixtures. The anchored domain minimum, which every published cell bound inherits, differs by one ulp between x87 and binary128 in 133 of 4 million near-lattice CAD minima.
- No floating format decided the shared-vertex excuse correctly, binary128 included. On a probe of 2,394 rotated and translated preparations of the nine CAD fixtures the Adaptive tests use, the old code refused valid solids as self-intersecting 26 times in binary128, 101 times in emulated x87 and 162 times in `double`; the first pass of this step (double-double alone) refused 32. The crossing parameter at a shared vertex is a ratio of triple products of float differences that needs more than 106 bits.
- Fix: no `long double` remains in numerical code. The geometry predicates and curved-channel sections run in a new portable double-double type (`libs/plate/src/double_double.hpp`, about 106 bits, built from IEEE `double` operations only). The shared-vertex and shared-edge excuses, which no tolerance can decide, are decided by exact orientation signs computed with error-free expansions; so is the T-junction collinearity test. The refinement test in `adaptive_mesh.cpp` is decided exactly by an error-free sum of seven doubles. The results are bit-identical on every platform. On the probe the fix refuses no valid solid as self-intersecting ([F] ruling 21). On Linux aarch64 the only outcomes that change from the old binary128 build are those 26 refusals; every other probe preparation and every hashed output of the 112 ctests that reach these files is bit-identical, apart from the four new small-rotation test cases that binary128 refused.
- Cost: on this machine the double-double predicates make Adaptive geometry preparation 3.2 to 7.2 times slower than the old code in hardware `double`, and whole automatic Adaptive runs 1.0 to 2.1 times slower. The E16 default-workload budgets keep their margin. Platform step P5 added filtered predicates with every output unchanged: preparation is now 1.3 to 1.9 times the plain-`double` build and automatic runs 1.05 to 1.17 times (see Cost, "P5: filtered predicates").
- `AdaptivePlateField::algorithmVersion` moves from `adaptive-hmm-0.1.0` to `adaptive-hmm-0.1.1`. That one bump covers P1 and P2, as the [F] ruling requires.

## Method

Nothing here is argued without a run. P1's method was used. Scratch copies of the three files were built outside the repo (`/tmp/claude-1000/.../scratchpad/p2-audit/`), with `long double` replaced by an alias `LD` and `std::abs`, `sqrt`, `floor`, `ldexp` and `isfinite` routed through overloads. Each copy was compiled four ways: native binary128; x87 emulated as Boost `cpp_bin_float<64, digit_base_2, void, int16_t, -16382, 16383>` with expression templates off (64-bit significand, x87 exponent range; decimal `L` literals parsed by Boost at 64 bits, as GCC does for x87); `double` (MSVC's `long double`); and the new `DoubleDouble`. Each was linked ahead of the worktree's static libraries into every ctest executable that contains the three files' symbols.

- Corpus: the 112 ctests whose executable or script reaches `prepareAdaptiveGeometry`, `prepareAdaptiveChannels` or `buildMesh`. Each copy logs an FNV-1a hash of every `GeometryPreparation` (partition, classification, normals, diagnostics, counts), every `AdaptiveChannelPreparation` (centreline, axial edges, bin wall areas, exchange areas, `L`, `cadVolume`) and every `MeshBuild`, with sub-hashes per part, so a difference is attributed to the part that moved.
- Probe: four procedural meshes (24-facet cylinder, Waterblock, SamplePlate, BathPot), each rotated by four angle triples (none; `0.3` rad about z; `(0.2, 0.1, 0.7)`; `(10^{-3}, 2\times10^{-3}, 3\times10^{-3})`) and translated by five offsets up to `(12.5, -7.25, 3.0)` m, rounded to float: 80 preparations.
- Targeted searches for single predicates (refinement threshold, domain anchoring), each evaluating the original expression in the three formats against the new rule.
- Wide probe (added after review, `.../scratchpad/p2-audit/fix/probe.cpp`): the nine CAD fixtures the Adaptive tests use (8 mm box, 16×16×4 mm plate, 24-facet cylinder, through-tunnel block, Waterblock, SamplePlate, BathPot, the 40 mm BathPot mesh and the 60 mm pool mesh), each with the test's policy, rotated about x, y, z and a random axis by `\pm\{10^{-8}, 10^{-7}, 10^{-6}, 3\times10^{-6}, 10^{-5}, 3\times10^{-5}, 10^{-4}, 10^{-3}, 10^{-2}\}` rad (and about a second random axis at `10^{-5}` and `10^{-3}`), translated by `o\,(1, -\tfrac12, \tfrac14)` with `o \in \{0, 0.003, 0.05, -0.7, 1, 12.5, 100\}` m, rounded to float: 2,394 preparations per format, each hashed over cell bounds, classification and boundary normals. The reviewer's probe (180 Waterblock rotations by `10^{-8}` to `10^{-4}` rad about three axes with five offsets) was rerun unchanged.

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
| 95–97 | `incidentOverlap` coplanarity `|n\cdot\delta| > eps\sqrt{(n\cdot n)(\delta\cdot\delta)}` | dependent (decision) | With float vertices `|n\cdot\delta|` can be `10^{-21}` of `|n||\delta|`: such a fold is coplanar under x87 and `double` and not under binary128 | Double-double for the triangles that share one vertex, where it only chooses between the in-plane fan test and the edge-crossing test. Triangles that share an edge: exact coplanarity sign (`orientation3`), no tolerance |
| 103 | Shared-edge fold sign `(e\times x)\cdot(e\times y) > 0` with no tolerance | dependent (decision) | Rounded in every format: a degree-4 polynomial in float differences | Exact: when the free vertex is off the other triangle's plane (exact orientation nonzero) the triangles meet only in the shared edge; when it is exactly in the plane, the fold is the equality of two exact 2-D orientation signs in the dominant projection. Test: an exactly coplanar fold is refused |
| 107–121 | `crosses`: barycentric `u, v, t` against `\pm eps`, and the shared-vertex excuse `|t| \le 4\,eps` or `|t-1| \le 4\,eps` | dependent (decision), and wrong in every format | H, first probe: the rotated Waterblock (`10^{-3}, 2\times10^{-3}, 3\times10^{-3}` rad) and the rotated cylinder (`0.2, 0.1, 0.7` rad) are refused at line 117 under x87 and `double`, where `|1-t|` came out at 906 to `1.1\times10^{5}\,eps` (`double`) and `6.3\times10^{4}` to `2.3\times10^{5}\,eps` (x87); the exact value is 0. Review and wide probe: binary128 and double-double also miss, by `1.5\times10^{3}` to `8.8\times10^{4}\,eps`. t is a ratio of triple products of float differences and needs more than 106 bits. Wide probe, valid solids refused as self-intersecting: binary128 26, x87 101, `double` 162, double-double 32 | Edges incident to the shared vertex are decided exactly, never by t: off the target's plane (exact `orientation3` nonzero) they touch the target only at the shared vertex; in the plane they overlap iff they lie in the target's closed corner (exact 2-D orientations). The edge opposite the shared vertex keeps the double-double barycentric test. Wide probe: 0 refusals. Tests: Waterblock rotated by `10^{-8}` to `3\times10^{-5}` rad about two generic axes prepares; four bipyramids that cross beyond a shared vertex or edge are refused |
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
| 330–344 | T-junction search: exact collinearity `(b-a)\times(p-a)=0` ("exact, never a heal tolerance") and the order of the parameters `s` | dependent (decision) | The products round in x87 and `double` once the coordinates span more than a few binary orders, so a near-collinear vertex can test collinear and split an edge | Exact on every platform: double-double while every coordinate difference is one double (then the products and their difference are exact), otherwise the exact expansion signs |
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

`adaptive_geometry.cpp` and `adaptive_channels.cpp` change `long double` to `Real`, which is `detail::DoubleDouble`. Each change is a type and function-name substitution: `std::abs` becomes `detail::abs`, `numeric_limits<long double>::infinity()` becomes `Real::infinity()`, and `epsilon()` becomes `Real::relativeError`. The decision logic is unchanged, except that the ray directions lose their `L` suffix and the three exact decisions below replace rounded ones. `eps` stays a `Real`, so `1+eps` keeps its meaning.

### Exact excuses for shared vertices and edges (`adaptive_geometry.cpp`, after review)

The first pass assumed that double-double computes the shared-vertex crossing parameter `t` exactly. It does not, and no floating format does: `t` is a ratio of triple products of float differences. [F] ruling 21 requires an exact sign instead.

`detail::Expansion` (in `double_double.hpp`) is a nonoverlapping expansion: an unevaluated sum of doubles in increasing magnitude, grown with TwoSum and scaled with TwoProduct, with zero elimination (Shewchuk, Discrete Comput. Geom. 18, 1997, Grow-Expansion and Scale-Expansion). Sums, differences and products are exact, and the sign of the value is the sign of its largest component. A difference of two coordinates is an exact two-term expansion, so `orientation3(a,b,c,d)`, the sign of `(b-a)\cdot((c-a)\times(d-a))`, and `orientation2`, the sign of a projected 2-D orientation, are the signs of the true determinants. Nothing in them is measured or bounded.

- Two triangles that share one vertex `S`. For an edge `SP` of one triangle against the other (the target, with vertices `S, T_1, T_2`): the line through `S` and `P` meets the target's plane, which contains `S`. If `P` is off that plane (`orientation3(S,T_1,T_2,P) \ne 0`), the line crosses the plane only at `S`, so the edge meets the target only at `S` and is excused. If `P` is exactly in the plane, the edge overlaps the target beyond `S` iff its direction lies in the target's closed corner at `S`: with `o_{12}, o_1, o_2` the exact 2-D orientations of `(S,T_1,T_2)`, `(S,T_1,P)`, `(S,T_2,P)` in the projection that drops the dominant normal component, iff `o_1 o_{12} \ge 0` and `o_2 o_{12} \le 0`. A direction along `ST_1` or `ST_2` is an overlapping edge and is refused. The dominant component is at least `|n|/\sqrt3`, far above the double-double rounding of `n`, so its exact value is nonzero and the projection is nondegenerate. The edge opposite `S` keeps the double-double barycentric test with its `\pm eps` tolerance.
- Two triangles that share an edge `PQ`, with free vertices `x` and `y`. If `y` is off the first triangle's plane, the planes meet in the line `PQ`, and each triangle meets that line only in `PQ`, so they meet only in the shared edge. If `y` is exactly in the plane, they overlap beyond `PQ` iff `x` and `y` lie on the same side of `PQ`: equal exact 2-D orientation signs in the dominant projection (neither is zero, because both triangles are nondegenerate). The old test used a tolerance for coplanarity and a rounded degree-4 fold sign.
- T-junction collinearity in `conformEdges`. A double-double difference of two floats is always exact. When every difference is a single double (`lo = 0`, the usual case) the products in `cross()` and their difference are exact as well, so the zero test is exact; otherwise the three exact `orientation2` signs decide.

Cost of the exact signs: at most 192 expansion terms, and a few terms in practice. On the E16 `sample-e0` workload `orientation3` takes 0.05% of samples (see Cost).

Undecided by design: the edge opposite the shared vertex, the separating-axis tests for triangles that share nothing, and the fan test for triangles within `eps` of coplanar still use double-double with tolerances (residual risk 1). None refused a valid solid on the wide probe.

### Exact refinement test (`adaptive_mesh.cpp`)

`exceedsTarget` keeps its inequality and its tolerance terms and decides them exactly. `exactSumSign` grows a nonoverlapping expansion with TwoSum, dropping zero components (Shewchuk, 1997), and returns the sign of its largest component. The function is about a dozen lines of plain `double` operations, so `libs/conduction` needs no new dependency.

### Tests (each fails without the fix in at least one format)

Mutation runs: the original source compiled in each format, and the first pass of this step, linked with the new tests through H.

| Test | Original, binary128 | Original, x87 | Original, `double` | First pass (double-double only) | This change |
| --- | --- | --- | --- | --- | --- |
| `plate::adaptive_geometry`: Waterblock rotated by `(10^{-3}, 2\times10^{-3}, 3\times10^{-3})` rad prepares with the axis-aligned topology; rotated cylinder is never `SelfIntersection` | pass | fail (both) | fail (both) | pass | pass |
| `plate::adaptive_geometry`: Waterblock rotated by `10^{-8}, 10^{-7}, 10^{-6}, 3\times10^{-6}, 10^{-5}, 3\times10^{-5}` rad about `(0.36, -0.48, 0.8)` and `(-0.6, 0.64, 0.48)` prepares with the axis-aligned topology | fail (4 of 12) | fail (11) | fail (12) | fail (5) | pass |
| `plate::adaptive_geometry`: four bipyramids that cross beyond a shared vertex (L2 pushed `0.05` or `2^{-20}` through face 0; an edge from the shared vertex lying in face 0's plane inside its corner) or fold over a shared edge (exactly coplanar) are refused as `SelfIntersection` with the expected triangle pair | pass | pass | pass | pass | pass |
| `plate::adaptive_geometry`: `DoubleDouble` exactness, error-bound, signed-zero and infinity checks | pass | pass | pass | pass | pass |
| `plate::adaptive_channels`: curved-duct centreline points are the correctly rounded exact section centroids | pass | fail (3 points) | fail (250 points) | pass | pass |
| `cpu::adaptive_mesh`: two near-threshold cubes refine to 512 cells | pass | fail (second cube) | fail (both) | pass | pass |

Further mutations of this change: dropping the shared-vertex test (treating every pair that shares one vertex as disjoint) fails three bipyramid cases, and dropping the exact coplanarity of a shared edge fails the fold case. Dropping the in-plane corner test alone passes: the in-plane overlap also reaches the target's boundary or an opposite edge, where the barycentric test finds it, so the corner test makes that case exact rather than detectable.

The centroid reference in `plate::adaptive_channels` shares no arithmetic with the code under test. With `t = (x - x_0)/(x_1 - x_0)`, `F = a_0 + b_0` and `G = a_1 + b_1`, the centroid ordinate is `N/M` with `N = F(x_1 - x_0) + (x - x_0)(G - F)` and `M = 2(x_1 - x_0)`. A double `c` is its correct rounding iff the exact expansion signs of `N - hM` at the two half-ulp neighbours `h` of `c` bracket zero (ties to even).

The binary128 column of the first rows passes because binary128 happens to resolve those inputs; it is not exact (the second row). These tests fail on the Windows toolchain and under MSVC without the fix. On this machine they guard against a regression to a narrower type or to a rounded excuse.

## What moves, and the version

Measured on the wide probe (2,394 preparations of the nine fixtures) and the reviewer's probe (180 Waterblock rotations), old code in each format against this change:

| Old code in | Wide probe: outcomes that change (of 2,394) | Valid solid refused as self-intersecting → prepares | → refused as unresolved at the requested resolution | Other changes | Same outcome, different bits | Reviewer's probe: self-intersection refusals → prepares / → unresolved (of 180) |
| --- | --- | --- | --- | --- | --- | --- |
| binary128 (Linux aarch64 before) | 26 | 12 | 14 (rotated cylinder) | none | 0 | 16 / 1 |
| x87, emulated (Windows before) | 102 | 57 | 44 (rotated cylinder) | 1 pool60 ambiguity refusal now prepares | 6 (domain bounds) | not run |
| `double` (MSVC before) | 259 | 100 | 62 (rotated cylinder) | 94 unresolved refusals now prepare; 3 change reason | 606 (bounds, normals) | 73 / 1 |
| First pass, double-double | 32 | 18 | 14 (rotated cylinder) | none | 0 | 22 / 1 |

- Linux aarch64: the version string, and the valid solids binary128 refused as self-intersecting. On the wide probe those were rotations by `10^{-8}` to `10^{-2}` rad of the 8 mm box (2), the 16×16×4 mm plate (2), the Waterblock (2) and the 24-facet cylinder (20); on the reviewer's probe 17 Waterblock rotations of `10^{-8}` to `10^{-4}` rad. Twelve and sixteen now prepare; the 15 others are now refused as unresolved at the requested resolution, the same refusal the cylinder gets at neighbouring angles. Every other probe outcome, and every hashed output of the 112-ctest corpus, is bit-identical to the binary128 build (417 corpus records; the 8 that differ are the four new small-rotation cases, which binary128 refused).
- Windows (x87), from the emulation: published centrelines of curved Adaptive channels can move by one `double` ulp. In the repo's fixtures that is the 7 channel records of `plate::adaptive_channels`, whose ctest has no byte pin on them. Rotated or tilted CAD that x87 refused as self-intersecting now prepares or is refused as unresolved. A CAD minimum that sits within x87 rounding of a lattice line (133 in 4 million in the search, 6 of 2,394 probe preparations) moves the domain, and every cell bound with it, by one ulp. No repo fixture changes outcome.
- MSVC (`double`): every row above applies with larger effect. Normals, channel values, `surfaceCells` at large world offsets and the probe outcomes all change to the common result. The `native-msvc` check is dispatch-only and was not run.
- `algorithmVersion`: `adaptive-hmm-0.1.0` becomes `adaptive-hmm-0.1.1` (`libs/core/include/cryo/adaptive_field.hpp`), one bump for P1 and P2. P1 changed curved-section acceptance on every platform, and P2 changes acceptance on every platform and values on Windows and MSVC. No test, fixture or golden pins the string. `export_stamp` (`knownEngineVersions`, `engineStamp`), `plate_cli_json`, the results panel and `adaptive_plate.cpp`'s provenance read it from `AdaptivePlateField{}`, so they follow. Records that mention `0.1.0` are left as written: the P1 evidence entry in the status table, spec 2D's description of the pre-P2 tree, and the E16 evidence files.

What the wide probe still refuses with this change, identically in every format (old binary128, x87, `double`, the first pass and this change):

- 989 `OpenOrNonmanifold` refusals ("An open edge has no paired triangle.") on the five fixtures with T-junctions (through-tunnel 207 of 266, SamplePlate 145, BathPot 209, 40 mm BathPot 209, 60 mm pool 219). These are correct. The fixtures place a vertex exactly on another triangle's edge; after rotation and rounding to float it is no longer on that edge, and the float mesh has a crack. Example: BathPot rotated by `10^{-5}` rad about `(0.36, -0.48, 0.8)` has 8 such vertices at up to `1.09\times10^{-9}` m off their edges (none exactly on), SamplePlate 7 of 8 at up to `1.86\times10^{-9}` m. The collinearity test that would conform them is exact, and the adapter never heals a gap by tolerance.
- 165 `Unresolved` refusals: 140 "Disconnected surface sheets intersect one minimum-resolution leaf" and 25 "Nearest owner-specific CAD boundary normal is ambiguous at a physical edge/corner", 120 of them on the 24-facet cylinder at 0.5 mm. These are resolution refusals, not validity refusals: a tilted face that lies within rounding of a lattice plane, or a sharp edge whose two faces cut a leaf that the edge misses, cannot be certified at the requested minimum cell. At half the minimum cell size 28 of the 165 prepare (all 21 pool60 ambiguities, 4 Waterblock, 2 SamplePlate, 1 cylinder). They are the same cases with the old binary128 code and do not depend on the format.

To re-record on the owner's Windows machine after P1 and P2 merge:

1. Run the native battery. With the emulation it passes, and nothing in the repo is byte-pinned to an Adaptive channel result.
2. Any locally kept Adaptive output (an export, a `--dump-plate-json` of an Adaptive run, an E16 `qualify-e16.ps1` summary) now carries `adaptive-hmm-0.1.1`, and curved-channel centrelines can differ by an ulp. A new `qualify-e16.ps1` run is the record for 0.1.1. The committed E16 evidence stays as the 0.1.0 history.
3. Time `qualify-e16.ps1` against the E16 budgets (see Cost).

## Cost

Measured on this machine (Linux aarch64, GCC 13.3, `-O3`, `-ffp-contract=off`), on the committed code and on three relinked builds of the same test and benchmark executables: the old code with `long double` aliased to hardware `double`, which is an upper bound for the speed of the x87 code it replaces on Windows; the old code in binary128 (software here); and the first pass. Each figure is the minimum wall time of three interleaved runs. Other worktrees shared the machine (load average 11 to 36), so the absolute seconds are observations, and the ratios are the measurement.

| Workload | This change | Old code, `double` | Ratio | Old code, binary128 | First pass |
| --- | --- | --- | --- | --- | --- |
| `plate::adaptive_geometry` (whole test) | 1.17 s | 0.08 s | 14.6 (not like for like: `double` refuses 14 of its preparations early) | 1.90 s | 0.95 s |
| `plate::adaptive_channels` | 1.25 s | 0.77 s | 1.62 | 1.63 s | 1.26 s |
| `plate::adaptive_plate` | 3.26 s | 1.91 s | 1.71 | 4.14 s | 3.25 s |
| `plate::adaptive_pool` | 0.46 s | 0.32 s | 1.44 | 0.54 s | 0.46 s |
| `coupled::adaptive` | 0.41 s | 0.41 s | 1.00 | 0.42 s | 0.41 s |
| E16 benchmark `sample-e0`, fixed mesh: whole Adaptive preparation (`prepareGeometryAndAssignments`) | 211.0 ms | 29.1 ms | 7.24 | 284.6 ms | 191.3 ms |
| same, whole solve path | 329.6 ms | 145.8 ms | 2.26 | 399.9 ms | 309.9 ms |
| E16 benchmark `contact-assembly`: preparation / whole path | 9.2 / 12.2 ms | 2.3 / 5.3 ms | 4.0 / 2.29 | 14.4 / 17.4 ms | 9.3 / 12.3 ms |
| E16 benchmark `curved-cavity`: preparation / whole path (the `double` result differs) | 24.5 / 33.7 ms | 7.7 / 17.0 ms | 3.19 / 1.98 | 38.2 / 47.5 ms | 24.2 / 33.4 ms |
| E16 benchmark `sample-e0`, automatic 0.25 mm path | 4.67 s | 3.18 s | 1.47 | 5.33 s | 4.59 s |
| E16 benchmark `curved-cavity`, automatic 0.25 mm path | 0.283 s | 0.134 s | 2.11 | 0.389 s | 0.285 s |
| `cryostudio::e16_defaults`, whole run | 57.3 s | 54.2 s | 1.06 | 58.9 s | 58.6 s |
| of which LN2 pot / dry-ice pot / Novec / water vacuum bath | 2.15 / 3.00 / 1.67 / 2.55 s | 1.60 / 1.91 / 1.18 / 2.03 s | 1.34 / 1.57 / 1.42 / 1.26 | 2.40 / 3.29 / 1.88 / 2.79 s | 2.17 / 3.04 / 1.70 / 2.59 s |
| of which Waterblock / R404A 14900K pool | 27.4 / 20.5 s | 27.5 / 19.5 s | 1.00 / 1.05 | 27.5 / 20.9 s | 28.0 / 21.0 s |

The benchmark result hashes (`resultFnv1a64`) are identical between this change, the first pass and binary128 on all five benchmark runs; the `double` build differs on the two curved-cavity runs.

Share of the predicates (`perf`, sampling, symbols attributed to `adaptive_geometry.cpp`'s object, where the double-double operations are inlined or emitted): 43% of the fixed-mesh `sample-e0` run (geometry preparation is 211 of 330 ms), 30% of the automatic `sample-e0` run, 4% of `cryostudio::e16_defaults`. Inside geometry preparation the cost is cell-centre classification by ray casting (`Geometry::ray`, about 46%, with the double-double divisions for `u`, `v` and the hit distance), the nearest-boundary-normal search (`Geometry::nearest` and `triangleDistance`, about 30%) and the separating-axis triangle–box test (`triangleBox`, about 20%). The exact excuses cost 0.05%; the first pass and this change differ by noise. `adaptive_channels.cpp` takes 0.1%.

What it means for the E16 budgets. `docs/design/e16-default-workload-evidence.json` sets 60 s wall for the named bath and pool presets and 45 s for the balanced Waterblock, and recorded 1.4 to 2.5 s for the pots, 29.6 s for the R404A pool and a 41.1 s median for the Waterblock on the Windows machine. Here the Waterblock and R404A rows change by 0 to 5%, because their time is the channel and pool solves, and the pots by 26 to 57%, which on the recorded Windows times is at most about 1.5 s. The budgets keep their margin, the Waterblock's included (about 4 s), provided the Windows ratio is no worse than here; the Windows run in "To re-record" step 3 checks that.

Whole Adaptive preparation is 3.2 to 7.2 times the plain-`double` build on the E16 benchmark workloads, above the 1.5 times the review set, while whole automatic runs are 1.0 to 2.1 times. A filtered predicate would recover most of the preparation cost: evaluate each decision in `double` with a static forward error bound, which is valid because the inputs are float coordinates and box bounds and each decision is a fixed polynomial in their differences, and fall back to double-double, or to the exact signs, only when the `double` value lies inside its bound. In order of cost: the ray–triangle test in `Geometry::ray` (the divisions can go: compare the numerators of `u`, `v` and the distance against the determinant's sign and magnitude), the distance comparisons in `Geometry::nearest` and `triangleDistance`, and the separating-axis comparisons in `triangleBox`. Shewchuk's adaptive `orient3d` is the pattern. Built by platform step P5; see "P5: filtered predicates" below.

### P5: filtered predicates

Platform step P5 ([F] ruling 24) adds filtered predicates to `adaptive_geometry.cpp`, built on `agent/e17-e18-integration` at `750efbb`. Every number below is from this machine, as above.

What is filtered. A filter evaluates a decision in plain `double` with a bound that covers the rounding of the `double` evaluation, the rounding of the double-double evaluation and any double-double tolerance, and answers only when the `double` value is farther from the threshold than that bound. Otherwise the unchanged double-double code runs; it is the single fallback, not a copy. A filter decides a comparison or skips a double-double evaluation whose result would change nothing; it never yields a published or carried-forward value. Each bound is derived in a comment in the code from the operand magnitudes (the error model M1 to M3 and one paragraph per site). The bounds are static: permanents of the same expression, computed once per triangle (edges, normal, its permanent, a shape certificate) or per call, with power-of-two constants at least twice the derived ones.

| Site | Decision | `double` evaluation | Fallback when |
| --- | --- | --- | --- |
| `triangleBox` | each of the 13 separating axes: separates, or not | projections relative to the box minimum, permanent bound `Q` per axis plus a world-magnitude term for the double-double centring (`2^{-99}W`, `2^{-92}W^2`, `2^{-88}W^3`) | an axis is within `2^{-47}Q` plus that term of touching, and no other axis certainly separates |
| `rayBox` (BVH node and triangle bounds) | slab interval empty or not | slab parameters with a precomputed reciprocal, 3 roundings | the interval ends are within `2^{-49}` of the largest parameter |
| ray/triangle in `Geometry::ray` | skip, miss, or hit with its winding sign | `det`, `U`, `V`, `D` in numerator form, no division | `\lvert\det\rvert \le 2^{-40}P_{\det}` (near parallel), or any of `u`, `v`, `1-u-v`, `t` within its bound of the threshold; every ambiguous cast falls back |
| nearest-normal prune | node beyond `best(1+\epsilon)` or not | squared box distance, 5 roundings on nonnegative terms | within `2^{-47}` relative of `best` |
| nearest-normal child order | `left <= right` | the same | within `2^{-47}` relative; exact zeros decide exactly |
| nearest-normal triangle | the double-double update would be a no-op | a lower bound on the double-double `triangleDistance`: the plane distance, and, when an edge test certainly fails, the three edge distances | the bound does not exceed `best(1+2^{-51})`; a triangle that may become nearest or tie always runs in double-double |

Not filtered: `edgeBox`, `boundaryOnly`, the contact coverage, the shell volumes, the self-intersection tests of `validate` and the T-junction search of `conformEdges`. None of them takes more than 1% of the fixed-mesh `sample-e0` samples below. `adaptive_channels.cpp` and `adaptive_mesh.cpp` are unchanged.

Identity. Every hashed record is bit-identical to the unfiltered code on `750efbb`, refusals and their reasons included:

- Corpus: the 117 ctests that reach the three files, relinked with instrumented copies (P2's harness; the geometry hash now covers every field of `GeometryPreparation`, including face axes and bounds, the fingerprint, `cadBounds`, owner ids, diagnostic regions and solid ids, and every component count). 503 records (223 geometry, 266 mesh, 14 channel) identical. With this step's new `plate::adaptive_geometry` case: 535 records identical against the base code with an inert stub of the test-only switch.
- Wide probe: the 2,394 preparations of the nine CAD fixtures. Stdout (status, diagnostic code, refused triangle pair, message, hash of cells, classification and normals) and 3,799 full-field records identical, with the filters on and with them forced off.
- Adversarial check, outside the repo: each filter against the double-double decision it shortcuts, on 30 million inputs per site built to sit within a few ulps of the threshold (rays aimed at edges, vertices and the surface, rays nearly parallel to the plane, triangles through a box corner or along a box edge with dyadic coordinates so the exact value is zero, query points on near ties, offsets to `10^4` m). No wrong decision. With every margin divided by `2^{20}` the same check finds wrong decisions at all six sites (26 to 10,257 per 2 million), so it does reach the thresholds.
- In the battery: `plate::adaptive_geometry` prepares eight geometries (a tilted 8 mm box at 12.5 m, a tilted 24-facet cylinder, the cylinder at 100 m, the tilted Waterblock, the SamplePlate at 1 m, a tilted pool, a dyadic box whose faces pass through cell centres, and the three-body contact) with the filters on and forced off, and compares every field bit for bit. It also requires that every site both decided and fell back over that set, and that nothing is counted with the filters off. Shrinking the margins by `2^{40}` fails it (the SamplePlate at 1 m differs).

How often the filters fall back:

| Site | Wide probe: decided | fell back | Corpus: decided | fell back |
| --- | --- | --- | --- | --- |
| `triangleBox` | 14,938,267 | 1,173,992 (7.3%) | 1,261,087 | 284,711 (18.4%) |
| `rayBox` | 213,774,944 | 12,193,517 (5.4%) | 34,293,203 | 2,135,070 (5.9%) |
| ray/triangle | 18,306,076 | 0 | 2,384,955 | 14 |
| nearest prune | 21,444,557 | 1,538,770 (6.7%) | 1,840,705 | 81,277 (4.2%) |
| nearest child order | 13,983,946 | 986,532 (6.6%) | 1,220,352 | 57,947 (4.5%) |
| nearest triangle | 38,520,653 | 8,840,784 (18.7%) | 3,230,604 | 829,467 (20.4%) |

The ray/triangle filter falls back only at a near-parallel triangle or a cast through an edge, a vertex or the surface. No cast on the probe and none in the old corpus came that close; the 14 corpus fallbacks are the new dyadic box, whose cell centres lie on its faces (every such cast is ambiguous, and the double-double code alone reports it). The adversarial check falls back on 11% of its ray/triangle inputs. The nearest-triangle filter falls back most, because it only ever decides "no change": the triangle that becomes nearest, coplanar neighbours whose foot point lies near a shared edge, and true ties all run in double-double. `triangleBox` falls back on faces that lie on a cell plane, which axis-aligned CAD has in quantity (the corpus is mostly that).

Time. Five interleaved runs of each build, minimum and range in brackets; the load average was 12 to 15 from the other worktrees, so the ratios are the measurement. "P2" is this step's base (`750efbb`), "P5" this step, "`double`" the old code with `long double` aliased to hardware `double` and compiled against the current headers (the upper bound for the old x87 speed on Windows, as above).

| Workload | P2 | P5 | `double` | P2 / `double` | P5 / `double` |
| --- | --- | --- | --- | --- | --- |
| E16 `sample-e0`, fixed mesh: preparation (`prepareGeometryAndAssignments`) | 191.3 ms [191.3–194.4] | 52.8 ms [52.8–70.0] | 30.2 ms [30.2–46.6] | 6.33 | 1.75 |
| same, whole solve path | 306.9 ms [306.9–312.2] | 170.6 ms [170.6–188.3] | 147.5 ms [147.5–166.7] | 2.08 | 1.16 |
| E16 `contact-assembly`: preparation / whole path | 9.3 / 12.3 ms | 4.8 / 7.8 ms | 2.5 / 5.4 ms | 3.72 / 2.28 | 1.92 / 1.44 |
| E16 `curved-cavity`: preparation / whole path (the `double` result differs) | 24.3 / 33.5 ms | 10.8 / 20.1 ms | 8.3 / 17.5 ms | 2.93 / 1.91 | 1.30 / 1.15 |
| E16 `sample-e0`, automatic 0.25 mm path | 4.59 s [4.59–4.67] | 3.34 s [3.34–3.41] | 3.17 s [3.17–3.25] | 1.45 | 1.05 |
| E16 `curved-cavity`, automatic 0.25 mm path | 0.283 s [0.283–0.293] | 0.160 s [0.160–0.177] | 0.137 s [0.137–0.150] | 2.07 | 1.17 |
| `plate::adaptive_channels` | 1.27 s | 0.84 s | 0.76 s | 1.67 | 1.11 |
| `plate::adaptive_plate` | 4.72 s | 2.86 s | 2.54 s | 1.86 | 1.13 |
| `plate::adaptive_pool` | 0.45 s | 0.35 s | 0.32 s | 1.41 | 1.09 |
| `coupled::adaptive` | 0.41 s | 0.41 s | 0.41 s | 1.00 | 1.00 |
| `plate::adaptive_geometry` | 1.17 s | 0.85 s | 0.08 s | not like for like | not like for like (P5 adds the on/off identity case, which prepares eight geometries twice, once in double-double alone) |
| `cryostudio::e16_defaults`, whole run | 57.05 s [57.05–58.58] | 53.09 s [53.09–54.63] | 52.65 s [52.65–54.29] | 1.08 | 1.01 |

The benchmark result hashes (`resultFnv1a64`) are identical between P2 and P5 on all five benchmark runs; the `double` build differs on the two curved-cavity runs, as before. A separate baseline run of P2 against `double` earlier the same day (also five interleaved runs) gave the same minima within 4%.

Share of the Adaptive geometry code in `perf` samples (self time of the double-double arithmetic, the filters and the rest of `adaptive_geometry.cpp`, weighted over both core types), P2 then P5: fixed-mesh `sample-e0` 43% then 13.5% (double-double arithmetic 34.5% then 8.5%, the filters 0.8%), automatic `sample-e0` 31% then 8.7%, automatic `curved-cavity` 45% then 18%, `cryostudio::e16_defaults` 8.4% then 1.6%. Before P5, ray casting, the nearest-normal search and `triangleBox` took about 19%, 13% and 6% of the fixed-mesh run (inclusive).

What remains. Preparation is still 1.3 to 1.9 times the plain-`double` build. The remaining double-double time is almost all fallbacks: `triangleDistance` for the nearest-triangle fallbacks, `triangleBox` on lattice-aligned faces, and the ray tests; a filter cannot decide those because the `double` value really is within its error of the threshold, and these are the cases the double-double code exists for. The filters themselves add work that the plain-`double` code never did (the permanents and the world-magnitude terms), and the double-double type still carries the coordinates through the BVH traversal. Whole automatic runs are within 5 to 17% of the plain-`double` build and `cryostudio::e16_defaults` within 1%, so the E16 budgets have their pre-P2 margin back here; on Windows the ratio is still unmeasured (the `qualify-e16.ps1` run listed above). `AdaptivePlateField::algorithmVersion` stays `adaptive-hmm-0.1.1`, because no output changes.

## Residual risks

1. Thresholds remain. Double-double is not exact arithmetic. A configuration whose exact predicate value lies within about `2^{-100}` relative of a tolerance can be decided against exact arithmetic. It is decided the same way on every platform, which is what D-E17-12 requires. The decisions that remain tolerance-based are listed under "Undecided by design" above, plus `triangleBox`, `edgeBox`, `boundaryOnly`, `nearest`, `ray` and the contact coverage. The shared-vertex and shared-edge excuses, the T-junction collinearity test and the refinement test are exact.
2. Division and square root are measured, not proven. `double_double.hpp` says so: the three-quotient division and the Karp–Markstein square root measured at most `1.58u^2` and `2.37u^2` against a 400-bit reference, under the `16u^2` the callers assume, without a proof. Decisions that depend on a division: the barycentric `u`, `v`, `t` of the edge opposite a shared vertex in `crosses`; `edgeBox` and `rayBox` slab parameters; `ray`'s `u`, `v` and hit distance; `triangleDistance`'s edge parameter; `planarCoverage`'s clip fraction; the T-junction parameter order `s`; the domain anchoring `\lfloor (c-a)/h \rfloor`; and, for published values only, the unit normals and the curved-section centroid. Decisions that depend on a square root: the triangle unit normals (and through them `nearest`'s tie and ambiguity tests, `triangleDistance` and the dominant-axis choice, which cannot change an exact sign), the coplanarity tolerance that routes triangles sharing one vertex, and `ray`'s determinant cut-off and hit-distance tolerance. The exact-sign change removed three: the shared-vertex excuse no longer reads `t` (a division), and the shared-edge case no longer uses the square-root coplanarity tolerance or the rounded fold sign.
3. libm is outside this step. The three files call no transcendental function on the new type. `std::sqrt` is correctly rounded everywhere. `adaptive_channels.cpp` still calls `std::hypot` on `double` for arc length and normals, and `hypot` is not required to be correctly rounded: glibc, mingw-w64 and the MSVC runtime can differ in the last ulp of `L`. The test fixtures build vertices with `std::sin` and `std::cos` and round them to float.
4. Speed. See Cost: after P5's filters, Adaptive geometry preparation is 1.3 to 1.9 times the plain-`double` bound (3 to 7 times before P5); the Windows ratio is unmeasured. The filters rest on the same double-double error bound as the code they shortcut, division and square root included (risk 2).
5. Range. The error-free transformations assume no overflow or underflow. Dekker's split overflows above about `2^{996}`, the exact refinement sum loses exactness for subnormal coordinates, and an expansion product of four float differences underflows below about `2^{-900}`. Geometry in metres stays far inside these limits.
6. MSVC is unexecuted. The determinism argument relies on `/fp:precise` with the forced `fp_contract off` pragma, as the rest of the repo does. MSVC compile and run were not checked here; the mingw-w64 cross build compiles the Windows side.
7. x87 emulation is a model. Boost `cpp_bin_float<64>` reproduces x87 rounding of `+ - * / \sqrt{}` and decimal parsing, but not double rounding through the x87 stack or a precision-control word set to 53 bits. Neither matters after this change, because no x87 arithmetic remains.
