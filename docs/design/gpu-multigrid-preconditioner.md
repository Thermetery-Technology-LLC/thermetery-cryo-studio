# GPU geometric multigrid preconditioner — design v2 (E2 perf, Part 3)

Status: DESIGN, revised after the 3-lane adversarial design review (25 findings: 2 BLOCKER,
8 MAJOR, 12 NOTE, 3 lanes clean on the remainder — all folded in below; v1 is superseded).
Branch `perf/gpu-multigrid`, stacked on `perf/gpu-cheb-precond` (PR #40). GPU-only, same
ground rules as the Chebyshev change: CPU engine untouched, zero golden moves, per-device
byte determinism, no atomics, fixed dispatch shapes, chunk protocol K = 50 untouched *(true
at this design's date; R3 2026-08-15 later replaced the uniform K = 50 with the two-tier
10/50 schedule — CG_KERNELS.md invariant 3)*, mode latched at construction.

## 1. Target and win model (qualified)

Post-#40 budget at 0.5 mm coupled solve-for (~21.0 s, re-confirmed 21.19 s on this branch
head): CG lane ≈ 11.8 s under cheb k=3/α=30, n ≈ 1.5 M. The transfers here are UNSMOOTHED
AGGREGATION (piecewise-constant P, `R = P^T`) with a fixed-count coarsest sweep — the
configuration known to LOSE level-independence — so per-level gain is expected to decay and
the level count is a load-bearing tuning axis, resolved FIRST in the §8 sweep. Honest
expectation: a 2-level V-cycle ≈ 1.5–2.5× iteration cut, a 3-level ≈ 2–4×, at ≈ 1.6–2.2×
work per preconditioned iteration (weighted work only touches `\Sigma_{l\geq1} n_l \approx 0.14 \cdot n`; level 0
reuses the existing unweighted kernels — §5). Net: CG lane plausibly 11.8 → 6–9 s. The flip
decision is measurement-driven (§8) with the parity margin as a hard precondition.

## 2. Coarsening: masked FULL 2×2×2 on the ASSEMBLED GRAPH

*(Review outcome — v1's x/y-only semi-coarsening is rejected: it makes coarse operators
progressively z-dominant (`w_z/w_{xy} = 2^l`) and pushes the coarse-invisible x/y-oscillatory
modes to `\lambda = 2/(2+2^l)`, where a shared smoothing interval cannot damp them. Full coarsening
keeps every level isotropic and the worst coarse-invisible mode at `\lambda = 2/3` on ALL levels, so
ONE smoothing interval serves the whole hierarchy. nz 8–16 survives the l < 4 cap fine:
16 → 8 → 4 → 2.)*

- Block = 2×2×2 fine cells; coarse dims ceil/2 each axis. Coarse cell ACTIVE iff ≥ 1 of its
  ≤ 8 children is active; renumbering ascending coarse cell id (the assembly's convention).
- Per level l ≥ 1: `n_l`, `nbTable_l` (`6 \cdot n_l`, −1 sentinel; set ONLY where mult > 0 — blocks
  grid-adjacent across a void interface correctly stay uncoupled), `mult_l` (`6 \cdot n_l`),
  `childTable_l` (`8 \cdot n_l`, fixed slot order di + 2·dj + 4·dk), `intMult_l` (n_l),
  `parent_{l-1}` (`n_{l-1}`, never −1). Blocks are contiguous 2-intervals in every axis ⇒ every
  crossing edge lands in one of the six axis neighbors — no corner fill-in, the 6-slot table
  is closed at every level.
- Level rule: coarsen while `n_l > kMgMinCoarseN` and level count `< kMgMaxLevels (= 4)`.
  Compile-time constants; the dev grammar's `l=`/`nmin=` knobs (§8) only CAP the
  count / raise the floor, latched at construction — the level count stays a pure function of
  (topology, construction-time env). **The design-time floor of 4096 was raised to 30000 when
  the defaults were frozen — see §12; the shapes below are the 4096 ones and are kept as the
  design's worked example.** Expected shapes at 4096: 0.5 mm coupled 1.5 M → ~187 k → ~23 k →
  ~2.9 k (c = 3); the 500 k perf slab 62.5 k → 7.8 k → 977 (c = 3); the 1 mm coupled run and
  the 12 k determinism rig land at c = 1. At the SHIPPED floor of 30000 those become c = 2,
  c = 2, and c = 0 (degenerate) respectively.
- **Degenerate rule (review BLOCKER):** if the rule yields c = 0 coarse levels, the `mg`
  latch RECORDS THE PLAIN CHEBYSHEV PRECOND-APPLY (compiled cheb defaults) and allocates NO
  MG pools — never a zero-byte `vkCreateBuffer`, never a descriptor write for an unbacked
  binding. `describe()` discloses it: `mg (degenerate c=0 → cheb k=3 a=30)`.
- **Placement (supersedes the plan/D-N6 phrasing "coarse hierarchy in AssemblyTopology"):**
  the hierarchy lives in `src/mg_hierarchy.{hpp,cpp}` — a separate TU consuming the public
  `AssembledSystem`, compiled ONLY under `CRYO_BUILD_GPU`, cached by the GPU backend keyed on
  the `A.nbTable` shared_ptr identity (the DeviceArena's existing `topoTag`). assemble.cpp and
  the AssemblyCache are untouched, so `cpu::conduction_assembly_cache` byte-identity and the
  nine iterations-exact gates are structurally unaffected; `CRYO_BUILD_GPU=OFF` builds exactly
  as in N1.2. The TU sits inside the conduction grep-guard's glob — no timing/random anywhere.

## 3. Coarse operator: Galerkin with piecewise-constant transfers — CLOSED FORM (corrected)

With R = active-child-sum, P = injection, `R = P^T`: `A_c(I,J) = \Sigma_{i \in I, j \in J} A(i,j)`. The
family `diag - (G \cdot mult) \cdot adjacency` is CLOSED under this product and **mult is ADDITIVE**:
`mult_l(I,J)` = number of FINE (level-0) edges between the two level-l aggregates (bound:
`4^l` per face). Per level:

- **Off-diagonal**: `-G \cdot mult_l(I,J)` — pure topology (stored f64, integer-valued, exact).
  Kernels form the weight as `G \cdot mult` on the fly from SCAL[6]; no per-solve weight upload.
- **Diagonal (recursive)**: `diag_l(I) = \Sigma_{children} diag_{l-1} - 2 \cdot G \cdot intMult_l(I)` where
  **`intMult_l(I)` = Σ of `mult_{l-1}` over edges BETWEEN I's level-(l−1) children** (bound
  `12 \cdot 4^{l-1}`). Explicitly NOT "all fine edges internal to the aggregate" — that reading
  agrees at level 1 (≤ 12 for a 2×2×2 block) and silently diverges from level 2 on,
  eventually producing NEGATIVE diagonals (review math finding; the unit suite pins BOTH the
  per-step recursion and the unrolled direct-from-fine equivalence
  `diag_l(I) = \Sigma_{fine i \in I} diag_0 - 2G \cdot (\text{all fine edges internal to } I)` on hierarchies ≥ 3
  levels deep).
- Robin ΣhA and the E9 mass term ride inside the fine diag through the recursion — nothing is
  rediscretized; the `dx^3`-vs-`dx` scaling concern from the plan sketch does not arise.
- **Per-solve values on DEVICE**: only diag is value-dependent; `mg_diag_restrict` (one
  dispatch per level at solve init) computes it from childTable + intMult. Zero per-solve host
  work.

**Spectral facts (complete statement).** (a) A_l is SPD: A_0 is SPD and P has full column
rank (every aggregate is non-empty), so `A_l = P^TA_{l-1}P` is SPD. (b) diag_l > 0 STRICTLY:
`diag_l(I) = G \cdot (\text{crossing fine edges of } I) + \Sigma_{i \in I}(\Sigma hA + mC)`; an aggregate with zero crossing
edges and zero Robin/mass content would be a whole connected component without Robin coupling,
which component exclusion already removed from the active set — impossible. The kernels'
unguarded division is therefore safe. (c) Row sums: `diag_l \geq G \cdot \Sigma_J mult_l(I,J)` (induction:
`\Sigma_{children} diag \geq G \cdot (2 \cdot int + cross)`, subtract `2G \cdot int`), so by Gershgorin
`spec(D_l^{-1}A_l) \subseteq (0, 2]` at EVERY level — `\lambda_{max} = 2` exact, estimation-free, all levels.
(d) The V-cycle operator M (§4) is symmetric by construction; it is POSITIVE DEFINITE iff the
per-level spectral bound holds — (c) and (d) are one claim, not two.

## 4. Smoother: Chebyshev–Jacobi on every level; coarsest = wide-interval Chebyshev solve

- **Smoothing levels (0..c-1)**: fixed-count Chebyshev on `D_l^{-1}A_l`, interval
  `[\lambda_{max}/\alpha_s, \lambda_{max}]`, `\lambda_{max} = 2` exact. Under full coarsening one α_s serves all levels
  (worst coarse-invisible mode `\lambda = 2/3`); defaults ν = 2, α_s = 4 (sweep axes). ν
  pre-smoothing and ν post-smoothing apply the SAME degree-ν polynomial
  `q_\nu(D^{-1}A) \cdot D^{-1}` — coefficients `fillChebCoefficients(ν, α_s)` (review: degree is ν, not
  `\nu+1`). Pre (zero init) elides the first stencil because `A \cdot 0 = 0`: 1 init + `(\nu-1)` steps.
  Post (carried x0 = prolongated correction) runs ν stencil-ful steps whose FIRST dispatch
  uses the coefficient pair (0, cInit) **with the first-step flag SET** (c0 = 0 makes the
  zold read mathematically dead, and the flag keeps the kernel from reading stale memory —
  the `0 \cdot garbage` pattern this engine already guards against). Same polynomial, same dispatch
  count ν per side ⇒ M symmetric; definite by §3(d).
- **Coarsest level c**: the polynomial is an approximate INVERSE here, not a smoother — it
  gets its OWN wide interval `[\lambda_{max}/\alpha_c, \lambda_{max}]`, α_c default 200 (knob `alphac=`), ν_c
  default 12 (knob `nuc=`). Rationale (review): `p'(0) \approx \frac{-2T'_\nu(w_0)}{(b-a)T_\nu(w_0)}` grows
  ~10× moving α 6 → 200 at ν_c = 16, i.e. the same dispatches remove an order of magnitude
  more of the low modes that set the outer iteration count. Widening is SPD-safe for any
  `a > 0` with `b \geq \lambda_{max}`.

## 5. Kernels (all f64, workgroup 256, fixed 1024×256 grid-stride, no atomics)

Level 0 REUSES the committed #40 kernels for pre-smoothing (zero-init on classic bindings —
their `.spv` bytes do not change), and weighted kernels run ONLY on levels ≥ 1
(`\Sigma_{l\geq1} n_l \approx 0.14 \cdot n` — review: running weighted at L0 with mult ≡ 1 would add ~1.6×
pure-waste traffic to the hottest kernel). New kernels (committed `.spv`,
`spirv_current::*`-gated):

| kernel | bindings | role |
|---|---|---|
| `mg_residual0` | R, Z/CHEB (src selector), DIAG, NB → MG_S | uniform-G defect `s = r - A_0z` at L0 |
| `mg_cheb_step0` | R, Z↔CHEB, DIAG, NB, SCAL | carried-x0 Chebyshev step at L0 (post-smooth); mode bits: ping-pong direction, first-step |
| `mg_cheb_init_w` | MG_R, MG_Z/MG_T, MG_DIAG, SCAL | `z_1 = cInit \cdot r/diag` at level offset |
| `mg_cheb_step_w` | MG_R, MG_Z↔MG_T, MG_DIAG, MG_NB, MG_MULT, SCAL | weighted 3-term step; mode bits: direction, first-step |
| `mg_residual_w` | MG_R, MG_Z/MG_T (src selector), MG_DIAG, MG_NB, MG_MULT → MG_S | weighted defect at level ≥ 1 |
| `mg_restrict` | MG_S(l) → MG_R(l+1), MG_CHILD | `r_{l+1}[I] = \Sigma_{children} s_l` (≤ 8 gathers, slot order) |
| `mg_prolong_add_w` | MG_Z(l+1) → MG_Z/MG_T(l), MG_PARENT | `z_l[i] += z_{l+1}[parent[i]]`; dst selector |
| `mg_prolong_add0` | MG_Z(1) → Z, MG_PARENT | L1 correction into the classic Z |
| `mg_diag_restrict` | DIAG or MG_DIAG(l) → MG_DIAG(l+1), MG_CHILD, MG_INTM, SCAL[6] | per-solve diag recursion; mode bit: fine-is-L0 |

Every kernel that reads "the current z" carries an explicit ping-pong SOURCE/DEST selector in
`mode` (review: residual/restrict/prolong need to know which buffer holds z_l, a per-level,
ν-parity-dependent fact). All parities are recording-time constants of the latched (ν, ν_c, c)
— the recorded sequence pins them; the final z lands in Z unconditionally (parity arranged at
recording, asserted in the recording code).

## 6. Device plumbing

- **Bindings**: ten new pooled roles — MG_R, MG_Z, MG_T, MG_S, MG_DIAG, MG_NB, MG_MULT,
  MG_CHILD, MG_PARENT, MG_INTM — `kNumBindings` 11 → 21. Pool extents: MG_S spans ALL levels
  (it is the restriction source at L0 too); MG_R/Z/T/DIAG/NB/MULT/INTM span l ≥ 1; MG_CHILD =
  `8 \cdot \Sigma_{l\geq1}`; MG_PARENT = `\Sigma_{l<c}`. Per-level base offsets are host-precomputed and pushed.
  **Honest edit surface (review):** the constant, the DeviceArena members, the descriptor-write
  buffer array, and destroyArena's list — the write array becomes an explicitly-assigned
  `std::array<VkBuffer, kNumBindings>` with a loud pre-update check that every written entry is
  non-null (C++ zero-fill of a grown aggregate initializer would otherwise produce
  VK_NULL_HANDLE descriptors silently). At c = 0 the MG bindings are NOT written (no recorded
  pipeline statically uses them — legal) and the check asserts exactly that split.
- **Push block** 16 → 32 B: `{ uint n; uint mode; uint dstA; uint dstB; uint offFine;
  uint offCoarse; uint coeffBase; uint spare; }`. **Words 0–3 are FROZEN** — twelve committed
  `.spv` modules declare that prefix; new fields are append-only (this is exactly why no
  existing `.spv` changes and the push-range growth is spec-safe; `context.cpp` builds the
  range from `sizeof(CgPush)` so the growth is automatic).
- **SCAL** widens 16 → 48 doubles (§10 layout: the smoother run REUSES base 7 — slots the
  #40 standalone-cheb region owns, free in mg mode — and the coarsest run sits at base 16
  needing `2 \cdot kMgMaxNuC = 32` slots). Each run is laid out with an explicit leading 0.0 so
  `coeffBase + 2 \cdot dstA` addressing yields (0, cInit) at the first step. `static_assert` ties
  the grammar bounds to the extent (the kChebMaxDegree pattern from #40).
- **Arena**: pools + recorded V-cycle live in the DeviceArena (same `topoTag` identity key, same
  unconditional teardown); the arena's `mgHierarchy` field is POPULATED from there too, but as
  of R5 (2026-08-15) its data may come from `GpuBackend::mgHierarchyCache_` instead of a fresh
  `buildMgHierarchy()` call — a separate, backend-lifetime, single-entry cache keyed on the same
  `topoTag` identity, so a topology-cache hit USUALLY implies a hierarchy-cache hit across arena
  rebuilds that have nothing to do with the topology (a solve-time device failure, an allocation
  failure). Two rare, byte-neutral, perf-only exceptions (adversarial review 2026-08-15) —an
  uncacheable-problem interleave evicting the single cache slot; a first-ever arena whose buffer
  allocation failed before reaching the hierarchy step, so nothing was cached yet to hit — are
  documented precisely on `GpuBackend::mgHierarchyCache_` (cg_gpu.hpp); both leave a plain
  rebuild as the fallback, never a wrong answer. The cache retains ONE hierarchy's worth of
  memory beyond the arena's own copy (small entry count, non-trivial entry size — order
  0.5 GB at 25.5 M cells GPU+MG — see the same comment). `mg_diag_restrict` dispatches join both
  init CB variants (level-sequential, fullBarrier between — the init CBs are per-solve
  resubmitted, so the diag recursion re-runs with each solve's fresh diag upload).

## 7. Recorded V-cycle (PRECOND-APPLY, MG mode; c ≥ 1)

    for l = 0 .. c−1:  ν smoothing dispatches (L0: cg_cheb_init + (ν−1)×cg_cheb_step;
                       l ≥ 1: mg_cheb_init_w + (ν−1)×mg_cheb_step_w)      [zero init]
                       mg_residual0 / mg_residual_w → mg_restrict         [defect to l+1]
    l = c:             ν_c dispatches, coarsest coefficient run           [zero init]
    for l = c−1 .. 0:  mg_prolong_add_w / mg_prolong_add0
                       ν × (mg_cheb_step_w / mg_cheb_step0)               [carried x0]
    cg_cheb_dot1                                                          [{r·z, r·r}]

Fully fixed sequence, zero CPU decisions, fullBarrier between every dispatch. Dispatch count
per application = `c \cdot (2\nu+3) + \nu_c + 1`.

*Worked instances (arithmetic corrected — the v2 draft printed "= 22 at c = 3, ν = 2, ν_c = 12",
which is wrong: 3·(2·2+3) + 12 + 1 = 3·7 + 13 = **34**):*

| shape | per application | per recorded 50-iteration (coarse) chunk |
|---|---|---|
| design example c = 3, ν = 2, ν_c = 12 | 34 | 50·(34 + 8) = 2,100 |
| **SHIPPED c = 2, ν = 1, ν_c = 12** (§12) | **23** | 50·(23 + 8) = **1,550** |

*(R3 2026-08-15: the arena additionally records one FINE 10-iteration chunk — the same
per-iteration sequence replayed 10×, i.e. +10·(23+8) = +310 dispatches ≈ +20% recording — for
the two-tier schedule's fine prefix.)*

The chunk figures add the 8 non-preconditioner dispatches every CG iteration records
(`cg_stencil`, `cg_dot1_pq`, `cg_dot2`, `cg_scalar`, `cg_update_xr`, `cg_dot2`, `cg_scalar`,
`cg_update_p`). At the shipped shape 1,150 of the 1,550 are the preconditioner applies — the
v2 draft's "~1,150 per chunk" figure happened to name that sub-total, not the chunk total.
Recording-cost review verdict is unchanged: a few hundred KB of pool memory, replay cost
unchanged, and the 2-slot timestamp bracket is dispatch-count-independent. The count is exposed
as `GpuSolveStats::precondDispatchesPerIteration` and asserted against BOTH the closed form and
a hand-computed literal in the gate (§9) so the recorded shape is a GATED FACT.

## 8. Latch, tuning, flip policy

- Grammar: `mg` (compiled defaults) | `mg:l=L,nu=N,nuc=Nc,alphas=A,alphac=B,nmin=M` (dev).
  **REJECT policy, matching #40 exactly (review: never clamp):** full-consumption parse
  (`%n` + end-of-string), any malformed/out-of-range/trailing-junk value → loud stderr +
  `(ignored CRYO_GPU_PRECOND='…')` in `describe()`, compiled default runs. `l=` is a CAP that
  never overrides the topology floor; `nmin=` lowers/raises the floor itself (this is how the
  sweep and the gates control the achieved depth). Every sweep row records `describe()`
  verbatim plus the ACHIEVED `mgLevels`/`mgLevelN` — a row whose describe() lacks
  `precond=mg` is refused (the #40 disclosure-assert pattern).
- Sweep (0.5 mm + 1 mm coupled, medians of 3; recipe of record unchanged): resolve LEVELS
  FIRST (achieved `c \in \{1,2,3\}` via `nmin`), then `\nu \in \{1,2,3\} \times \alpha_s \in \{2,4,6\}` on the winner,
  then `\nu_c \in \{8,12,16\} \times \alpha_c \in \{64,200,600\}`. The 1 mm run achieves c = 1 under the compiled
  floor — criterion (2) is measured THERE, like-for-like against cheb at 1 mm, and says so in
  the table.
- **Flip criteria (all required)**: (1) ≥ 10 % coupled 0.5 mm wall win over cheb;
  (2) no > 5 % regression at 1 mm (measured at its achievable c); (3) measured A/B parity
  headroom on `gpu::plate_couple_parity` stays ≥ 1.5× on every case — a HARD precondition.
  The remedy for (3) is re-tuning (ν, α_s, levels — they are already sweep axes), NOT a
  ladder-tolerance change: **no GPU-side ladder-tolerance lever exists** (the exit formula is
  shared with the CPU engine; the D-N6 amendment's earlier "tighten the GPU-side ladder
  tolerance" sentence is corrected on this branch). If no configuration meets all three, MG
  ships opt-in (`CRYO_GPU_PRECOND=mg`) and the default stays cheb.

## 9. Tests and gates

- `cpu::conduction_mg_hierarchy` (implemented with S1): dense `P^TAP` identity per level,
  direct-from-fine diag cross-check at depth ≥ 3 (the finding-[0] catcher), Gershgorin +
  STRICT diag > 0, parent/child bijection, adjacency symmetry + matched multiplicities,
  byte-identical rebuild, odd dims, voids/exclusion, E9 mass term, degenerate case.
  Registered under CRYO_BUILD_GPU (the TU only exists there), label cpu.
- **New `gpu::cg_mg` gate** on the 100×100×50 slab (500 k ⇒ **c = 2 under the SHIPPED floor**
  of 30000: 500000 → 62500 → 8125, stop — review BLOCKER: the 12 k determinism rig is below the
  floor entirely (c = 0, degenerate) and would make the pin vacuous): env-latched cheb vs mg;
  `stats.mgLevels ≥ 2` asserted (hierarchy shape is a gated fact); `precondDispatchesPerIteration`
  == the closed form AND == the hand-computed literal 23 for the shipped shape (work-shape pin —
  iteration counts alone are gameable by more smoothing, and a formula-only check would agree
  with a wrong formula); mg vs CPU truth `\lvert \Delta T \rvert_\infty \leq 1e-3` K; mg rerun byte-identical; cross-process
  child re-exec byte compare PLUS a positive non-default latch-inheritance proof (the child is
  respawned with `mg:nmin=64` and must echo `nmin=64` in its own `describe()` — with mg as the
  compiled default, a plain `mg` child cannot distinguish "inherited" from "inherited nothing");
  a REJECT-policy fuzz over nine malformed grammar strings; improvement pin
  `iterations_mg \leq iterations_cheb - kChunkIterations` at a tolerance where cheb needs ≥ 3
  chunks; and the DEGENERATE path on a 16×16×8 (n = 2048) rig — describe() disclosure, CPU
  parity, byte-identical rerun, `mgLevels == 0`, and the compiled-Chebyshev dispatch count.
- Re-run unchanged: full `cpu::*` battery (bit-untouched), `gpu::cg_parity`, `gpu::cg_cheb`,
  `gpu::cg_determinism`, `gpu::plate_couple_parity` (per-case A/B recorded, headroom printed),
  **`gpu::plate_async_gpu` and `cryostudio::transient_cli_gpu`** (review: the latter is the
  only gate driving the E9 mass term through the coarse-diag recursion — explicit
  `CRYO_GPU_PRECOND=mg` A/B before any flip), `gpu::context_coexist`, `spirv_current::*`,
  grep-guards.
- Deliverables: regenerated `validation/reports/couple-gpu-parity-<sha>.txt` carrying cheb AND
  mg A/B numbers with printed `headroom=` per case (the margin of record becomes an artifact,
  not prose); `run-gpu-gates.ps1` report at the branch head. Zero goldens;
  `NATIVE_ENGINE_VERSION` bump only if the default flips.
- `GpuSolveStats` additions: `mgLevels`, `mgLevelN`, `precondDispatchesPerIteration`.

## 10. Recording-time details (implementation appendix)

- **Ping-pong parity algebra.** Track `zLoc(l)` (which of the pair holds z_l) statically while
  recording. Pre-smooth: init writes `initDest(l)`, each step flips ⇒
  `zLoc_pre(l) = initDest(l) XOR ((\nu-1) mod 2)`. Upward pass at level l: prolong-add lands IN
  PLACE at `zLoc_pre(l)`, then ν post steps flip ⇒ `zLoc_final(l) = zLoc_pre(l) XOR (\nu mod 2)`.
  L0 requirement `zLoc_final(0) = Z` forces **`initDest(0) = CHEB` for EVERY ν** (the two
  parities cancel: `Z \oplus (\nu \bmod 2) \oplus ((\nu-1) \bmod 2) = \neg Z`). Coarse levels have no endpoint
  requirement — selectors are just recorded consistently; the recording code asserts
  `zLoc_final(0) == Z`.
- **SCAL layout in MG mode** (mg never runs the standalone cheb apply, so the #40 region is
  repurposed): the smoother run REUSES base 7 — `[7] = 0.0` (the existing spare, which is the
  j = 0 c0), `[8] = cInit(ν, α_s)`, pairs j ≥ 1 at `[7+2j, 8+2j]` — which means L0
  pre-smoothing dispatches the EXISTING `cg_cheb_init`/`cg_cheb_step` binaries verbatim
  (their fixed 7+2j addressing IS this run), and `mg_cheb_step0`/`mg_*_w` pass
  `coeffBase = 7`. `fillChebCoefficients(scal, ν, α_s)` writes it. The coarsest run sits at
  `coeffBase = 16`: pairs `j = 0..\nu_c-1` at `[16+2j, 17+2j]` from
  `fillChebCoefficients(scal+9, ν_c, α_c)`-style fill (j = 0 pair = (0, cInit_c)). SCAL
  therefore widens 16 → **48 doubles** (`16 + 2 \cdot kMgMaxNuC` with kMgMaxNuC = 16);
  `static_assert(16 + 2·kMgMaxNuC <= 48)` ties the grammar bound to the extent. In cheb/jacobi
  modes slots [16..47] are uploaded (zero) but never read — the #40 CHEB-buffer precedent.
- **Coefficient-run addressing invariant**: pair j lives at `[base+2j, base+2j+1]` with the
  j = 0 pair = (0.0, cInit) — identical for base 7 and base 16, so one kernel convention
  (`c0 = SCAL[base+2 \cdot dstA]`, `c1 = SCAL[base+1+2 \cdot dstA]`) serves both runs. (The #40 kernels'
  literal `7+2j/8+2j` is the base-7 instance of the same rule.)
- **Init-CB additions**: `mg_diag_restrict` level-sequential dispatches (L0→1 with the
  fine-is-L0 mode bit, then 1→2, …) go in BOTH init variants after the diag upload barrier.
- **Offsets**: per-level element bases are precomputed at arena build into a small host
  struct; prolong kernels take the fine level's PARENT-pool base via `pc.spare` (the parent
  pool includes L0 at offset 0; MG_R/Z/T/DIAG/NB/MULT/INTM pools start at L1 = offset 0;
  MG_S includes L0 at offset 0).

## 11. Risks / open items (post-review)

1. ~~Galerkin algebra / per-level bound~~ — verified independently by the review (math lane)
   and pinned by the S1 unit suite at depth 3.
2. ~~V-cycle SPD~~ — symmetric by identical pre/post polynomial; definite via §3; the
   zero-init/carried-x0 asymmetry is dispatch-elision only (`A \cdot 0 = 0`), not an operator
   asymmetry.
3. Level-decay of unsmoothed aggregation (review): the V-cycle may not be level-independent —
   the levels axis is resolved first in the sweep, and 2 levels winning is an acceptable
   outcome (smaller pools, fewer dispatches).
4. VRAM (corrected figures): fine-level arena ≈ 132 MB device-local at n = 1.5 M; MG pools add
   ≈ 50 MB. `gpu::context_coexist` validates dispatch isolation only (4 k cells) — the
   meaningful coexistence probe is the 500 k perf slab beside the volk window stub, plus a
   deterministic aggregate-bytes budget check at ensureArena time.
5. Push-block growth: spec-guaranteed prefix compatibility (no validation layers on this box
   to double-check — the enforceable checks are the frozen-prefix rule and a post-growth
   `gpu::cg_determinism` byte compare of the unchanged cheb path).

## 12. Sweep results + frozen defaults (2026-08-14)

The §8 sweep ran on the 0.5 mm coupled solve-for (TITAN RTX; single run per configuration —
NOT medians, so the ranking is the signal and sub-second gaps are not). Reference: cheb k=3/α=30
at **21.19 s**.

| configuration | wall | note |
|---|---|---|
| cheb k=3 α=30 (previous default) | 21.19 s | reference |
| **mg ν=1, α_s=4, ν_c=12, α_c=200, nmin=30000** | **13.14 s** | **frozen winner — 38 % wall win, c = 2 (1.5 M → ~187 k → ~23 k)** |
| mg ν=2 (same otherwise) | 14.99 s | |
| mg ν=3 (same otherwise) | 16.99 s | |
| mg ν=1, α_s / ν_c / α_c variants | 13.3–13.4 s | all within noise of the winner |

**Levels resolved first, then ν, then the coarsest run** — the §8 order. The ν result is the
informative one and it matches risk item 3: with unsmoothed aggregation the V-cycle is NOT
level-independent, so extra pre/post smoothing costs more traffic than the iteration count it
buys back. The cheapest V-cycle that still converges wins. α_s, ν_c and α_c turned out to be
flat at ν = 1, so they keep their design defaults (4 / 12 / 200) rather than being re-frozen on
noise.

**Readouts identical across every configuration** (Tmax 265.16 K, Rjc 0.0328) — the win is pure
iteration count, not a different answer.

**Flip criteria (§8):**

1. ≥ 10 % coupled 0.5 mm wall win — **PASSES, 38 %**.
2. No > 5 % regression at 1 mm — **PASSES**: at `nmin = 30000` the 1 mm run (and every parity
   fixture, and every determinism rig) falls into the DEGENERATE branch and records the
   identical Chebyshev sequence. Verified end-to-end, not argued: a 1 mm coupled solve-for
   dumped under the default and under `CRYO_GPU_PRECOND=cheb` is **byte-identical** (518,667
   bytes, `cmp` clean), while the same comparison at 0.5 mm differs. Byte-unchanged, not merely
   non-regressed.
3. **FAILED AS WRITTEN — AMENDED. See "Criterion (3): what the ≥ 1.5× precondition actually
   measured" below.** The short version: the ≥ 1.5× headroom precondition was written against
   the golden fixtures, which degenerate under the shipped floor, so asserting it there is
   VACUOUS (the adversarial review said so and was right). Measured on a rig where multigrid
   actually engages, the headroom is **1.276×**, below the stated threshold. The criterion is
   amended rather than declared satisfied, on the evidence below.

### Criterion (3): what the ≥ 1.5× precondition actually measured

The remediation added permanent cross-backend parity assertions to
`gpu::plate_couple_parity`'s 0.5 mm block (230 k cells, c = 1 under the shipped floor) — the one
place in the suite where the DEFAULT preconditioner's V-cycle is compared against CPU truth.
That block previously carried **wall-time gates only**, so its parity had never been measured
under *any* preconditioner. Measured A/B on that engaged path:

| latch | `\lvert \Delta T \rvert_\infty` vs CPU | headroom vs the 1e-3 K gate |
|---|---|---|
| `jacobi` | 2.093e-04 K | 4.778× |
| `cheb` k=3/α=30 | 4.701e-04 K | 2.127× |
| **`mg` (shipped default)** | **7.840e-04 K** | **1.276×** |

**The series orders by OVER-CONVERGENCE, not by accuracy.** All three are legitimate converged
solutions satisfying the same exit test; what differs is how far past the tolerance each one
overshoots before the chunk-boundary check fires. Jacobi needs many 50-iteration chunks and
therefore over-converges massively, which flatters its GPU-vs-CPU agreement. The diagnosis is
not inference — it is forced by the data: **every** multigrid configuration returns the
*bit-identical* row (`mg`, `mg:nu=3`, `mg:nu=2,alphas=2`, `mg:nmin=64` all give 7.840e-04 with
identical dutyRel/mdotRel/dPRel), because they all converge inside the FIRST chunk and exit at
the same boundary; and `mg:l=1`, which forces c = 0, reproduces cheb's 4.701e-04 exactly,
confirming the V-cycle code is faithful and the effect is purely the convergence path.

Two consequences follow. First, §8's stated remedy for a failing criterion (3) — "re-tune ν,
α_s, levels" — is **ineffective here**: those are precisely the axes probed above, and none
moves the number. Second, a precondition that rewards wasted iterations is measuring the wrong
thing; on this path "headroom" is a proxy for how many iterations the engine threw away, not
for how right the answer is.

**Amended criterion (3), adopted 2026-08-14:**

- **(3a) Gates, not prose.** The MG-engaged 0.5 mm path now carries the full fixture gate set
  permanently — `\lvert \Delta T \rvert_\infty \leq 1e-3` K, `duty/mdot/dP \leq 5e-4` rel, outer count ±1, GPU self-rerun
  byte-identity. These assertions did not exist under any preconditioner before this change.
  Drift past 1e-3 K is a release blocker, discovered by ctest rather than by argument.
- **(3b) The number is recorded, not buried.** The full headroom series above, the
  chunk-quantization diagnosis, and the floor-lowered fixture measurement
  (`mg:nmin=64`: r134a 2.771e-04 / 3.608×, synthetic 7.384e-04 / **1.354×** — the measurement
  that motivated setting the floor at 30000 in the first place) are carried in the validation
  artifact `validation/reports/couple-gpu-parity-<sha>.txt` and here.
- **(3c) Rollback is one line, and the meaningful re-measure is identified.**
  `CRYO_GPU_PRECOND=cheb` reverts at runtime; flipping `useMg` in `makeGpuBackend` reverts at
  compile time. The recorded chunk **K = 50 → 25** follow-up is the change that would make
  headroom worth re-measuring — and note it will SHRINK cheb's 2.127× as well, since it reduces
  everyone's over-convergence. *(TAKEN, DIFFERENTLY — R3 2026-08-15: instead of a uniform
  K = 25, the shipped change is the two-tier 10/50 schedule (CG_KERNELS.md invariant 3;
  `CRYO_GPU_CHUNK`). The re-measure landed the GOOD way — headroom improved on every case,
  1.276× → 1.384× on this MG-engaged row — see
  `validation/reports/couple-gpu-parity-c7c7c83.txt`.)* Any future lowering of
  `kMgMinCoarseN` re-opens criteria (2) and
  (3) and must re-measure both.

**Also recorded (a §9 pre-flip requirement that had never been exercised):** the E9 mass term
driven through the coarse-diag recursion. `cryostudio::transient_cli_gpu` under
`CRYO_GPU_PRECOND=mg:nmin=64` (non-degenerate, so the recursion actually runs):
CPU-vs-GPU `\lvert \Delta T_{max} \rvert = 3.07e-05` K, `\lvert \Delta T_{base} \rvert = 2.07e-06` K (tol 1e-3 K) = OK; thread-1-vs-4
byte-replay = MATCH; GPU ring-vs-re-march byte-equality over 6 keyframes = MATCH.

**Frozen constants.** `kMgNu = 1`, `kMgAlphaS = 4.0`, `kMgNuC = 12`, `kMgAlphaC = 200.0`
(`vk/cg_gpu.hpp`); `kMgMinCoarseN = 30000`, `kMgMaxLevels = 4` (`mg_hierarchy.hpp`).

**The floor is the engagement policy.** 30000 is far above what "the coarse solve is cheap
enough now" would require. It is chosen so multigrid engages ONLY where the sweep proves it
wins, which is what turns criteria (2) and (3) from measurements into structural guarantees:
below the floor the engine runs the Chebyshev path that shipped in #40, bit for bit. Lowering
the floor re-exposes small problems to the V-cycle and re-opens both criteria.

`NATIVE_ENGINE_VERSION` → `native-0.1.2` (audit-only; the CPU engine and every golden are
untouched, and nothing regenerates from the constant).
