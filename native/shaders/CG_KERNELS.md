# CG kernel set — [F] contract for the N1.3 GPU engine (D-N6)

Twenty-one f64 compute kernels implementing preconditioned CG on the voxel-conduction system
`A·x = b`, where (fdm.ts assembly, uniform material + uniform dx):

- `A[i][i] = DIAG[i]`  (diagBase + Robin `\Sigma hA` — assembled/scattered before the solve)
- `A[i][nb] = −G` for each of `\leq 6` active neighbors (G = k·dx, one scalar for the whole grid)

## Determinism invariants (binding — the byte-identical-rerun gate depends on them)

1. **Fixed dispatch shape, always.** Elementwise/partial kernels dispatch exactly
   `NGROUPS = 1024` workgroups × 256 lanes with an internal grid-stride loop, REGARDLESS of
   n. `cg_dot2` dispatches exactly 1 workgroup. Never size dispatches from n.
2. **No atomics anywhere.** Reductions are per-thread ordered grid-stride accumulation →
   fixed-shape shared-memory binary tree → one partial per workgroup → `cg_dot2` tree.
3. **α/β/rz/pq/rr never leave the device** except the chunk-boundary `rr` readback (8 bytes,
   once per chunk) and the final scalars. Convergence tests happen ONLY at chunk boundaries,
   so the iterate sequence is a pure function of the inputs. *(Amended R3, 2026-08-15: chunk
   length follows the deterministic TWO-TIER schedule — K = 10 fine chunks while fewer than 50
   iterations have executed, K = 50 coarse chunks after, so the boundary set is
   {10, 20, 30, 40, 50, 100, 150, …}, a strict superset of the original multiples-of-50 set.
   The schedule is a pure function of (executed-iteration count, the CRYO_GPU_CHUNK
   construction latch) — it reads no device data, so the purity claim above is unchanged.
   `CRYO_GPU_CHUNK=uniform` latches the original single-K=50 schedule.)*
   *(Amended E19 run window, lead ruling 39: while a solve monitor is installed, and the fine command buffer
   exists, each coarse chunk is submitted as `50 / K_{fine}` submissions of the fine command buffer
   — the same iterations in the same order — and its `rr` copy-out is also read after each
   sub-submission but the last. That readback goes to the monitor only: no convergence test
   runs there and nothing is recorded, so the boundary set, the iterate sequence and the purity
   claim above are unchanged; the split depends only on whether a monitor is installed and on
   the latch.)*
4. Command buffers are pre-recorded per chunk shape and resubmitted (no per-iteration CPU
   decisions inside a chunk). *(R3: two chunk shapes exist per arena — one coarse, one fine —
   each recorded once and resubmitted unchanged; the invariant binds both.)*

5. **Solver arithmetic is explicitly qualified end-to-end.** Keep `precise` on all
   floating-point destinations in the CG/MG shaders, including SSBO members and shared
   reduction arrays. Qualifying only selected local accumulators left arithmetic
   unconstrained and failed a later clean release run. `shader::fp_contract` inspects the
   committed SPIR-V and requires `NoContraction` on every floating binary arithmetic result.
   The gate rejects the earlier partially qualified binaries. C++ flags do not apply to
   GLSL; regenerate committed binaries on shader changes. Both coupled parity modes
   require three byte-identical same-device solves.

## Descriptor set (one layout, one set for the whole solve; std430 SSBOs)

| binding | name | type        | size        | contents |
|---------|------|-------------|-------------|----------|
| 0 | X    | double[]    | n           | solution (device-resident across outer iterations — warm start = don't touch) |
| 1 | R    | double[]    | n           | residual |
| 2 | Z    | double[]    | n           | preconditioned residual `M⁻¹r` (`r/diag` in Jacobi mode; the final Chebyshev iterate `z_k` otherwise) |
| 3 | P    | double[]    | n           | search direction |
| 4 | Q    | double[]    | n           | `A·p` |
| 5 | DIAG | double[]    | n           | full diagonal (> 0 for every active cell; plain division, matching the TS solver) |
| 6 | B    | double[]    | n           | RHS |
| 7 | NB   | int[]       | 6·n         | neighbor ACTIVE indices, −1 sentinel; fixed order (−x, +x, −y, +y, −z, +z) — the fdm.ts nbTable order |
| 8 | PART | double[]    | 2·NGROUPS   | partials; slots [0, G) primary, [G, 2G) secondary (fused dual reductions) |
| 9 | SCAL | double[]    | 48          | device scalars + the Chebyshev coefficient runs — slot map below |
| 10 | CHEB | double[]   | n           | Chebyshev recurrence ping-pong partner of Z (untouched in Jacobi mode) |
| 11 | MG_R | double[]    | `\sum_{l \geq 1} n_l` | pooled per-level residual r_l |
| 12 | MG_Z | double[]    | `\sum_{l \geq 1} n_l` | pooled per-level correction z_l (primary of the coarse ping-pong pair) |
| 13 | MG_T | double[]    | `\sum_{l \geq 1} n_l` | pooled coarse ping-pong partner of MG_Z |
| 14 | MG_S | double[]    | `n + \sum_{l \geq 1} n_l` | pooled per-level defect `s_l = r_l − A_l z_l`; spans **all** levels (it is the restriction source at level 0 too, so level 0 sits at offset 0 and every `l \geq 1` base is shifted by n) |
| 15 | MG_DIAG | double[] | `\sum_{l \geq 1} n_l` | pooled coarse diagonals, recomputed per solve by `mg_diag_restrict` |
| 16 | MG_NB | int[]      | `6 \cdot \sum_{l \geq 1} n_l` | pooled coarse neighbor tables, LEVEL-LOCAL indices, −1 where the Galerkin coupling is zero; same −x,+x,−y,+y,−z,+z order |
| 17 | MG_MULT | double[] | `6 \cdot \sum_{l \geq 1} n_l` | pooled edge multiplicities; the Galerkin weight is `G·mult`, formed on the fly |
| 18 | MG_CHILD | int[]   | `8 \cdot \sum_{l \geq 1} n_l` | pooled child tables, indexed by the COARSE cell, fixed slot order `di + 2·dj + 4·dk`, −1 = empty |
| 19 | MG_PARENT | int[]  | `\sum_{l < c} n_l` | pooled parent maps; spans the levels that HAVE a parent (level 0 included, at offset 0) — never −1 |
| 20 | MG_INTM | double[] | `\sum_{l \geq 1} n_l` | pooled `intMult_l`, the telescoping term of the diag recursion |
| 21 | GF   | double[]    | 6·n         | E13/P1 per-face conductances, `nbTable` order (host `AssembledSystem::Gf`: `dx·harmonic(k)` per face, TIM faces in series) — read ONLY by the three `_gf` fine kernels |
| 22 | DIAGT | double[]   | n           | E13/P1 the TRUE diagonal `Σ_f GF + ΣhA (+ mC)` for the `_gf` fine kernels; on a per-face arena binding 5 (`DIAG`) carries the SCALAR-family diagonal `G·deg + ΣhA (+ mC)` for the preconditioner instead |

Bindings 11..20 are backed ONLY when a multigrid V-cycle is actually recorded (`c \geq 1`). In
Jacobi, Chebyshev and DEGENERATE-multigrid arenas they are left unwritten, which is legal
precisely because no recorded pipeline statically uses them. Per-level base offsets are
host-precomputed and PUSHED (`offFine`/`offCoarse`/`spare`); the pools are never re-bound.

Bindings 21..22 (E13/P1, D-E13-6) are backed ONLY on a PER-FACE arena — one whose assembled
system carries `Gf`. There the three FINE kernels are recorded as their `_gf` siblings
(`cg_stencil_gf`, `cg_init_residual_gf`, `cg_true_residual_gf`: identical stencils reading
`GF[6i+k]` for `G` and `DIAGT` for `DIAG`), so the outer PCG iterates the TRUE per-face
operator, while EVERY preconditioner kernel (Jacobi `cg_precond_dot1`, the Chebyshev run, the
whole multigrid V-cycle incl. `mg_diag_restrict`) is untouched and keeps the scalar family
(`DIAG` = scalar-family diagonal, `SCAL[6] = G`). The preconditioner is therefore inexact for a
per-face problem — PCG still converges to the true solution; only the iteration count moves —
and every coarse diagonal stays positive even when a TIM face makes some `GF ≪ G`. The scalar
`.spv` bytes are untouched (the `spirv_current`, parity and determinism rigs see no change);
`gfActive` is part of the arena key because the recorded pipelines differ. `GF`/`DIAGT` are
per-solve VALUES, staged after the scalar regions and copied in both init variants.

`SCAL` slot map: `[0]=rz` (current), `[1]=rzOld`, `[2]=pq`, `[3]=alpha`, `[4]=beta`,
`[5]=rr` (chunk-boundary readback target), `[6]=G` (off-diagonal conductance), `[7]=spare`,
`[8]=cInit`, `[7+2j]/[8+2j] = c0_j/c1_j` for Chebyshev stencil step j = 1..k−1 (host-
precomputed, pure functions of the latched (k, α) — see the Chebyshev section).
Host initializes `SCAL = \{0, \ldots, 0, G, 0, cInit, c0_1, c1_1, \ldots\}` once per solve.

A **coefficient RUN** generalizes that layout: a run based at slot `base` puts pair j at
`[base+2j, base+1+2j]`, with the j = 0 pair pinned to `(0.0, cInit)` so one kernel convention
(`c0 = SCAL[coeffBase + 2·dstA]`, `c1 = SCAL[coeffBase + 1 + 2·dstA]`) serves every step, and a
carried-x0 first step reads `c0 = 0`. The classic Chebyshev slots above ARE the base-7 instance
of that rule. In multigrid mode base 7 carries the shared pre/post SMOOTHER run of degree ν
(the standalone Chebyshev apply never runs, so its region is free) and base 16 carries the
COARSEST run of degree ν_c, which is why SCAL widened 16 → 48 doubles
(`16 + 2·kMgMaxNuC`, static_asserted). In Jacobi/Chebyshev modes slots [16..47] are uploaded
zero and never read.

Push constants (32 bytes, shared block):
`{ uint n; uint mode; uint dstA; uint dstB; uint offFine; uint offCoarse; uint coeffBase;
uint spare; }`. **Words 0–3 are FROZEN**: the twelve CG/Chebyshev `.spv` modules declare
exactly `{n, mode, dstA, dstB}`, and a shorter declared block is a valid PREFIX of a longer
pushed range — so growing the range changed none of their bytes (the `spirv_current`
byte-compare gate proves it). New fields are APPEND-ONLY: never reorder, never repurpose,
never insert. `offFine`/`offCoarse` are ELEMENT offsets into the pooled MG buffers (kernels
apply their own ×6 / ×8 scaling); `coeffBase` is the first SCAL slot of the dispatch's
coefficient run; `spare` currently carries the fine level's base in whichever pool has the
extra level-0 block (MG_PARENT for the prolong kernels, MG_S for `mg_residual_w`). Only `n` is
meaningful for most classic kernels; `cg_dot2`/`cg_scalar` use the rest as documented in each
source header.

## Per-iteration sequencing (engine responsibility)

```
init (once):  [multigrid only] mg_diag_restrict × c, level-sequential, in BOTH init variants
              cg_init_residual        r = b − A·x            (warm start: x as-is)
              PRECOND-APPLY           z = M⁻¹r; PART ← {r·z, r·r} partials  (mode-dependent —
                                       Jacobi: cg_precond_dot1; Chebyshev / multigrid: below)
              cg_dot2 (mode 1)        SCAL[rz], SCAL[rr] ← tree(PART)
              host: SCAL[beta] = 0    (via the initial SCAL upload)
              cg_update_p             p = z + β·p  (β = 0 ⇒ p = z)

iterate ×K:   cg_stencil              q = A·p
              cg_dot1_pq              PART ← p·q partials
              cg_dot2 (mode 0, dstA=pq)
              cg_scalar (mode 0)      α = rz/pq (pq = 0 ⇒ α = 0)
              cg_update_xr            x += α·p; r −= α·q
              PRECOND-APPLY           z = M⁻¹r; PART ← {r·z, r·r}  (mode-dependent, as init)
              cg_dot2 (mode 1, dstA=0 (rz), dstB=5 (rr))
                                       — writes the NEW rz directly into SCAL[0]; the OLD rz
                                       survives in SCAL[1] until cg_scalar mode 1 consumes it
                                       and rotates (ordering rule below)
              cg_scalar (mode 1)      β = rz_new/rz_old; rzOld ← rz_new
              cg_update_p             p = z + β·p

chunk end:    readback SCAL[rr] (8 B); host tests convergence; continue or stop.
final:        cg_true_residual + cg_dot2 (mode 0, dstA=rr) for the honest ‖b−Ax‖² report.

E13/P1:       on a per-face arena `cg_init_residual`, `cg_stencil` and `cg_true_residual` are
              their `_gf` siblings (bindings 21/22); the sequence is otherwise identical.
```

Ordering subtlety the engine MUST honor: `cg_scalar (mode 1)` computes β from
`SCAL[0]/SCAL[1]` and then rotates `SCAL[1] ← SCAL[0]`. Therefore the new `rz` must be in
`SCAL[0]` and the previous iteration's in `SCAL[1]` when it runs — i.e. `cg_dot2 (mode 1)`
writes `dstA = 0` (rz) and `dstB = 5` (rr), and `cg_scalar (mode 1)` runs immediately after.
At iteration 0 the init sequence leaves `rz` in SCAL[0]; the first loop iteration's
`cg_scalar (mode 0)` uses it directly, and the first `mode 1` sees SCAL[1] = rz_init because
`cg_dot2` in init wrote dstA = 0 and the engine copies 0→1 by running `cg_scalar (mode 2)`
(pure rotate) once at init end.

## Numerical conventions

- Per-thread accumulation order is the grid-stride visit order (i, i+S, i+2S, …) — fixed.
- `cg_dot2` loads 1024 partials as 4 sequential adds per lane (t, t+256, t+512, t+768 in
  that order), then the 256-lane tree. Fixed shape for any NGROUPS = 1024.
- Inactive-neighbor handling is branch-per-slot on the −1 sentinel (no gather compaction —
  memory-bound anyway, and the branch pattern is data-fixed).
- Double literals use the GLSL `lf` suffix; extension `GL_ARB_gpu_shader_fp64 : require`
  (probe-proven on the 6800M driver; supersedes D-N6's draft mention of
  GL_EXT_shader_explicit_arithmetic_types — the committed kernels are the truth).
- **Residual-report semantics (as-built, N1.3):** the GPU engine's `sol.residual` is the
  honest TRUE residual from cg_true_residual, while the CPU engine reports the recursive
  CG residual (matching the TS solver). Both satisfy the identical tolerance-exit formula;
  the difference is report-only and documented in cg_gpu.hpp. CG breakdown (`pq \leq 0`) is a
  harmless fixed point on the GPU (the α = 0 kernel guard) and non-finite rr is flagged at
  chunk boundaries — never a mid-chunk readback.

## Chebyshev–Jacobi preconditioner (rollback reference + the small-problem path)

*Shipped as the default 2026-08-13; superseded as the default by the multigrid V-cycle below on
2026-08-14. It remains load-bearing: `CRYO_GPU_PRECOND=cheb` is the rollback/A-B reference, AND
every problem below the multigrid coarsening floor records exactly this sequence (the DEGENERATE
rule), which is why the parity fixtures and determinism rigs are byte-unchanged by the flip.*

Three additional kernels implement `M⁻¹r` = a k-step Chebyshev iteration on `D⁻¹A·z = D⁻¹r`
(zero initial guess) over the FIXED interval `[λmax/α, λmax]` with `λmax = 2` — the exact
Gershgorin bound on `D⁻¹A` (`diag \geq G \cdot deg`, all off-diagonals −G), so no eigenvalue estimation
ever runs. `M⁻¹ = D^{−1/2} p(S) D^{−1/2}` with `p > 0` on all of `(0, 2]` for every admitted
k — and on all of `(0, ∞)` for ODD k, including the shipped k = 3. Even k (dev grammar only)
cross zero just above `λmax + λmin`, so their SPD rests entirely on the Gershgorin bound
`spec(D⁻¹A) ⊆ (0, 2]`, which the assembly guarantees for all Robin `h \geq 0` (no caller emits
h < 0). α only tunes efficiency. Frozen after the 2026-08-13 sweep: k = 3,
α = 30 (`cg_gpu.hpp` kChebDegree/kChebAlpha). The mode is latched before any recording, keeping
the iterate sequence a pure function of inputs + construction-time env; the full
`CRYO_GPU_PRECOND` grammar (all five forms) is documented in the multigrid section below.

```
PRECOND-APPLY (Chebyshev, replaces cg_precond_dot1 wherever the sequence says so):
              cg_cheb_init  (mode = parity)   z1 = cInit·r/diag  → Z or CHEB
              cg_cheb_step  (j = 1 … k−1)     zout = zin + c0_j·(zin − z_{j−1}) + c1_j·rhat,
                                              rhat = (r − A·zin)/diag; ping-pong Z↔CHEB;
                                              mode bit0 = direction, bit1 = first step
                                              (z_{j−1} = 0); dstA = j → SCAL[7+2j]/[8+2j]
              cg_cheb_dot1                    PART ← {r·z, r·r} over the final z (in Z)
```

Parity is arranged host-side so z_k always lands in Z (init writes Z iff k−1 is even);
`cg_update_p` and everything downstream are unchanged. The step kernel gathers ONLY from the
source buffer and read-modify-writes its own index in the destination — race-free under the
standard full barriers. All three kernels keep the fixed 1024×256 dispatch, the fixed gather
order, the fp64 `lf` conventions, and NO atomics. In Jacobi mode (env rollback) the CHEB
buffer and SCAL[8..15] are uploaded but never read, and the recorded sequence is the
pre-Chebyshev one verbatim.

## Geometric-multigrid V-cycle preconditioner (default)

Nine additional kernels implement `M⁻¹r` = ONE V-cycle of a geometric multigrid over the
ASSEMBLED graph. Full design: `docs/design/gpu-multigrid-preconditioner.md` (§3–§7 summarized
here; §12 records the sweep that froze the constants). Default since 2026-08-14.

**Hierarchy (host, `src/mg_hierarchy.{hpp,cpp}`).** Masked FULL 2×2×2 coarsening — coarse dims
`ceil/2` on every axis, a coarse cell active iff `\geq 1` of its `\leq 8` children is active, renumbered
ascending coarse cell id. Full (not semi-) coarsening keeps every level isotropic, so the worst
coarse-invisible mode stays at λ = 2/3 on ALL levels and ONE smoothing interval serves the whole
hierarchy. Coarsening continues while `n_l > kMgMinCoarseN` and the level count `< kMgMaxLevels`.
The hierarchy is a pure function of (grid dims, active map, nbTable), built with the DeviceArena
and cached under the same `topoTag`; assemble.cpp and the AssemblyCache are untouched.

**Coarse operator — closed form, no rediscretization.** With piecewise-constant transfers
(R = active-child-sum, P = injection, `R = P^T`) the Galerkin product `A_c = PᵀAP` keeps the family
`diag − (G·mult)·adjacency`, and `mult` is ADDITIVE:

- off-diagonal `A_l(I,J) = −G · mult_l(I,J)`, where `mult_l` counts FINE (level-0) edges between
  the two level-l aggregates — pure topology, integer-valued, stored f64 exactly, uploaded ONCE;
  the kernels form `G·mult` on the fly from SCAL[6], so no per-solve weight upload exists;
- diagonal `diag_l(I) = Σ_{children} diag_{l−1} − 2·G·intMult_l(I)`, where `intMult_l(I)` sums
  `mult_{l−1}` over edges BETWEEN I's level-(l−1) children — the telescoping term, explicitly
  NOT "all fine edges internal to I" (that reading agrees at level 1 and diverges from level 2
  on, eventually producing NEGATIVE diagonals). Unrolled it equals the direct Galerkin value.
  Robin `\Sigma hA` and the E9 mass term ride inside the fine diag through the recursion.

Diag is the ONLY value-dependent coarse quantity, so it is restricted ON DEVICE by
`mg_diag_restrict` — one dispatch per level, level-sequential with a full barrier between, in
BOTH init command-buffer variants (the init CB is resubmitted per solve).

**Spectral facts.** `A_l` is SPD (`A_0` SPD, P full column rank). `diag_l > 0` STRICTLY:
`diag_l(I) = G·(crossing fine edges) + Σ_{i∈I}(ΣhA + mC)`, and an aggregate with neither would
be a whole component without Robin coupling, which component exclusion already removed — so the
kernels' unguarded division is safe. Row sums give `diag_l ≥ G·Σ_J mult_l(I,J)` by induction,
hence `spec(D_l⁻¹A_l) ⊆ (0, 2]` at EVERY level: **λmax = 2 exact, estimation-free, all levels**,
exactly as at level 0. The V-cycle operator is symmetric by construction (identical degree-ν
polynomial pre and post) and positive definite by that bound.

**Smoothers.** Levels 0..c−1 run a fixed-count degree-ν Chebyshev on `D_l⁻¹A_l` over
`[λmax/α_s, λmax]`. Pre-smoothing has a zero initial guess, so it elides the first stencil
(`A·0 = 0`): 1 init + (ν−1) steps. Post-smoothing carries the prolongated correction as x0 and
runs ν stencil-ful steps whose FIRST dispatch takes the run's `(0, cInit)` pair WITH the
first-step flag set — c0 = 0 makes the `zold` read mathematically dead and the flag keeps the
kernel from reading stale memory at all. Same polynomial, same dispatch count per side ⇒ M
symmetric. **Level 0 reuses the committed unweighted kernels** (`cg_cheb_init`/`cg_cheb_step`
for pre-smoothing, `mg_cheb_step0` for post) — no `mult ≡ 1` array is ever materialized, and the
weighted kernels touch only `Σ_{l≥1} n_l ≈ 0.14·n`. The COARSEST level c is not a smoother but an
approximate INVERSE: its own WIDE interval `[λmax/α_c, λmax]` at degree ν_c.

| kernel | role |
|---|---|
| `mg_residual0`     | uniform-G defect `s = r − A₀z` at level 0 → MG_S (mode bit0 = z is in Z / CHEB) |
| `mg_cheb_step0`    | carried-x0 Chebyshev step at level 0 (run coefficients); bits: direction, first-step |
| `mg_cheb_init_w`   | `z₁ = cInit·r/diag` on a pooled `level \geq 1` (mode bit0 = dest MG_Z / MG_T) |
| `mg_cheb_step_w`   | weighted (G·mult) three-term step, `level \geq 1`; bits: direction, first-step |
| `mg_residual_w`    | weighted defect at `level \geq 1` → MG_S at `pc.spare` |
| `mg_restrict`      | `r_{l+1}[I] = Σ_children s_l` (`\leq 8` gathers, ascending slot order) |
| `mg_prolong_add_w` | `z_l[i] += z_{l+1}[parent[i]]`, `level \geq 1`; bit0 = fine dest, bit1 = coarse source |
| `mg_prolong_add0`  | the level-1 correction added into the classic Z / CHEB |
| `mg_diag_restrict` | the per-solve diag recursion (mode bit0 = the fine level is level 0) |

Every kernel that touches "the current z" carries an explicit ping-pong SOURCE/DEST selector in
`mode`: the parity is a recording-time constant of the latched (ν, ν_c, c), never inferred on
device. All nine keep the fixed 1024×256 dispatch, fixed gather/slot order, the `lf`
conventions, and NO atomics.

```
PRECOND-APPLY (multigrid, c ≥ 1):
  for l = 0 .. c−1:   ν smoothing dispatches, ZERO init
                        L0:    cg_cheb_init (dest CHEB) + (ν−1)×cg_cheb_step
                        l ≥ 1: mg_cheb_init_w (dest MG_T) + (ν−1)×mg_cheb_step_w
                      mg_residual0 / mg_residual_w        → MG_S at this level's base
                      mg_restrict                         → MG_R at level l+1
  l = c:              ν_c dispatches on the COARSEST run (coeffBase = 16), zero init
  for l = c−1 .. 0:   mg_prolong_add_w / mg_prolong_add0  (adds IN PLACE at z_l's buffer)
                      ν × mg_cheb_step_w / mg_cheb_step0  (carried x0, coeffBase = 7)
  cg_cheb_dot1                                            PART ← {r·z, r·r} over z in Z
```

Fully fixed sequence, zero CPU decisions, `fullBarrier` between every dispatch. **Dispatch count
per application = `c·(2ν+3) + ν_c + 1`** — exposed as `GpuSolveStats::precondDispatchesPerIteration`
and asserted against this closed form by `gpu::cg_mg`, so the recorded work shape is a gated fact
(iteration counts alone are gameable by more smoothing).

*Ping-pong parity.* Track `zLoc(l)` while recording: pre-smoothing gives
`zLoc_pre(l) = initDest(l) ⊕ ((ν−1) mod 2)`; prolong-add lands IN PLACE there; ν post steps flip
again, so `zLoc_final(l) = zLoc_pre(l) ⊕ (ν mod 2)`. The downstream CG reads Z, so
`zLoc_final(0) = Z` is required — which forces `initDest(0) = CHEB` for EVERY ν (the two
parities cancel). Coarse levels have no endpoint requirement. The recording code asserts the
level-0 endpoint and hard-fails the arena build (degrading that solve to the CPU engine) rather
than shipping a V-cycle whose z landed in the wrong buffer.

**Degenerate rule.** If the hierarchy yields c = 0 the `mg` latch records the PLAIN CHEBYSHEV
apply at the compiled k/α, allocates NO multigrid pools, and writes no descriptor for bindings
11..20 — never a zero-byte `vkCreateBuffer`, never an unbacked descriptor. `describe()` discloses
it: `mg … (degenerate c=0 -> cheb k=3 a=30)`. Because the coarsening floor is deliberately high
(below), this is the path every small solve takes.

**Frozen defaults (2026-08-14 sweep, 0.5 mm coupled solve-for):** ν = 1, α_s = 4, ν_c = 12,
α_c = 200, `kMgMinCoarseN` = 30000, `kMgMaxLevels` = 4. Measured 21.19 s (cheb) → **13.14 s**
(−38 %) at c = 2 (1.5 M → ~187 k → ~23 k); ν = 2 gave 14.99 s and ν = 3 16.99 s, and the
α_s / ν_c / α_c variants were all within noise (13.3–13.4 s) at ν = 1 — the cheapest V-cycle that
converges wins, because unsmoothed aggregation makes extra smoothing dispatches cost more traffic
than the iterations they buy. Readouts identical everywhere (Tmax 265.16 K, Rjc 0.0328). The
30000 floor doubles as the ENGAGEMENT POLICY: MG runs only where it demonstrably wins, and every
smaller solve keeps the proven Chebyshev bytes.

**`CRYO_GPU_PRECOND` grammar (latched once at construction, before any recording).**

| value | effect |
|---|---|
| unset / empty | compiled default: `mg` at the frozen constants |
| `jacobi` | the original fused `cg_precond_dot1` — A/B reference |
| `cheb` | Chebyshev at k = 3, α = 30 — rollback reference |
| `cheb:k=K,alpha=A` | `K \in [2, kChebMaxDegree]`, `A \in [4, 64]` |
| `mg` | the compiled multigrid defaults, explicitly |
| `mg:l=L,nu=N,nuc=Nc,alphas=A,alphac=B,nmin=M` | any key order, no duplicates: `L \in [1, kMgMaxLevels]` CAPS the level count, `N \in [1, kMgMaxNu]`, `Nc \in [2, kMgMaxNuC]`, `A \in [2, 64]`, `B \in [4, 4096]`, `M \in [64, 1e9]` REPLACES the coarsening floor |

**REJECT policy — never clamp, never partially apply.** The `mg:` list is parsed by a
full-consumption tokenizer (split on `,`, each token `key=value`, `strtoll`/`strtod` with
end-pointer + range checks, no leading whitespace). ANY malformed token, unknown key, duplicate
key or out-of-range value rejects the WHOLE string: a loud stderr line naming the accepted
grammar, `(ignored CRYO_GPU_PRECOND='…')` appended to `describe()`, and the compiled default
runs. A silently-dropped override would run the very preconditioner the operator is switching
away from.
