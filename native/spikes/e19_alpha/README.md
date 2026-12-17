# e19_alpha: the E19 alpha CFD spike

**Nothing here is merged.** This directory is a test-only prototype (E19.a1) of resolved
single-phase laminar coolant flow on the voxel grid, built to measure costs before any production
code is written (E19.a2 to a4). It lives only on the branch `agent/e19/e19.a1-prototype`, is never
merged into `agent/e19-integration` or `main`, and has no pull request. No library, app, test,
golden or fixture changes with it.

The plan of record is the alpha plan (revision 2) and the lead's rulings, kept outside the
repository in the E19 scratch folder.

## Build

The target exists only with the option `CRYO_BUILD_E19_SPIKE=ON` (default OFF; with it OFF the
configured build has no new target). Linux, in its own build directory:

```bash
cd native
cmake --preset dev-linux-gcc -B build/e19-alpha -DCRYO_BUILD_E19_SPIKE=ON -DCRYO_BUILD_COOLPROP=OFF
ninja -C build/e19-alpha e19_alpha
```

Compile check of the Windows side from Linux (mingw GCC 13, compile and link only):

```bash
cmake --preset check-mingw-cross -B build/e19-alpha-mingw -DCRYO_BUILD_E19_SPIKE=ON -DCRYO_BUILD_COOLPROP=OFF
cmake --build build/e19-alpha-mingw --target e19_alpha -j 8
```

Windows (w64devkit GCC 16.1, PowerShell):

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cd native
cmake --preset dev-w64devkit -B build\e19-alpha -DCRYO_BUILD_E19_SPIKE=ON
ninja -C build\e19-alpha e19_alpha
```

## Run

```bash
E=build/e19-alpha/spikes/e19_alpha/e19_alpha
$E --version                                  # the git SHA the build was configured at
$E --help
$E geometry --case serp --cpm 2 --out DIR     # counts, ports and Robin order as JSON
$E check --which v1,geom,mac,v2,v3,v4-lite    # analytic checks; --out DIR writes check.txt (+ JSON)
```

Checks built so far (build steps B1 to B10): `v1` (writer, fixed-block reductions at widths 1, 3,
8, 20), `geom` (the nine rows of the plan's counts table, port faces, Robin order), `mac` (face
spaces), `v2` (BiCGStab), `v3` (Poisson operator identity), `v4` (Poisson manufactured solution
on `bore` at cpm 2, 3, 4; cpm 4 has 921,600 total cells and belongs to the repeat set),
`v4-lite` (cpm 2 and 3 only), `v5` (the fluid energy operator on a 4 x 4 x 16 mm box at three
spacings, upwind and van Leer orders in L1 and L2), `v12` (the momentum convection operator on the
same box, inflow on -x and -y, outflow on +x and +y) and `mom` (build step B7 on the plates: the
diagonal dominance of the momentum rows on the step-0 field of `serp cpm 2` at 3 g/s, and a zero
residual for a zero field).

Both manufactured profiles now gate `v12`. The original cosine fixture retains
its prescribed port values, three grids, norms and order bands. The second
profile is a quintic with zero slope and curvature at the ports. On the
original profile the inlet-only correction restores the two fine u orders
and the outlet-only correction restores the coarse v L2 order. With both
corrections these orders were 1.834917, 1.866007 and 2.100175 in the isolated
Windows check. At the three grids absolute v L2 errors increased by 32%, 50%
and 51%. The fine-grid maximum grew by 4.45 times. Evaluating the original
operator on the exact field showed cancellation of opposing diffusion and
advection errors near the axial outlet. Convergence order and absolute error
are separate measurements.

`ports` checks the assembled momentum rows. At the tangential inlet, with
prescribed value B and unknowns P and N at half and one and a half cell
widths, the diffusion pair is `mu*h*(4P - 4N/3 - 8B/3)`. At an axial
zero-gradient outlet the pair is `mu*h*2(P - N)/3`. Both reproduce the
quadratic second derivative. An absent opposite unknown retains the
original one-sided rule. Wall, advection and lateral outlet rules remain
unchanged.

`v6` feeds the steadiness monitor of plan 2.10 (the lead's ruling 17: the window flag is recorded and
never stops a run; the run stops on convergence, on the plateau rule or at the cap; the status is
classified afterwards) with synthetic sequences. Two named deviations: case (b), `0.995^n`, runs with
a cap of 4,000, because it first reaches `10^{-8}` at step 3,675, after the default cap of 3,000;
cases (c) and (d) expect the plateau stop where the rule itself puts it (step 400: the window
minima of the sampled `1 + 0.1\sin(0.3n)` keep decreasing slightly until the window ending at
step 300), not "two windows after the plateau starts" at step 121.

`v7` runs the projection on `bore` at cpm 2, 3 and 4 at `\dot m = 6.832\times10^{-5}` kg/s
(`Re = 20`), van Leer, `\Delta\tau` by the `visc` rule with `c = 0.03` (0.56 s), and checks G1's two
stages against the 2-D discrete Poiseuille problem and the series; V8 is checked on its three runs.
With `--out` it writes `v7.json` and one `history.tsv` per grid. cpm 4 has 921,600 total cells
(repeat set, label V47c4).

Checks added after the review of build steps B0 to B10 (each one fails on a wrong operator that the
plan's checks passed):

- `v4` and `v4-lite` also solve a second field, `(1 + \cos\cos)\sin`, which adds the section-mean
  mode to the plan's field; the same `p_2` band applies. The plan's field is one transverse
  eigenmode, screened about 0.9 mm from the outflow plane, so a wrong outflow half-cell Dirichlet
  factor (`h = 1/\Delta x` instead of `2/\Delta x`) passes it and fails the added field.
- `v5` also solves its problem with the flow along `-x`, `\pm y` and `\pm z` (the box rotated or
  reflected) and requires L1, L2 and Linf equal to the `+x` frame to `10^{-8}` relative; the plan's
  `+x` frame has no lateral or negative fluxes, so a sign error there passed it.
- `v7` gates V8's mass bound `\max_P\frac{|\sum_f m_f|}{\dot m_b} \leq 10^{-9}` at every step
  `n \geq 1`, not only at convergence.
- `proj` (new): the one-step projection identity of plan 2.6 steps 2 to 4, through a test hook in
  `runProjection` (null in every production path), on `bore cpm 2` (3 steps) and `serp cpm 2` at
  3 g/s (2 steps): the outflow extrapolation from the Interior face one cell upstream, bit for bit;
  inflow faces unchanged; `m^{n+1} - m^{*} = -\Delta\tau\,\Delta x\,(\delta p_{hi} - \delta p_{lo})` on
  Interior faces and `s\,2\Delta\tau\,\Delta x\,\delta p_P` on outflow faces with
  `\delta p = p^{n+1} - p^n`; `\sum_f m^{n+1}_f = -\Delta\tau\,r_P`; and mass closed at the step.

The flow mode's `result.json` gains three keys in `extra`: `rContStepMax` (the largest per-step
continuity residual after step 0), and `probeSwingLast`, `probeSwingPrev` (per probe, max minus min
over the last 50 rows and the 50 rows before them), so that a run classified `oscillating` because a
probe overshot while `r_{mom}` was still falling can be told from a sustained oscillation. The
classification rule itself is the plan's and is unchanged.

`v9` writes a synthetic field of `bore cpm 2` to `field.bin` (version 2, header written field by
field, little-endian), loads it and writes it again: the two files are byte-identical and the
arrays equal the originals bit for bit; a field of another case and a truncated file are refused.
Without `--out` the files go to a fresh folder under the system temporary folder, removed after.

## The flow mode (build step B10)

```bash
$E flow --case par --cpm 2 --mdot-total-kg-s 0.020 --scheme vanleer --dtau-rule visc --dtau-c 0.03 \
        --save-field --threads 0 --out DIR
```

writes `result.json`, `history.tsv` and (with `--save-field`) `field.bin`, the compared files, and
`admission.json` and `run-info.json`, which are not compared. `--save-field` is a flag here (the
field goes to `DIR/field.bin`). The `\Delta\tau` rule and constant must be given; B12 ranks them.
The historical runs of B10 used `visc` with `c = 0.03` (`\Delta\tau = 0.56` s), a choice for the check only.

### Momentum floor margin

`momFloorMargin` is `\frac{10^{-8}r_{mom}(0)}{10^{-10}\|b\|}`, with `\|b\|` the norm of the three momentum
right-hand sides of the last step (plan 2.10). Historical measurements on the original port operator follow.

| Run | Grid | `\dot m` | Status, steps | `momFloorMargin` |
| --- | --- | --- | --- | --- |
| `bore`, check v7 | 1/2 mm | `6.832\times10^{-5}` kg/s | converged, 366 | 146.548 |
| `bore`, check v7 | 1/3 mm | `6.832\times10^{-5}` kg/s | converged, 721 | 242.233 |
| `bore`, check v7 | 1/4 mm | `6.832\times10^{-5}` kg/s | converged, 1,207 | 341.795 |
| `par` (F1-like, TW-R02) | 1/2 mm | 0.020 kg/s | cap, 3,000 | 19.573 |
| `serp` (SP3) | 1/2 mm | 0.003 kg/s | oscillating (plateau stop), 1,400 | 145.222 |

The original margin was above 1 in every run, so the BiCGStab tolerance does not stop `r_{mom}` from reaching
`10^{-8}r_{mom}(0)`. The two plate runs did not converge at `c = 0.03`; B12 calibrates the rule.

Run outputs never go into the repository; they go under the E19 scratch folder
(`e19-scratch/alpha/runs/<series>/<label>/`).

## Determinism

The design targets identical compared files across thread widths. Sums use the
fixed 256-block reduction copied from `libs/conduction/src/cg_cpu.cpp`, elementwise loops use the
conduction `ThreadPool::parallelFor` (static partition), per-cell sums over faces are gathers in the
fixed direction order `d = 0..5`, and no clock, random draw or `hardware_concurrency` read feeds a
compared value.


## Campaigns and the thermal iteration

See [the local campaign driver](scripts/README.md) for the B11 and B12 costs,
scaling trials, flow map, repeated checks and evidence validation. An earlier
B12 selection of CFL 10 describes the original operator only. Preserve each
run's build identity and check the revised operator before using a rule in a
new campaign. The measurement protocol distinguishes timing evidence from
byte comparisons made under concurrent load.

For a fixed flow field, `seam` solves a solid Robin problem and a liquid
energy problem at each outer evaluation. The lagged van Leer flux uses
safeguarded Anderson mixing after six startup sweeps. Each new evaluation
starts without mixer history. An unmodified raw change below the prescribed
threshold ends the iteration. A mixed next iterate cannot satisfy that test.
A failed linear solve or exhausted inner budget invalidates the measurement.
The explicit lagged single-sweep information run remains separate.

On the exploratory Windows TW-R01 test, the old iteration hit its 200-sweep
limit on both solid conductivities with either port operator. The accelerated
trial on the corrected field needed at most 46 sweeps at 390 W/(m K) and 59
at 15 W/(m K). The test retained its 1e-10 K raw change threshold and 1e-12
linear tolerance. The joint-system comparison used the corresponding
measured contraction factors 0.490170861 and 0.322103374. This experiment
does not establish convergence on other fields.
