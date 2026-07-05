# CG kernel set — [F] contract for the N1.3 GPU engine (D-N6)

Nine f64 compute kernels implementing Jacobi-preconditioned CG on the voxel-conduction
system `A·x = b`, where (fdm.ts assembly, uniform material + uniform dx):

- `A[i][i] = DIAG[i]`  (diagBase + Robin ΣhA — assembled/scattered before the solve)
- `A[i][nb] = −G` for each of ≤6 active neighbors (G = k·dx, one scalar for the whole grid)

## Determinism invariants (binding — the byte-identical-rerun gate depends on them)

1. **Fixed dispatch shape, always.** Elementwise/partial kernels dispatch exactly
   `NGROUPS = 1024` workgroups × 256 lanes with an internal grid-stride loop, REGARDLESS of
   n. `cg_dot2` dispatches exactly 1 workgroup. Never size dispatches from n.
2. **No atomics anywhere.** Reductions are per-thread ordered grid-stride accumulation →
   fixed-shape shared-memory binary tree → one partial per workgroup → `cg_dot2` tree.
3. **α/β/rz/pq/rr never leave the device** except the chunk-boundary `rr` readback (8 bytes,
   every K = 50 iterations) and the final scalars. Convergence tests happen ONLY at chunk
   boundaries, so the iterate sequence is a pure function of the inputs.
4. Command buffers are pre-recorded per chunk shape and resubmitted (no per-iteration CPU
   decisions inside a chunk).

## Descriptor set (one layout, one set for the whole solve; std430 SSBOs)

| binding | name | type        | size        | contents |
|---------|------|-------------|-------------|----------|
| 0 | X    | double[]    | n           | solution (device-resident across outer iterations — warm start = don't touch) |
| 1 | R    | double[]    | n           | residual |
| 2 | Z    | double[]    | n           | Jacobi-preconditioned residual `r/diag` |
| 3 | P    | double[]    | n           | search direction |
| 4 | Q    | double[]    | n           | `A·p` |
| 5 | DIAG | double[]    | n           | full diagonal (> 0 for every active cell; plain division, matching the TS solver) |
| 6 | B    | double[]    | n           | RHS |
| 7 | NB   | int[]       | 6·n         | neighbor ACTIVE indices, −1 sentinel; fixed order (−x, +x, −y, +y, −z, +z) — the fdm.ts nbTable order |
| 8 | PART | double[]    | 2·NGROUPS   | partials; slots [0, G) primary, [G, 2G) secondary (fused dual reductions) |
| 9 | SCAL | double[]    | 8           | device scalars — slot map below |

`SCAL` slot map: `[0]=rz` (current), `[1]=rzOld`, `[2]=pq`, `[3]=alpha`, `[4]=beta`,
`[5]=rr` (chunk-boundary readback target), `[6]=G` (off-diagonal conductance), `[7]=spare.
Host initializes SCAL = {0,0,0,0,0,0,G,0} once per solve.

Push constants (16 bytes, shared block): `{ uint n; uint mode; uint dstA; uint dstB; }` —
only `n` is meaningful for most kernels; `cg_dot2`/`cg_scalar` use the rest as documented in
each source header.

## Per-iteration sequencing (engine responsibility)

```
init (once):  cg_init_residual        r = b − A·x            (warm start: x as-is)
              cg_precond_dot1         z = r/diag; PART ← {r·z, r·r} partials
              cg_dot2 (mode 1)        SCAL[rz], SCAL[rr] ← tree(PART)
              host: SCAL[beta] = 0    (via the initial SCAL upload)
              cg_update_p             p = z + β·p  (β = 0 ⇒ p = z)

iterate ×K:   cg_stencil              q = A·p
              cg_dot1_pq              PART ← p·q partials
              cg_dot2 (mode 0, dstA=pq)
              cg_scalar (mode 0)      α = rz/pq (pq = 0 ⇒ α = 0)
              cg_update_xr            x += α·p; r −= α·q
              cg_precond_dot1         z = r/diag; PART ← {r·z, r·r}
              cg_dot2 (mode 1, dstA=0 (rz), dstB=5 (rr))
                                       — writes the NEW rz directly into SCAL[0]; the OLD rz
                                       survives in SCAL[1] until cg_scalar mode 1 consumes it
                                       and rotates (ordering rule below)
              cg_scalar (mode 1)      β = rz_new/rz_old; rzOld ← rz_new
              cg_update_p             p = z + β·p

chunk end:    readback SCAL[rr] (8 B); host tests convergence; continue or stop.
final:        cg_true_residual + cg_dot2 (mode 0, dstA=rr) for the honest ‖b−Ax‖² report.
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
  the difference is report-only and documented in cg_gpu.hpp. CG breakdown (pq ≤ 0) is a
  harmless fixed point on the GPU (the α = 0 kernel guard) and non-finite rr is flagged at
  chunk boundaries — never a mid-chunk readback.
