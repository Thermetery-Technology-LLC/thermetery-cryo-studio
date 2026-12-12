# E19 α plan: the prototype (E19.a1) and the measurement runs (E19.a2, a3, a4)

Written 2026-12-11 for the builder of E19.a1 (an Opus agent) and the lead. Read it top to bottom
once, then work through "Build order" piece by piece. Every choice the kickoff leaves open is made
here and marked **Choice**; the ones the lead must confirm are repeated in `a1-open-choices.md`.

Revision 2 (2026-12-11). This version applies the findings of two checks (numerics, repository
fit) of the first draft, which is kept as `a1-plan-v1.md`. Section 12 maps every finding to the
place it changed, and names the two findings applied with corrections.

Sources read for this plan: the kickoff copy
`/home/jiachengliu/e19-scratch/w3b/PLAN-E19-kickoff-at-268ff533.md` (Numerical method, Execution
environment, D-E19-3/6/7/9/12/16/19, milestone α, Risks, Not verified), and at base
`546ef46567115c10a64302343e737d86b0125e0b`: `libs/conduction/include/cryo/conduction.hpp`,
`libs/conduction/src/{thread_pool.hpp,cpu_threads.hpp,cg_cpu.hpp,cg_cpu.cpp,assemble.hpp,assemble.cpp,faces.hpp,solve.cpp}`,
`libs/conduction/CMakeLists.txt`, `libs/plate/include/cryo/plate/{voxelize.hpp,cold_plate_generator.hpp}`,
`libs/plate/src/{voxelize.cpp,cold_plate_generator.cpp}`, `libs/plate/include/cryo/plate/channels/label.hpp`,
`libs/plate/src/channels/label.cpp`, `libs/plate/include/cryo/plate/channels/singlePhase/couple.hpp`,
`libs/plate/src/channels/singlePhase/couple.cpp`, `libs/plate/CMakeLists.txt`, `native/CMakeLists.txt`,
`native/CMakePresets.json`, `cmake/Warnings.cmake`, `apps/cryostudio/CMakeLists.txt` (the
`cryostudio_e16_benchmark` harness and the `plate_e2e_*` tests), `validation/designs/plate-generated-serpentine.design.json`.
Scratch calculations for this plan are in `/home/jiachengliu/e19-scratch/alpha/scratch/`
(`est.cpp`, `duct.cpp`, `faces.cpp`); their numbers are quoted where used and marked "scratch".

## 0. Ground rules for the builder

- Nothing under `native/libs` changes. No library target gains a source. No golden, fixture,
  `.sha256` pin, engine version or `validation/` file changes. Nothing under `src/` changes.
- The only edit outside the new spike directory is a five-line option block in
  `native/CMakeLists.txt` (section 1). With the option OFF the configured build has no new target.
- The spike is never merged into `agent/e19-integration` or `main`. It lives on its own branch
  (section 1.1). Do not open a pull request.
- No `chrono`, no `rand`, no wall-clock read, no `hardware_concurrency` in any function that
  produces a number written to a compared output file. Thread width comes from the conduction rule
  (`resolveCpuThreadCount`, which reads `hardware_concurrency` once, outside the math).
- Every sum over more than one element that feeds an output uses the fixed 256-block reduction
  (section 2.9). Elementwise loops use `ThreadPool::parallelFor` (static partition). No atomics, no
  `BlockedFor`. The prototype is therefore multi-threaded and byte-identical at any width; if a
  check in section 5 shows otherwise, stop and report.
- Every per-cell accumulation over faces or walls (the energy wall term
  `\sum_{walls}G_{sf}(\theta_P - w_f)`, the momentum wall ghosts, per-cell `Q_{wall}`, divergences) is a
  gather: the cell walks its own six directions in the fixed order `d = 0..5` through `cellFace` and
  `wallFace` (2.4) and adds in that order. A scatter-add over a face list (a loop over faces that
  writes into both adjacent cells) is allowed only in a serial loop. Inside `parallelFor` every
  write goes to an index owned by the iteration.
- The library's host passes (`voxelize`, `collectBoundaryFaces`, the assembly's topology and value
  halves) run through `BlockedFor` at `hostParallelWidth()`, which reads `CRYO_HOST_THREADS` or else
  uses `hardware_concurrency` (`libs/conduction/src/parallel.hpp:67-76`), whatever `--threads` says.
  Every one-thread run therefore sets `CRYO_HOST_THREADS=1`; every default-width run leaves it
  unset (6.6). "T1" in this plan means solver pools and host passes both at width 1.
- Compared files (6.2) contain no paths, command lines, widths, host names, times or git SHAs, and
  no value computed with a libm transcendental (`pow`, `exp`, `log`, trigonometry). Such values go
  to `run-info.json` or `admission.json`, which are not compared.
- `windows.h` is included in exactly one `#ifdef _WIN32` block in `common.cpp`, preceded by
  `#define WIN32_LEAN_AND_MEAN` and `#define NOMINMAX` (the `cg_cpu.cpp:38-46` precedent).
- Every build step of section 7 also builds the mingw cross target warning-free (1.3).
- Every target calls `cryo_target_warnings` (`-Wall -Wextra -Werror`) and `cryo_fp_strict`
  (`-ffp-contract=off`). The code must also compile warning-free under GCC 16.1 on Windows.
- Output files are written in binary mode (`std::ios::binary`), LF line endings, numbers through
  `std::to_chars` shortest round-trip (section 6.3), so a Linux and a Windows output can be compared.
- Wall time and peak RSS come from `/usr/bin/time -v` on Linux (section 6.6). The program never
  times itself.
- Every run above 600,000 total grid cells (checks and calibration runs included) follows the
  repeat protocol of section 6.7 at the coverage the lead rules (open choice 3). A byte difference
  stops α: record it, report it to the lead, do not tolerance it, do not re-run it away.
- Build identity: every campaign script re-runs the configure step (`cmake -B build/e19-alpha`)
  before it builds, so `E19A_GIT_SHA` is the current `HEAD`, and refuses to start when
  `git status --porcelain` is not empty (6.2, 6.7).
- Mathematics in any markdown the builder writes is LaTeX in a code span.
- Commit after every build step of section 7, on the spike branch, with the attribution lines the
  session requires. Physics runs locally before anything is pushed.

## 1. The target

### 1.1 Where it lives

- Worktree: a new git worktree, for example `/home/jiachengliu/cryo-wt/e19-alpha`, branch
  `agent/e19/e19.a1-prototype`, created from the commit that lands the default-cap change
  (branch `agent/e19/cap-default-voxel-caps`; record its SHA in the first commit message). Never
  build or write in `/home/jiachengliu/cryo-wt/e19`.
- Directory: `native/spikes/e19_alpha/`. The word "spikes" marks it; it is not under `native/libs`,
  `native/apps` or `native/tests`.
- Run outputs (never inside the worktree): `/home/jiachengliu/e19-scratch/alpha/runs/<series>/<label>/`.

### 1.2 CMake wiring

`native/CMakeLists.txt`: add, directly after `add_subdirectory(apps/cryoparity)` (that is after
`CRYO_GIT_SHA` is computed):

```cmake
# E19 alpha spike (test-only, never part of the app or of the default ctest battery).
option(CRYO_BUILD_E19_SPIKE "Build the E19 alpha CFD spike (native/spikes/e19_alpha)" OFF)
if(CRYO_BUILD_E19_SPIKE)
  add_subdirectory(spikes/e19_alpha)
endif()
```

`native/spikes/e19_alpha/CMakeLists.txt`:

```cmake
add_executable(e19_alpha
  main.cpp common.cpp geometry.cpp mac.cpp bicgstab.cpp poisson.cpp convection.cpp
  momentum.cpp projection.cpp simplec.cpp energy.cpp seam.cpp checks.cpp fieldio.cpp)
target_include_directories(e19_alpha PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_SOURCE_DIR}/libs/conduction/src")   # thread_pool.hpp, cpu_threads.hpp, faces.hpp,
                                                # assemble.hpp, cg_cpu.hpp (cpu_scaling_bench precedent)
target_link_libraries(e19_alpha PRIVATE cryo_plate)   # PUBLIC: cryo_core, cryo_conduction, cryo_cycle
target_compile_definitions(e19_alpha PRIVATE "E19A_GIT_SHA=\"${CRYO_GIT_SHA}\"")
if(WIN32)
  target_link_libraries(e19_alpha PRIVATE psapi)     # GetProcessMemoryInfo for --rss-file
endif()
cryo_target_warnings(e19_alpha)
cryo_fp_strict(e19_alpha)

if(CRYO_BUILD_TESTS)
  add_test(NAME "e19alpha::smoke" COMMAND e19_alpha check --which smoke)
  set_tests_properties("e19alpha::smoke" PROPERTIES LABELS "e19spike" TIMEOUT 300)
endif()
```

- `CRYO_GIT_SHA` is computed once, at configure time (`native/CMakeLists.txt:201-221`), and ninja
  re-configures only when a `CMakeLists.txt` changes. `E19A_GIT_SHA` is therefore trusted only
  because every campaign script re-configures first; the script also writes `build-id.txt` (6.2)
  with `git rev-parse HEAD`, the dirty flag and `sha256sum` of the executable, and refuses to run if
  `E19A_GIT_SHA` (printed by `e19_alpha --version`) differs from `HEAD`.
- Built only with `-DCRYO_BUILD_E19_SPIKE=ON`; the default configure of every preset is unchanged.
  The smoke test exists only when the option is ON, carries the label `e19spike`, and runs the
  cheap checks of section 5 (under one minute). It is never a gate of the battery.
- Libraries linked: `cryo_plate` (generator, voxelizer, `resolveChannelPorts`), and through it
  `cryo_conduction` (`makeConductionBackend`, `collectBoundaryFaces`, `findLoadedCells`,
  `solveAssembled`) and `cryo_core`. CoolProp is not needed: the spike uses constant properties.

### 1.3 Build commands

Linux (this machine), in its own build directory so no existing build tree is touched:

```bash
cd /home/jiachengliu/cryo-wt/e19-alpha/native
cmake --preset dev-linux-gcc -B build/e19-alpha -DCRYO_BUILD_E19_SPIKE=ON -DCRYO_BUILD_COOLPROP=OFF
ninja -C build/e19-alpha e19_alpha
ctest --test-dir build/e19-alpha -L e19spike --output-on-failure
```

(`cmake --preset X -B dir` overriding the preset's `binaryDir` was checked with CMake 3.28 on this
machine in `/home/jiachengliu/e19-scratch/alpha/scratch/presettest`.)

Compile check of the Windows side from Linux (GCC 13 mingw, compile only):

```bash
cmake --preset check-mingw-cross -B build/e19-alpha-mingw -DCRYO_BUILD_E19_SPIKE=ON -DCRYO_BUILD_COOLPROP=OFF
cmake --build build/e19-alpha-mingw --target e19_alpha -j 8
```

This cross build is part of the check of every build step from B1 on (section 7), with no warning
(it is `-Werror`). It catches the `windows.h`, `psapi` and `_WIN32` paths early; it does not catch
warnings that only GCC 16.1 raises (risk, section 10).

Windows (owner's i9-10900K, w64devkit GCC 16.1, PowerShell):

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cd native
cmake --preset dev-w64devkit -B build\e19-alpha -DCRYO_BUILD_E19_SPIKE=ON
ninja -C build\e19-alpha e19_alpha
ctest --test-dir build\e19-alpha -L e19spike --output-on-failure
```

## 2. Discretization (the kickoff's "Numerical method", made concrete)

### 2.1 Constants and properties

Frozen at `T_{in} = 300` K (D-E19-12), constant everywhere in the spike:
`\rho = 996.6\ \mathrm{kg/m^3}`, `\mu = 8.54\times10^{-4}` Pa s (reference-case-ansys-twin.md:44),
`k_f = 0.61` W/(m K), `c_p = 4180` J/(kg K) (both external, as in the kickoff).
**Choice:** the energy prototype also uses constant `k_f` and `c_p`, not a second `LiquidPropTable`
(no CoolProp in the spike). The seam contraction depends on the face conductances, which this
keeps exact; the property variation the kickoff adds in η is second order for a3.

For the admission numbers of a4 (computed, not solved) the spike uses the Vogel fit
`\mu(T) = 2.414\times10^{-5}\cdot10^{\frac{247.8}{T-140}}` Pa s. It gives
`8.5406\times10^{-4}` at 300 K and reproduces every gate Reynolds number the kickoff quotes (839,
1,125, 1,444; 1,678 and 1,963 at 200 W; 451, 903, 1,805 for TW-R), so it is taken to be the
kickoff's "external fit" (scratch check, not confirmed against the kickoff's own scratch files).

### 2.2 Geometry and fluid mask

Three cases, all from `generateColdPlate` (no design file, no app):

| Case id | Spec | Bores | Port faces |
| --- | --- | --- | --- |
| `par` | `defaultColdPlateSpec(Parallel)` | 8 | inlet caps at `x = 5` mm, outlet caps at `x = 75` mm |
| `serp` | `defaultColdPlateSpec(Serpentine)` | 1 path, 8 passes | both caps at `x = 5` mm (channel 0 in, channel 7 out) |
| `bore` | Parallel, `channelCount = 1`, `widthY = 0.018` | 1 | as `par` |

Grid levels: `--cpm 2|3|4` cells per mm, `\Delta x = 10^{-3}/\mathrm{cpm}` m (0.5, 1/3, 1/4 mm).
Every wall of the generated plates lies on a cell face at all three levels.

`buildCase` does, in this order:

1. `GeneratedColdPlate g = generateColdPlate(spec)`; abort if `!g.ok()`.
2. `VoxelizeOutcome v = voxelize(g.mesh, dx, 10'000'000, 5'000'000)` with explicit caps, so the
   spike is independent of the default caps; abort on `!v.ok` or any Critical warning.
3. `meshMin = meshBounds(g.mesh).min` (`cryo/plate/stl.hpp`); for these plates it is `(0,0,0)`.
4. `ResolveChannelPortsResult r = resolveChannelPorts(v.grid, g.inlet, g.outlet, meshMin)`;
   abort on any Critical warning; `r.ports.fedChannelIds.size()` must equal the bore count.
5. Fluid cells: every grid cell with `r.labeled.compId[idx] >= 0` whose component is fed (the
   couple's `chCells` rule, `singlePhase/couple.cpp:267-273`). Fluid numbering is ascending grid
   index (**Choice:** global ascending, not the production per-component bounding-box order; the
   translation-identical-bore property is not an α item). `fid[idx]` (int32, full grid, -1 for
   non-fluid), `cellOf[f]` (int64), `bore[f]` (index into `fedChannelIds`).
6. `BoundaryFaces faces = collectBoundaryFaces(GridView{nx,ny,nz,dx,&v.grid.solid}, r.cls,
   WettedMode::InternalChannels)`. Keep `wetted`, `wettedVoid`, `dir`. `dir` is the outward normal
   of the face seen from the solid cell, so the face lies in direction `opposite(dir)` of its fluid
   cell. Every wetted face must have a fed fluid cell (assert; no fallback faces on these plates).
   **Robin order of the solid** (a3 and the envelope runs): as production's `buildRobin`
   (`singlePhase/couple.cpp:248-263` and `:386-391`): per fed channel in `fedChannelIds` order, that
   channel's wetted faces in `collectBoundaryFaces` order. On the one-channel serpentine this is the
   `collectBoundaryFaces` order itself; on the eight-bore parallel plate (S9, S10) it is not. The
   Robin order sets the floating-point accumulation order of the solid's diagonal and right-hand
   side in cells with more than one wetted face (`assemble.cpp:336-342`). The wetted-face index used
   everywhere in the spike (`Gsf`, `w`, `wallFace`) is this Robin order.
7. Port faces (section 2.3).
8. `wallFace[6P + d]` (int32, 6 per fluid cell): the wetted-face index (Robin order) of the wall in
   direction `d` of fluid cell `P`, or -1. Built serially from the wetted list (each wetted face
   sets `wallFace[6 fid(wettedVoid) + opposite(dir)]`); every entry is set at most once (assert).
   A cap face is both a port face (`cellFace`) and a wetted face (`wallFace`): the flow uses the
   port face, and the energy wall term vanishes there because `G_{sf} = 0` on cap faces (3.1).

Expected counts (scratch `faces.cpp`, an analytic mask; the voxelizer must reproduce them exactly,
otherwise stop and report):

| Case, cpm | Grid | Total cells | Solid cells | Fluid cells | x / y / z interior faces | Wetted faces | Inflow = outflow faces |
| --- | --- | --- | --- | --- | --- | --- | --- |
| par 2 | 160 x 120 x 20 | 384,000 | 312,320 | 71,680 | 71,168 / 62,720 / 62,720 | 36,864 | 512 (64 per bore) |
| par 3 | 240 x 180 x 30 | 1,296,000 | 1,054,080 | 241,920 | 240,768 / 221,760 / 221,760 | 82,944 | 1,152 (144 per bore) |
| par 4 | 320 x 240 x 40 | 3,072,000 | 2,498,560 | 573,440 | 571,392 / 537,600 / 537,600 | 147,456 | 2,048 (256 per bore) |
| serp 2 | 160 x 120 x 20 | 384,000 | 310,528 | 73,472 | 72,736 / 64,960 / 64,288 | 36,864 | 64 |
| serp 3 | 240 x 180 x 30 | 1,296,000 | 1,048,032 | 247,968 | 246,312 / 228,816 / 227,304 | 82,944 | 144 |
| serp 4 | 320 x 240 x 40 | 3,072,000 | 2,484,224 | 587,776 | 584,832 / 553,728 / 551,040 | 147,456 | 256 |
| bore 2 | 160 x 36 x 20 | 115,200 | 106,240 | 8,960 | 8,896 / 7,840 / 7,840 | 4,608 | 64 |
| bore 3 | 240 x 54 x 30 | 388,800 | 358,560 | 30,240 | 30,096 / 27,720 / 27,720 | 10,368 | 144 |
| bore 4 | 320 x 72 x 40 | 921,600 | 849,920 | 71,680 | 71,424 / 67,200 / 67,200 | 18,432 | 256 |

Wetted faces include the cap faces. The fluid counts agree with the kickoff (71,680; 73,472;
587,776; 573,440).

### 2.3 Port faces (D-E19-9, end-cap rule)

Per fed bore `c`, for the inlet band cells `B` (`r.ports.inletCells[c]`) and then for the outlet
band (`outletCells[c]`):

1. For each `b` in `B` and each direction `d` in 0..5 (-x, +x, -y, +y, -z, +z): if the neighbour
   is a fluid cell of the same bore and not in `B`, increment `count[d]`.
2. `dOpen = argmax count[d]`; a tie is a failure. Alignment
   `a = \frac{count[d_{open}]}{\sum_d count[d]}`; failure if `a < \cos 30^\circ` (**Choice**: the
   kickoff names the threshold, not the measure; this is the measure).
3. Port faces: for each `b` in `B`, the face in direction `opposite(dOpen)` if that neighbour is
   `CELL_SOLID`. Record `(fluid index, outward dir)`.
4. Failures (abort with a message, which is the prototype of CFD_PORT_UNRESOLVED): empty set; not
   coplanar (the face coordinate along the axis differs); fewer faces than half the band cells in
   the layer adjacent to the cap; any cell in both the inlet and outlet sets.
5. Expected: `par` per bore `dOpen = +x` at the inlet, inflow faces on `-x` at `x = 5` mm;
   outlet `dOpen = -x`, outflow faces on `+x` at `x = 75` mm. `serp`: inlet in channel 0
   (`y` 7 to 11 mm), outlet in channel 7 (`y` 49 to 53 mm), both on `-x` at `x = 5` mm. Counts as
   in the table above.

Inflow and outflow faces stay in the solid's Robin list with `h = 0` in a3 (adiabatic caps).

### 2.4 Staggered MAC layout

- Pressure `p`, potential `\phi` and temperature `\theta` live at fluid-cell centres (fluid index).
- For each axis `a` (0 = x, 1 = y, 2 = z) a face space `FaceSpace F[a]`, built by one sweep over
  fluid cells in ascending fluid index: for cell `P`, first its `-a` face if that face is an
  inflow or outflow face, then its `+a` face if the `+a` neighbour is fluid (interior face) or the
  face is an inflow or outflow face. Each face is numbered once. Per face store `lo`, `hi` (fluid
  index on the low and high side, -1 for the solid side of a port face), `kind` (Interior, Inflow,
  Outflow), `bore`.
- `cellFace[6P + d]`: the face index on axis `d/2` for direction `d` of cell `P`, or -1 for a
  wall face. Wall faces carry exactly zero normal velocity and are not in the face spaces; the
  wetted-face index of a wall is `wallFace[6P + d]` (2.2 step 8). Together the two tables let every
  per-cell sum be a gather in fixed `d` order (section 0).
- Unknowns of the momentum system on axis `a` are the Interior faces of `F[a]`. Inflow faces hold
  known values; Outflow faces hold values set by extrapolation and correction (2.6).
- The stored primary variable on faces is the mass flux `m_f = \rho u_f \Delta x^2` (kg/s), signed
  along `+a`. Velocity is `u_f = m_f/(\rho\Delta x^2)`.

### 2.5 Momentum (one component, the face control volume of an Interior `a`-face)

The control volume of face `f` between `P` (low) and `Q` (high) spans the two half cells; volume
`V = \Delta x^3`. Its six neighbours and their coefficients:

- Axial (direction `\pm a`): the far face of `P` (its `-a` face) and of `Q` (its `+a` face).
  Interior: unknown, distance `\Delta x`. Inflow: known value `u_{in}`, distance `\Delta x`.
  Outflow: zero-gradient, its value equals `u_f` itself, so its coefficient is folded into the
  diagonal (diffusion cancels, convection is outflow). Wall (-1): value 0, distance `\Delta x`.
- Lateral (direction `\pm b`, `b \neq a`): with `P' = P \pm e_b`, `Q' = Q \pm e_b`:
  both fluid: the Interior `a`-face between them, unknown, distance `\Delta x`;
  both not fluid: a wall in the plane at `\Delta x/2`, ghost value `-u_f`, wall coefficient
  `\frac{2\mu}{\Delta x}\Delta x^2 = 2\mu\Delta x`, value 0;
  exactly one fluid (a staircase corner, only at fin tips in the serpentine turns): the `a`-face
  between `P'` and `Q'` is a wall face (or a port face, then its value), value 0, distance
  `\Delta x`, coefficient `\mu\Delta x`. This corner treatment is first order, as the kickoff says.
  At an inflow plane the tangential components see value 0 at `\Delta x/2` (coefficient
  `2\mu\Delta x`); at an outflow plane they are zero-gradient (folded, no diffusion).
- Convective mass fluxes through the control-volume faces (Picard, from the lagged iterate),
  signed outward from the control volume: at the centre of `Q`, `F = \frac{1}{2}(m_f + m_{Q,+a})`;
  at the centre of `P`, `F = -\frac{1}{2}(m_{P,-a} + m_f)`; on the `+b` side,
  `F = \frac{1}{2}(m_{P,+b} + m_{Q,+b})`; on the `-b` side, `F = -\frac{1}{2}(m_{P,-b} + m_{Q,-b})`.
  `m_{P,+b}` is the flux of the `b`-face on the `+b` side of `P`, 0 for a wall face.
- Diffusion conductance `D = \mu\Delta x` per neighbour at distance `\Delta x`.
- Upwind in the matrix: `a_{nb} = D_{nb} + \max(-F_{nb}, 0)`,
  `a_P = \frac{\rho V}{\Delta\tau} + \sum_{nb}\left(D_{nb} + \max(F_{nb}, 0)\right) + \sum_{walls} 2\mu\Delta x`
  (the conservative-form diagonal). Its margin is
  `a_P - \sum a_{nb} = \frac{\rho V}{\Delta\tau} + \sum F + \sum_{walls}2\mu\Delta x` with
  `\sum F = \frac{1}{2}(\mathrm{div}_P + \mathrm{div}_Q)`, so the row is diagonally dominant only when the lagged
  field is (nearly) divergence-free. The raw start field is not: at the inflow layer of `serp` at
  1/2 mm and 3 g/s, `\sum F = -\frac{\dot m_{in}}{2} \approx -2.3\times10^{-5}` against
  `\frac{\rho V}{\Delta\tau} \approx 2.5\times10^{-7}` and `2\mu\Delta x \approx 8.5\times10^{-7}`. Step 0 (2.10)
  therefore projects the start field, so every lagged field is divergence-free to the Poisson
  tolerance. An outflow face with backflow loses `|F|` of margin through the fold (`(D + 0) - (D + |F|)`);
  such rows are counted separately (V8).
- Right-hand side: `b_f = \frac{\rho V}{\Delta\tau}u_f^n + \sum_{known} a_{nb}u_{nb} - (p_Q - p_P)\Delta x^2 + DC_f(u^n)`.
- Deferred correction (2.7) from the lagged iterate `u^n`.

The three components are three independent systems `A_a u_a = b_a`, assembled from the same lagged
fluxes and solved by BiCGStab (2.8) to `--bicg-tol` (default `10^{-10}`, true residual) with the
previous iterate as the start vector.

### 2.6 Projection (incremental, pseudo-time)

One pseudo-step `n \to n+1`:

1. Assemble and solve momentum (2.5) with `p^n` for the predictor fluxes `m^*` on Interior faces.
2. Outflow faces: `m^*_{out} = m^*` of the Interior face one cell upstream along the outflow
   normal (zero gradient). Inflow faces keep `m_{in} = \rho u_{in}\Delta x^2`.
3. Poisson for `\phi` (Pa), in the conduction-operator form `A\phi = Q`:
   `\sum_{nb}\Delta x(\phi_P - \phi_{nb}) + [\mathrm{outflow}]\,2\Delta x\,\phi_P = Q_P`,
   `Q_P = -\frac{1}{\Delta\tau}\sum_{f \in P} m^*_f` (outward-signed sum over the cell's faces).
   That is `\nabla^2\phi = \frac{\rho}{\Delta\tau}\nabla\cdot u^*` with homogeneous Neumann on walls
   and inflow faces and the half-cell Dirichlet `\phi = 0` on outflow faces.
4. Correct: interior `m_f = m^*_f - \Delta\tau\,\Delta x\,(\phi_{hi} - \phi_{lo})`; outflow
   (outward normal `+s`) `m_{out} = m^*_{out} + s\cdot2\Delta\tau\,\Delta x\,\phi_P`;
   `p^{n+1} = p^n + \phi`. After the correction
   `\sum_{f\in P} m_f = -\Delta\tau\,r_P` with `r` the PCG residual, so mass closes to the Poisson
   tolerance.

At a steady state `\phi = 0`, `m^* = m^n`, and the discrete steady momentum and continuity
equations hold exactly, independent of `\Delta\tau`.

Poisson solver (the kickoff's wrapper, D-E19-6): `class PoissonWrapper` owns its own
`makeConductionBackend(BackendPreference::Cpu, threads)` (the AssemblyCache holds one topology) and
one frozen mask (1 on fluid cells, full grid). Per solve it fills a `ConductionProblem`:
`k = 1`, `dx`, `solid` = the frozen fluid mask (same pointer every call), `robin` = one
`RobinFace{cell, h = 2/\Delta x, Tf = 0}` per outflow face in fluid order, `neumann` = one
`NeumannSource{cell, Q_P}` per fluid cell in fluid order, `tolerance = --poisson-tol` (default
`10^{-10}`), `maxIterations = 100000`, `initialT` = previous `\phi` scattered to the full grid
(warm) or null (cold; the assembly's constant guess is then 0). Check `ok`, gather `T` back to
fluid order. Assembly's Robin term is `h\Delta x^2 = 2\Delta x`, its conductance `k\Delta x = \Delta x`,
which is exactly the operator above.

Pressure level: the steady equations fix `p` per bore only up to a constant (the outflow faces have
no momentum row). **Choice:** every reported pressure is shifted per bore so that the area mean of
the extrapolated outflow-face pressure `p_P + \frac{1}{2}(p_P - p_{P'})` (`P'` the next cell inward)
is zero. See kickoff conflict 3 in section 9.

### 2.7 Convection scheme

First-order upwind in the matrix plus a van Leer deferred correction on the right-hand side,
evaluated from the lagged field. For a face with mass flux `F` (outward from the row's control
volume), upwind node `U`, downwind node `D` and far-upwind node `UU` (the next node beyond `U` on
the same line, away from `D`):

`a = \phi_U - \phi_{UU}`, `b = \phi_D - \phi_U`,
`\phi_f^{TVD} = \phi_U + \frac{1}{2}\,\frac{a|b| + |a|b}{|a| + |b|}` (0 correction when
`|a| + |b| = 0`), which is the van Leer limiter `\psi(r) = \frac{r+|r|}{1+|r|}` written without a
division by `b` and without a libm call. `DC_f = -\sum_{faces} F\,(\phi_f^{TVD} - \phi_U)`.
If `UU` does not exist as an unknown or a known value at full distance (a wall ghost, a fold), the
correction on that face is 0. `--scheme upwind` sets every correction to 0 (a4's pure first-order
option). The same kernel (`convection.hpp`, one inline function on `(phiUU, phiU, phiD, F)`) is
used by momentum and energy.

### 2.8 BiCGStab (the "minimal BiCGStab")

```cpp
struct Op7 {                       // (A x)_i = diag[i] x_i - sum_d off[6i+d] x_{nb[6i+d]}
  int64_t n{0};
  std::vector<double> diag;        // n
  std::vector<double> off;         // 6n, coefficient a_nb (>= 0 under upwind)
  std::vector<int32_t> nb;         // 6n, -1 = none, order -x,+x,-y,+y,-z,+z
};
enum class KrylovStatus { Converged, MaxIterations, Breakdown, Stagnated, NonFinite };
struct KrylovResult { KrylovStatus status; int iterations; int breakdownRestarts;
                      int residualRestarts; double trueRelRes; };
KrylovResult bicgstab(Pool& pool, const Op7& A, const double* b, double* x,
                      double relTol, int maxIt);
void applyOp7(Pool& pool, const Op7& A, const double* x, double* y);
```

Right-preconditioned BiCGStab (van der Vorst) with Jacobi `M = \mathrm{diag}(A)`, shadow residual
`\hat r = r_0`. Breakdown guards with `\epsilon_b = 10^{-30}`: `|\rho_i| < \epsilon_b\|\hat r\|\|r\|`,
`|\hat r\cdot v| < \epsilon_b\|\hat r\|\|v\|`, `|\omega| < \epsilon_b`; on the first breakdown restart
once from the current `x` with `\hat r = r`; a second breakdown returns `Breakdown`. If
`\|t\| = 0` then `s` is the solution. When the recursive residual meets `relTol`, recompute the true
residual `\|b - Ax\|_2/\|b\|_2`; return `Converged` only if it also meets `relTol`. On a miss, do not
continue the recursion (it has no information left and would run to `maxIt`): restart with
`r = b - Ax`, `\hat r = r`, counted in `residualRestarts`, apart from breakdown restarts; after a
second such restart that still misses, return `Stagnated`. A non-finite
scalar returns `NonFinite`. `b = 0` returns `x = 0`. Every dot product and norm uses `dotFixed`
(2.9). No axial line-Jacobi option in α (that is γ's; the measured counts are therefore an upper
bound for γ).

### 2.9 Determinism kit (`common.hpp`)

```cpp
struct Pool {                        // wraps cryo::conduction::ThreadPool (thread_pool.hpp)
  explicit Pool(unsigned width);
  cryo::conduction::ThreadPool tp;
  unsigned width() const;
};
unsigned resolveWidth(int requested, int64_t unknowns);   // = cryo::conduction::resolveCpuThreadCount
double dotFixed(Pool&, const double* a, const double* b, int64_t n);  // 256 blocks, fixed tree
double sumFixed(Pool&, const double* a, int64_t n);
double maxAbs(Pool&, const double* a, int64_t n);                       // order-free
template <class F> void forEach(Pool&, int64_t n, F&& body);            // parallelFor(begin,end)
```

`dotFixed` is a verbatim copy of `blockRange`, `combineTree` and `dotReduce` from
`libs/conduction/src/cg_cpu.cpp:58-59` and `:92-131` (`kBlocks = 256`), with a comment naming the
source; E19.g1 extracts the shared header later. The flow pool width is
`resolveWidth(--threads, fluidCells)`; with `--threads 0` on this machine it resolves to 4 (0.5
mm), 8 (1/3 mm) and 16 (1/4 mm) (`cpu_threads.hpp` rule). The solid backend in a3 uses its own rule
(20 on this machine at 2.48 million cells). Widths go to `run-info.json` only, never to a compared
file, because outputs at different widths must be byte-identical.

### 2.10 Pseudo-time step and steadiness

- `\Delta\tau` is global and fixed for a run. Two rules, selected by `--dtau-rule`:
  `cfl` (the kickoff's): `\Delta\tau = C\,\frac{\Delta x}{U_b}`, `U_b = \frac{\dot m_b}{\rho A_c}`,
  `A_c = (4\,\mathrm{mm})^2`; `visc`: `\Delta\tau = c\,\frac{\rho D_h^2}{\mu}` (18.67 s times `c`
  for the 4 mm bores). The constant is `--dtau-c`. Build step B12 calibrates and freezes one rule
  and constant before any a2 run (see 7 and open choice 5). Why both: in a duct the pressure error
  of the incremental projection decays per step by `\frac{1}{1 + \rho/(\Delta\tau R)}` with
  `\frac{\rho}{R} \approx 0.66` s, and the viscous profile error by `\frac{1}{1+\Delta\tau\nu\lambda_1}`
  with `\frac{1}{\nu\lambda_1} \approx 0.95` s (scratch, square 4 mm duct), so the best step is
  near 0.3 to 0.8 s whatever `\Delta x` is; a fixed CFL number halves the step from 1/2 to 1/4 mm.
- Initial state: all Interior and Outflow fluxes 0, `p = 0`, inflow faces at `u_{in}`.
- **Step 0 (start-field projection).** Before the first pseudo-step, solve the Poisson of 2.6 step 3
  with `m^*` = the start fluxes (outflow faces then carry 0, so the Dirichlet faces absorb the
  inflow), correct the fluxes as in 2.6 step 4, and keep `p = 0`. The `\Delta\tau` in source and
  correction cancels; the result is a discretely divergence-free potential-flow start field. Every
  lagged field of every later step is then divergence-free to the Poisson tolerance, so the
  momentum rows are diagonally dominant (2.5), and `r_{mom}` has a clean reference. SIMPLEC (section
  4) starts from the same step-0 field, made by the same routine. History row 0 records it.
- Per step record (history file, 6.2): the steady momentum residual
  `r_{mom} = \|b - A_{steady}u^n - G p^n\|_2` over all three components (the system of 2.5
  without the `\frac{\rho V}{\Delta\tau}` terms, deferred correction evaluated at `u^n`), its value
  normalised by `\dot m_{tot}U_b`, the continuity residual
  `r_{cont} = \max_P\frac{|\sum_{f\in P}m_f|}{\dot m_b}`, the per-bore mass imbalance, the change
  `\max_f|m_f^{n+1}-m_f^n|/\dot m_b`, iteration counts and the three probes (6.2).
- Converged: `r_{cont} \leq 10^{-10}` and `r_{mom}(n) \leq 10^{-8}\,r_{mom}(0)`, where `r_{mom}(0)` is
  the steady residual of the step-0 field (with `p = 0`), computed by `steadyMomentumResidual` (the
  kickoff's "reduced by `10^{-8}`", read relative to the projected start field). SIMPLEC uses the same
  routine and the same absolute target `10^{-8}r_{mom}(0)`, so the P1-P3 work comparison compares
  equal targets. Because `r_{mom}(0)` depends on the grid, every run also records the first step at
  which `\frac{r_{mom}}{\dot m_{tot}U_b}` falls below `10^{-6}`, `10^{-8}` and `10^{-10}`
  (`stepsToNorm[]`), so the lead can re-judge steps-to-steady on a grid-independent scale.
  Floor: the momentum BiCGStab at `10^{-10}\|b\|` limits how small `r_{mom}` can get; B10 records
  `\frac{10^{-8}r_{mom}(0)}{10^{-10}\|b\|}` (the margin) per grid in `README.md` (the numerics check
  estimated a margin of about 14 at 1/4 mm for the raw start field; step 0 raises `r_{mom}(0)`).
- Stall flag (the prototype of CFD_UNSTEADY_SUSPECTED's window test): windows of `W = 50` steps
  (`--stall-window`); `m_k = \min_{n \in \mathrm{window}\,k} r_{mom}(n)`; from the third window on, the
  flag is raised if `m_k > 0.5\,m_{k-1}` (`--stall-factor`). **The flag does not stop the run**
  (0.5 per 50 steps is a per-step contraction of 0.986; a steady flow with slow recirculation modes
  can converge at 0.99 per step, 1,830 steps to `10^{-8}`, inside the cap). The run records
  `firstStallStep` (what a fixed-window detector would have said) and continues.
- Plateau stop: the run stops early only when the window minimum has not decreased at all over
  two consecutive windows (`m_k \geq m_{k-1} \geq m_{k-2}`).
- Cap: `--max-steps 3000` (the prototype of CFD_NOT_CONVERGED).
- Final status, classified after the run from `history.tsv`: `converged` (with `firstStallStep`
  if the flag was ever raised: "converged-slow" in the tables); otherwise, at a plateau stop or the
  cap, `oscillating` if in the last window some probe shows at least two sign changes of its
  successive differences with `|\Delta \mathrm{probe}| > 10^{-8}U_b` (a round-off guard), else
  `stalled` (plateau) or `cap` (still decreasing at the cap). A monotone drift is never
  `oscillating`. The a4 map's "stalls" (re-run with upwind) are the runs whose final status is
  `stalled`, `oscillating` or `cap`.
- Every `--cold-probe-every 100` steps (and at step 1; the step-0 solve is cold by construction) the Poisson right-hand
  side of that step is also solved cold, result discarded, iterations recorded (a2's cold counts).
- **What pseudo-time convergence shows.** The implicit pseudo-time iteration with
  `\Delta\tau \gg 1/\omega` of a shedding-type mode damps a weakly unstable oscillatory mode: backward
  Euler grows a mode `\lambda = \sigma + i\omega` only when `\sigma \geq \frac{\omega^2\Delta\tau}{2}`, about
  380 s⁻¹ at `\Delta\tau = 0.5` s for `\omega \approx 39` rad/s (a Strouhal-type estimate
  `f \approx 0.2\,U_b/D_h` = 6.3 Hz at 2 g/s). The iteration can therefore converge onto an unstable
  steady branch. The a4 map records "pseudo-time convergent at `\Delta\tau = X`", not "steady"
  (kickoff gap, section 9 item 13).
- **Time-accurate probe** (`flow --restart-field F --perturb A --dtau-s X --no-stop`): restart
  from a saved field, add a fixed perturbation (`\delta u = A\,U_b\sin(0.7i + 1.3j + 0.9k)` on every
  Interior face, grid indices, then the step-0 projection so it is divergence-free; `A = 10^{-3}`),
  and step with a small fixed `\Delta\tau` for a fixed number of steps without any stop rule. The same
  incremental projection is then a first-order time integration. Recorded per step: the three probe
  deviations from the restart field; in `result.json`: the growth rate `\hat\sigma`, the slope of
  `\ln\max_{\mathrm{window}}|\mathrm{probe} - \mathrm{probe}_{ref}|` against time over the second half of
  the run in 100-step windows, the dominant period from the zero crossings, and the detection
  threshold `\frac{\omega^2\Delta\tau}{2}` (a mode growing more slowly than this is damped by the
  integrator and reads as decaying). **Choice:** `\Delta\tau = 0.05/\omega_{est}` (1.3 ms at 2 g/s, a
  CFL number of about 0.3; detection threshold about `0.025\,\omega`, 1 s⁻¹) and 4,000 steps (about
  5 s, 30 periods of the estimated mode, about one flow-through of the 588 mm path at 2 g/s).

### 2.11 Boundary conditions summary

| Boundary | Normal velocity | Tangential velocity | `\phi` | Temperature |
| --- | --- | --- | --- | --- |
| Wall face | 0 exactly | no-slip ghost, `2\mu\Delta x` | Neumann | Robin to the solid cell, `G_{sf}` |
| Inflow cap (D-E19-9) | plug `u_{in} = \frac{\dot m_b}{\rho N_{in}\Delta x^2}` | 0 at the plane | Neumann | Danckwerts: `\dot m c_p T_{in}`, zero diffusive flux |
| Outflow cap | zero gradient, then corrected | zero gradient | `\phi = 0` at the plane (half cell) | zero diffusive flux, upwind outflow |

Per-bore mass flow: `par` equal split `\dot m_{tot}/8` (**Choice**: the bores are identical, so the
1-D split is equal; recorded as a simplification). `serp` and `bore`: the whole flow.

### 2.12 Files and interfaces

All code in namespace `e19a`, under `native/spikes/e19_alpha/`. Line counts are rough.

| File | Content | Lines |
| --- | --- | --- |
| `CMakeLists.txt` | 1.2 | 25 |
| `README.md` | spike banner ("nothing here is merged"), build and run commands, the frozen `\Delta\tau` rule (B12) | 80 |
| `common.hpp/.cpp` | 2.9 kit, `Props`, `fmt`, `JsonWriter`, `TsvWriter`, `writeRss` | 300 |
| `geometry.hpp/.cpp` | `CaseSpec`, `Geometry`, `buildCase`, port faces, Robin order, `wallFace` | 430 |
| `mac.hpp/.cpp` | face spaces | 250 |
| `bicgstab.hpp/.cpp` | 2.8 | 220 |
| `poisson.hpp/.cpp` | `PoissonWrapper` | 160 |
| `convection.hpp/.cpp` | the van Leer kernel, `dcFace` | 60 |
| `momentum.hpp/.cpp` | 2.5 assembly and residual | 450 |
| `projection.hpp/.cpp` | 2.6 and 2.10 (step 0, stall flag, plateau stop, classification, time-accurate probe), history, probes, `result.json` of `flow` | 550 |
| `simplec.hpp/.cpp` | section 4 | 300 |
| `energy.hpp/.cpp` | 3.1 and 3.3 | 280 |
| `seam.hpp/.cpp` | 3.2, 3.4 and the production form of 3.5 | 430 |
| `fieldio.hpp/.cpp` | `field.bin` | 120 |
| `checks.hpp/.cpp` | V1 to V12 | 800 |
| `main.cpp` | CLI, modes (`geometry`, `check`, `flow`, `simplec`, `seam`, `coupled`, `bench-poisson`, `bench-bicgstab`, `--version`), output directory, `run-info.json`, `admission.json` | 400 |
| `scripts/run_matrix.sh` | every run of 6.5 by label; re-configure, clean-tree and SHA checks; `commands.log` | 260 |
| `scripts/repeat.sh`, `scripts/repeat.ps1` | 6.6 layout and 6.7 (packed one-thread queue, `repeat-sha256.txt`, truncated mode) | 180, 120 |
| `scripts/summarize.py` | tables for a2, a3, a4 from the JSON | 200 |

```cpp
struct Props { double rho = 996.6, mu = 8.54e-4, kf = 0.61, cp = 4180.0, Tin = 300.0; };
enum class CaseKind { Parallel, Serpentine, Bore };
struct CaseSpec { CaseKind kind; int cpm; };                  // dx = 1e-3 / cpm
struct PortFace { int32_t fluid; int8_t dir; };               // dir = outward normal, 0..5
struct Geometry {
  CaseKind kind; int cpm; int64_t nx, ny, nz; double dx;
  std::vector<uint8_t> solid;                                  // voxelizer mask, 1 = solid
  std::shared_ptr<const std::vector<uint8_t>> solidFrozen;     // freezeMask copy for a3
  std::shared_ptr<const std::vector<int32_t>> fid;             // grid -> fluid or -1
  std::vector<int64_t> cellOf;                                 // fluid -> grid, ascending
  std::vector<int32_t> bore;                                   // fluid -> bore
  int nBores;
  std::vector<std::vector<PortFace>> inflow, outflow;          // per bore
  std::vector<int64_t> wettedSolid; std::vector<int32_t> wettedFluid;   // Robin order (2.2 step 6)
  std::vector<int8_t> wettedDir; std::vector<uint8_t> wettedIsCap;      // dir: solid's outward normal
  std::vector<int32_t> wallFace;                               // 6 per fluid cell, wetted index or -1
  std::vector<uint8_t> cls;                                    // classifyVoidsSealed output
};
Geometry buildCase(const CaseSpec&);                           // throws std::runtime_error

enum class FaceKind : uint8_t { Interior, Inflow, Outflow };
struct FaceSpace { int axis; std::vector<int32_t> lo, hi, bore; std::vector<FaceKind> kind;
                   std::vector<int32_t> unknownOf;  /* face -> row or -1 */ std::vector<int32_t> faceOf; };
struct Mac { std::array<FaceSpace, 3> F; std::vector<int32_t> cellFace; /* 6 per fluid cell */ };
Mac buildMac(const Geometry&);

class PoissonWrapper {
 public:
  PoissonWrapper(const Geometry&, int threads);
  struct Out { bool ok; int64_t iterations; double relRes; };
  Out solve(const std::vector<double>& Q, std::vector<double>& phi, bool warm, double tol);
};

enum class Scheme { VanLeer, Upwind };
struct Flow { std::array<std::vector<double>, 3> m; std::vector<double> p; };  // m on all faces
void assembleMomentum(Pool&, const Geometry&, const Mac&, const Props&, const Flow& lag,
                      double dtau /* +inf: steady operator */, Scheme, int axis,
                      Op7& A, std::vector<double>& rhs);
double steadyMomentumResidual(Pool&, const Geometry&, const Mac&, const Props&, const Flow&, Scheme);

struct FlowControls { Scheme scheme; bool viscRule; double dtauC; int maxSteps = 3000;
  int stallWindow = 50; double stallFactor = 0.5; double momTol = 1e-8; double contTol = 1e-10;
  double poissonTol = 1e-10; int coldProbeEvery = 100; double bicgTol = 1e-10; int bicgMax = 5000;
  bool noStop = false;        /* time-accurate probe: no convergence or plateau stop */
  double dtauFixedS = 0;      /* > 0 overrides the rule (time-accurate probe) */
  double perturbA = 0;        /* > 0: perturb the restart field (2.10) */ };
struct FlowRun { Flow flow; std::string status; int steps; int firstStallStep;
                 /* plus the result.json numbers */ };
void projectStartField(Pool&, const Geometry&, const Mac&, PoissonWrapper&, Flow&);  // step 0
FlowRun runProjection(Pool&, const Geometry&, const Mac&, const Props&, double mdotTotal,
                      const FlowControls&, PoissonWrapper&, TsvWriter& history);
FlowRun runSimplec(Pool&, const Geometry&, const Mac&, const Props&, double mdotTotal,
                   double alphaU, const FlowControls&, TsvWriter& history);

void assembleEnergy(Pool&, const Geometry&, const Mac&, const Props&, const Flow&,
                    const std::vector<double>& Gsf /* per wetted face, 0 on caps */,
                    const std::vector<double>& wall /* per wetted face, theta */,
                    Op7& A, std::vector<double>& rhs);                   // upwind part
void energyDeferredCorrection(Pool&, const Geometry&, const Mac&, const Props&, const Flow&,
                              const std::vector<double>& theta, std::vector<double>& dc);
struct SeamControls { double ks; double alphaF; double powerW; std::array<double, 4> dieMm;
  double solidTol = 1e-12; double energyTol = 1e-12; double stopK = 1e-7; int guard = 1000;
  double floorK = 1e-5;   /* "floor" label only below this fNorm (3.2 step 6) */
  double sweepTolK = 1e-10;
  bool dcLagged = false;  /* open choice 6: one correction per evaluation, lagged in the outer loop */
  bool production = false; /* envelope runs (3.5): production tolerances, acceptance stop, cap 30 */
  int solidMaxIt = 200000; };
struct SeamRun { /* the result.json numbers of 3.4 */ };
SeamRun runSeam(Pool&, const Geometry&, const Mac&, const Props&, const Flow&, const SeamControls&,
                cryo::conduction::ConductionBackend& solid, int threads, TsvWriter& outer);
// coupled mode (3.5): runProjection, then runSeam(production) in one process


void saveField(const std::string& path, const Geometry&, const Mac&, double mdotTotal, const Flow&);
Flow loadField(const std::string& path, const Geometry&, const Mac&, double& mdotTotal);  // throws
```

## 3. Fluid energy and the Robin exchange loop (E19.a3)

### 3.1 Unknowns and operator

Excess temperature `\theta = T - T_{in}` everywhere (fluid and solid). **Choice:** solving for
`\theta` instead of `T` keeps absolute temperature out of the relative residuals, so the outer
differences can be resolved to about `10^{-7}` K; the Robin and Neumann equations are linear, so this
changes nothing else.

Per fluid cell `P` (steady, conservative, constant `c_p`):

`\sum_{f\in P} m_f c_p\,\theta_f^{conv} - \sum_{nb\ \mathrm{fluid}} k_f\Delta x(\theta_{nb} - \theta_P) + \sum_{walls} G_{sf}(\theta_P - w_f) = 0`

with `\theta_f^{conv}` upwind plus the van Leer correction of 2.7 (iterated to convergence inside
each evaluation, 3.3), inflow faces Danckwerts (`\theta_{in} = 0`, no diffusion), outflow faces
upwind with no diffusion, cap faces adiabatic, and the exact series conductance (D-E19-7)

`G_{sf} = \frac{\Delta x^2}{\frac{\Delta x}{2k_s} + \frac{\Delta x}{2k_f}}`, Robin `h = \frac{G_{sf}}{\Delta x^2}`.

`w_f` is the wall value of wetted face `f`, the damped wall vector of 3.2 (production reads `*w`).
Mass fluxes come from the converged flow field of the matching run (`--load-field`).

### 3.2 The loop, in order

The solid is a `ConductionProblem` on the real `ConductionBackend`
(`makeConductionBackend(BackendPreference::Cpu, threads)`, one instance for the whole run):
`solid` = the voxelizer mask (frozen once), `k = k_s`, `robin` = one face per wetted face in
`collectBoundaryFaces` order, `{cell = wetted[f], h = G_{sf}/\Delta x^2 (0 on cap faces), Tf = \theta_f^{used}}`,
`neumann` = the die: `findLoadedCells(GridView, LoadRect{x, y, w, d})` on the bottom face, each
cell `P_{die}/N_{cells}`, no ambient faces, `tolerance = --solid-tol` (default `10^{-12}`),
`maxIterations = 200000`, `initialT` = the previous solid `\theta` (warm), null at the bootstrap.
The Robin cell set and every sign of `h` are constant, so the AssemblyCache key never changes.

```
k = 0 (bootstrap): theta_used = 0 on every wetted face (T_f = T_in); solid solve;
                   w_0 = sampleWall(theta_s)  (theta of the solid cell of each wetted face)
for k = 1, 2, ...:
  1. fluid energy with walls w_{k-1}  -> theta_P^new          (3.3)
  2. per fluid cell: theta_used_P = alpha_f * theta_P^new + (1 - alpha_f) * theta_used_P(prev)
     (the Robin T_f of a wetted face is theta_used of its fluid cell)
  3. solid solve with Robin T_f = theta_used                  -> theta_s
  4. wNext = sampleWall(theta_s); fNorm_k = max_f |wNext - w_{k-1}|
  5. growth streak as in the outer loop of singlePhase/couple.cpp: omega = 0.25 (SAFEGUARD_OMEGA)
     after two consecutive growths of fNorm (then the streak resets), else 1.0 (PICARD_OMEGA)
     w_k = w_{k-1} + omega * (wNext - w_{k-1})
  6. record the row of 3.4; stop when
       fNorm_k < --stop-k (1e-7 K)                              -> "converged"
       or fNorm_k < --floor-k (1e-5 K) and fNorm has not decreased
          for 5 consecutive k                                    -> "floor"
       or k = 1000 (a runaway guard, 33 times the production cap of 30; not an outer cap)
                                                                 -> "not converged"
     Above 1e-5 K a non-decreasing stretch never stops the run (alpha_f = 0.5 is a two-state
     iteration, and safeguard steps make fNorm non-monotone).
```

Floor estimate (numerics check): the solid PCG at `10^{-12}\|b\|` with `\|b\| \approx 2` W and
`\lambda_{min} \approx \frac{\sum G_{sf}}{N} \approx 1.8\times10^{-5}` W/K gives an error of order `10^{-7}` K, so a
genuine floor sits near `10^{-7}` K, two decades below the floor label threshold.

Variants (a3): `--ks 390` (copper, the fixture's 390 W/(m K)) and `--ks 15`; `--alpha-f 1.0` (no
fluid-temperature under-relaxation) and `--alpha-f 0.5` (the kickoff's toy value).

### 3.3 One fluid-energy evaluation

Assemble the upwind matrix once per evaluation (fluxes fixed); deferred-correction sweeps: solve
with BiCGStab (`--energy-tol 1e-12`, max 20,000, warm from the current `\theta`), recompute the
correction from the new `\theta`, repeat until `\max|\Delta\theta| \leq 10^{-10}` K (`--sweep-tol-k`) or 200
sweeps (record the sweep count and whether 200 was reached). **Named deviation:** the kickoff's
energy tolerance is `10^{-10}` relative per evaluation; the a3 runs use `10^{-12}` so that `fNorm` can
be resolved to `10^{-7}` K (the measurement floor), and the envelope runs (3.5) use the kickoff's
`10^{-10}`. **Choice:** the correction converges inside
each evaluation, so the measured contraction belongs to the seam alone (see open choice 6 for the
cheaper lagged variant). With `--dc-lagged` each evaluation does one sweep and the correction comes from the
previous outer iterate's `\theta` (information run S5L only).

### 3.4 What is recorded per outer iteration (`outer.tsv`)

`k`, `fNorm_k` (K), `\lambda_k = fNorm_k/fNorm_{k-1}`, `\omega_k`, `\max|\Delta\theta_P|` (fluid),
`Q_{wall}` (W, `\sum G_{sf}(w_f - \theta_P)`), `Q_{adv}` (W, `\sum_{out} m_f c_p\theta_P` minus inflow,
which is 0), `Q_{solid}` (W, `\sum h\Delta x^2(\theta_s - \theta_{used})`), `P_{die}`, per-bore duty and
the production `qRes` (the shape `evalG` uses: `\max_{bores}\frac{|Q^k - Q^{k-1}|}{\max(|Q^{k-1}|,\,0.02\max(P,1))}`),
`heatClosed` (per bore `|Q_{wall} - Q_{adv}| \leq 10^{-4} + 10^{-3}|Q|` W), solid PCG iterations and
relative residual, energy BiCGStab iterations summed over sweeps, sweeps.

`result.json` adds: `status` (`converged`, `floor`, `not converged`), `kProduction` (first `k`
with `fNorm < 0.05` K, `qRes < 0.01` and `heatClosed`, the acceptance test of the outer loop in
singlePhase/couple.cpp:587) and `evalsProduction = kProduction + 1`, `kTight` (first `k` with
`fNorm < 10^{-6}` K) and `evalsTight = kTight + 1`, the floor, `\lambda_{asym}` = geometric mean of
`\lambda_k` over the `k` with `10^{-6} \leq fNorm_{k-1} \leq 10^{-1}` K that do not follow a safeguard step
(`\omega_{k-1} = 0.25`), `\lambda_{max}` over the same `k`, the `\lambda_k` of rows after a safeguard step
reported separately, safeguard count, the predicted G7(b) band `W_{TOL}\frac{\lambda}{1-\lambda}` with
`W_{TOL} = 0.05` K, outlet mixed temperature, peak solid `\theta`, and the ledger value
`|P_{die} - Q_{adv}|` at `kProduction` (recorded, not gated; V10).

**Counting convention.** Production counts the bootstrap as evaluation 1
(`couple.cpp:550-552`: `int evals = 0; ... evalG(nullptr); evals++`) and runs further evaluations
only while `evals < maxOuter` with `maxOuter = 30` (`:336`, `:571`), so it accepts at most `k = 29` in
this plan's numbering. `evalsProduction` is production's count. An a3 run with
`evalsProduction > 30` (that is `kProduction \geq 30`), or with no `kProduction` at all, triggers the
D-E19-7 contingency decision (the kickoff's "a count above 30").

### 3.5 The envelope run (`coupled` mode, D-E19-16)

D-E19-16's envelope is "VC-1 at 0.5 mm runs within 120 s and 512 MiB", and VC-1 is a Coupled run
at 100 W (D-E19-14): the flow solve, then the fluid energy and the seam against the solid. A
flow-only run understates it. `e19_alpha coupled` runs both in one process, so one
`/usr/bin/time -v` gives the wall time and the peak RSS of the whole thing:

1. `runProjection` exactly as a `flow` run (frozen `\Delta\tau` rule, van Leer, 2.10 criteria).
2. If the flow converged, `runSeam` in production form (`SeamControls::production`): `k_s = 390`,
   `\alpha_f = 1`, 100 W on the 30,20,20,20 mm die; solid tolerance `10^{-8}` (production's strict
   tolerance, `couple.cpp:464`) and `maxIterations = 5000` (production's default, `:458`); energy
   BiCGStab `10^{-10}` (the kickoff's); deferred-correction sweeps converged inside each evaluation
   to `10^{-8}` K (**Choice**, consistent with a3's form; the `10^{-10}` K sweep stop is below what a
   `10^{-10}` relative solve resolves); stop at the first `k` that meets `fNorm < 0.05` K,
   `qRes < 0.01` and `heatClosed` (the production acceptance), cap `evalsProduction = 30`; then one
   final solid solve at `10^{-8}` (production's polish, `:615-622`) and the ledger
   `|P_{die} - Q_{adv}| \leq 10^{-3} + 0.01P_{die}` W on it (recorded).
3. `result.json`: the flow block, the seam block, `status` (`accepted`, `refused` at the cap,
   `flow-not-converged`).

**Choice:** in the envelope runs the solid and energy problems are posed in absolute temperature
(`T = T_{in} + \theta`, Robin `T_f` and `initialT` absolute), as production poses them. The relative
tolerances are measured against `\|b\|`, which then contains the Robin `h\Delta x^2T_f` terms of about
300 K, so the same `10^{-8}` is looser in absolute form than in `\theta`; posing the envelope runs in
`\theta` would overstate production's iteration counts. The a3 runs keep `\theta` (3.1), where the tight
tolerance is the point.

The envelope figure is the wall time and peak RSS of this one process at the default width. The
D-E19-16 rule is stated on it (6.5), never on a flow-only run.

## 4. SIMPLEC `p'` variant on one straight bore

- Geometry: `bore` at `cpm 2` (8 cells across, 70 mm). Optional `cpm 4`.
- Flows: `\dot m = 6.832\times10^{-5}` kg/s (`Re = 20`, developed after about 10 mm, the check
  flow) and `\dot m = 2.5\times10^{-3}` kg/s (TW-R02 per bore, `Re = 732`).
- Algorithm (no pseudo-time; momentum under-relaxation `\alpha_u`, default 0.8; no pressure
  relaxation): solve `\frac{a_P}{\alpha_u}u^* - \sum a_{nb}u^*_{nb} = b + (1-\alpha_u)\frac{a_P}{\alpha_u}u^n - (p_Q - p_P)\Delta x^2`
  with the operator of 2.5 minus the pseudo-time term; per Interior face
  `d_f = \frac{\Delta x^2}{a_P/\alpha_u - \sum a_{nb}}`; `p'` system with per-face conductance
  `G_f = \rho\Delta x^2 d_f` (outflow face: `2\rho\Delta x^2 d_{up}`, `d_{up}` of the upstream face),
  `\sum_f G_f(p'_P - p'_{nb}) + [\mathrm{out}]\,G_{out}p'_P = -\sum_{f\in P}m^*_f`; correct
  `m_f = m^*_f - G_f(p'_{hi} - p'_{lo})`, `p \mathrel{+}= p'`.
- The `p'` system is a hand-built `AssembledSystem` (`assemble.hpp`): `n` = fluid cells,
  `active` = `fid` (shared, full grid), `nbTable` (6n, fluid neighbours or -1, order -x..+z),
  `Gf` (6n), `diag = \sum Gf + G_{out}`, `b`, `x0 = 0`, `G = 0`, `diagScalar` empty, `earlyOut`
  false; solved by `solveAssembled(A, problem, pool.tp, workspace)` with the spike's own
  `CpuWorkspace` (`cg_cpu.hpp`), `problem.tolerance = 10^{-10}`, `maxIterations = 100000`.
- Start from the step-0 field of 2.10 (same routine, same field as the projection). Same
  convergence criteria as 2.10 with "step" read as "outer iteration", and the same absolute
  momentum target `10^{-8}r_{mom}(0)` computed by the same `steadyMomentumResidual` (SIMPLEC's first
  outer residual has no transient term, so "relative to its own first" would give the two methods
  different targets). Cap 3000.
- Compared with the projection on the same case: agreement of the steady fields
  `\max_f\frac{|m_f^{S} - m_f^{P}|}{\dot m_b} \leq 10^{-6}` and
  `\left|\frac{\Delta p_{core}^{S}}{\Delta p_{core}^{P}} - 1\right| \leq 10^{-6}` (both converge to the
  same discrete equations, so they must agree to solver tolerance; a larger difference is a bug);
  cost: outer iterations, total `p'` (or `\phi`) PCG iterations, total BiCGStab iterations, work
  `\sum(\mathrm{iterations}\times n)` and the `/usr/bin/time` wall time; robustness at
  `\alpha_u = 0.7` and 0.9. These numbers are the gate's evidence for "projection or SIMPLEC".

## 5. Analytic checks (each proves one piece before any measurement)

All checks run from `e19_alpha check --which <name>` with names `v1` to `v12` (several may be
given, comma-separated); `--which smoke` runs v1, v2, v3, v4-lite (V4 at cpm 2 and 3 only, the
(8,12) order, so no smoke case exceeds 600,000 total cells), v6 and v9 (under a minute), `all`
runs every one. Each prints `PASS`/`FAIL` lines and exits non-zero on a failure. V4 and V7 at
`bore cpm 4` (921,600 total cells) are runs above 600,000 cells and belong to the repeat set (6.7).

**V1 Writer and reductions.** `fmt(0.1) = "0.1"`, `fmt(-0.0) = "-0"`, `fmt(1e-300) = "1e-300"`,
NaN and infinities print `null` and set a flag; `dotFixed` of a fixed pseudo-sequence
(`a_i = \frac{i \bmod 97}{97} - 0.5`, no `rand`) gives the same bits at widths 1, 3, 8 and 20.

**V2 BiCGStab.** (a) Identity: 1 iteration. (b) `A = [[1, 2], [0, -1]]`, `b = (1, 1)` (a nonzero
diagonal, so the Jacobi preconditioner exists): `M^{-1}b = (1, -1)`, `v = AM^{-1}r_0 = (-1, 1)`,
`\hat r\cdot v = 0` at the first step; the restart from `x = 0` reproduces it, so the expected result is
`breakdownRestarts = 1` and `Breakdown`. (b') A true-residual miss forced by a test hook that
perturbs the recursive residual: two `residualRestarts`, then `Stagnated`. (c) A
non-symmetric 7-point upwind operator on a 10 x 7 x 5 box (coefficients from a fixed formula), with
`b = Ax^{\star}`: `\frac{\|x - x^{\star}\|_\infty}{\|x^{\star}\|_\infty} \leq 10^{-9}` at `relTol = 10^{-12}`.
(d) The same at widths 1 and 8: memcmp of `x` equal.

**V3 Poisson operator identity.** On `bore cpm 2`, an arbitrary fixed field
`\phi^{\star}_P = \sin(0.37 i) + \cos(0.53 j) + 0.1k` (grid indices) and a hand-assembled operator
written independently of the wrapper (`Q = A_{hand}\phi^{\star}`): the wrapper at tolerance
`10^{-13}` returns `\frac{\|\phi - \phi^{\star}\|_\infty}{\|\phi^{\star}\|_\infty} \leq 10^{-8}`.

**V4 Poisson manufactured solution.** On `bore` at cpm 2, 3, 4 (8, 12, 16 cells across), with the
bore occupying `x_0 \leq x \leq x_1` (`L = x_1 - x_0`), `y_0 \leq y \leq y_0 + W`, `z_0 \leq z \leq z_0 + H`:

`\phi = \cos\frac{\pi(y - y_0)}{W}\,\cos\frac{\pi(z - z_0)}{H}\,\sin\frac{\pi(x_1 - x)}{2L}`,
`\nabla^2\phi = -\left[\left(\frac{\pi}{W}\right)^2 + \left(\frac{\pi}{H}\right)^2 + \left(\frac{\pi}{2L}\right)^2\right]\phi`.

It satisfies Neumann on the walls and at `x_0` and `\phi = 0` at `x_1`. Source
`Q_P = -\Delta x^3\,\nabla^2\phi(x_P)`; solve at `10^{-13}`. Errors
`e_\infty = \max_P|\phi_P - \phi(x_P)|`, `e_2 = \left(\frac{1}{N}\sum_P(\phi_P - \phi(x_P))^2\right)^{\frac{1}{2}}`,
orders `p = \frac{\ln(e_{h_1}/e_{h_2})}{\ln(h_1/h_2)}` for (8,12) and (12,16). Pass:
`1.8 \leq p_2 \leq 2.2`; `p_\infty \geq 1.8` reported (half-cell Dirichlet cells are first-order
locally, second order globally).

**V5 Energy operator, manufactured solution (G8-lite).** A short bore 4 x 4 x 16 mm at
`\Delta x` = 0.5, 0.25, 0.125 mm (a `--case` independent box built in `checks.cpp`), all `x`-faces
at the uniform plug flux `\rho U\Delta x^2`, walls adiabatic (`G_{sf} = 0`),

`\theta = \cos\frac{\pi(x - x_0)}{L}\cos\frac{\pi(y - y_0)}{W}\cos\frac{\pi(z - z_0)}{H}`,
source `S = \rho c_p U\frac{\partial\theta}{\partial x} - k_f\nabla^2\theta` per unit volume,

with inflow `\theta_{in}` per face equal to `\theta` at the face centre (consistent with Danckwerts,
since `\partial_x\theta = 0` at `x_0`) and zero diffusive flux at the outflow (`\partial_x\theta = 0` at
`x_1`). `U` chosen for a cell Peclet number `\frac{\rho c_p U\Delta x}{k_f} = 10` on the coarsest grid.
Pass: upwind `0.8 \leq p_{1}, p_{2} \leq 1.2`; van Leer `1.8 \leq p_{1}, p_{2} \leq 2.2` (L1 and L2, G8's
band); maximum norm reported only (the limiter is first order at extrema). The manufactured
profiles are monotone along every grid line inside the box, so the limiter clips only at the
boundaries.

**V6 Steadiness detector.** Feed the detector synthetic residual and probe sequences (no solver):
(a) `0.97^n`: converges, flag never raised; (b) `0.995^n`: flag raised at step 150
(`firstStallStep = 150`, since `0.995^{50} = 0.778 > 0.5`), the run continues and converges
(`converged`, "converged-slow"); (c) `1 + 0.1\sin(0.3n)` after step 120 with probes following the
same sine: plateau stop two windows after the plateau starts, status `oscillating`; (d) the same
residual plateau with monotone drifting probes: `stalled`, never `oscillating`; (e) a sequence still
decreasing at 0.999 per step at the cap: `cap`.

**V7 Developed duct flow (G1, both stages, on the projection).** `bore` at cpm 2, 3, 4,
`\dot m = 6.832\times10^{-5}` kg/s (`Re = 20`). Section-mean pressures at the cell layers centred
nearest `x = 40` and `x = 60` mm give `G_{3D} = -\frac{dp}{dx}`. The 2-D discrete Poiseuille problem
on the same cross-section, `-\mu\nabla_h^2u = G` with the half-cell ghost `u_g = -u_P`, solved by
the spike's own PCG to `10^{-14}`, gives `G_{2D}` for the same mean velocity. Exact values, for a duct
`-a \leq y \leq a`, `-b \leq z \leq b`, `a \leq b`:

`u(y,z) = \frac{16a^2}{\mu\pi^3}\left(-\frac{dp}{dx}\right)\sum_{i=1,3,5,\dots}(-1)^{\frac{i-1}{2}}\left[1 - \frac{\cosh\frac{i\pi z}{2a}}{\cosh\frac{i\pi b}{2a}}\right]\frac{\cos\frac{i\pi y}{2a}}{i^3}`

`Q = \frac{4ba^3}{3\mu}\left(-\frac{dp}{dx}\right)\left[1 - \frac{192a}{\pi^5 b}\sum_{i=1,3,5,\dots}\frac{\tanh\frac{i\pi b}{2a}}{i^5}\right]`,
`f\,Re_{D_h} = \frac{2D_h^2}{\mu U}\left(-\frac{dp}{dx}\right)`, `D_h = \frac{4ab}{a+b}`, `U = \frac{Q}{4ab}`.

The series (to `i = 399`) gives 56.9083 (square) and 62.1922 (aspect 0.5) (scratch `duct.cpp`;
the kickoff's 56.908 and 62.192). The 2-D discrete values (scratch) are -5.551 %, -2.578 % and
-1.474 % at 8, 12 and 16 cells for the square, Richardson 8/16 gives -0.115 %, and the three-level
observed order is about 1.83 (from
`\frac{f_8 - f_{12}}{f_{12} - f_{16}} = \frac{1 - (2/3)^p}{(2/3)^p - (1/2)^p}`). Pass:
stage 1 `\left|\frac{G_{3D}}{G_{2D}} - 1\right| \leq 10^{-3}` (G1's 0.1 %) and the section profile at
`x = 50` mm within `10^{-3}U` of the scaled 2-D profile; stage 2 Richardson `\frac{4f_{16} - f_8}{3}`
within 0.5 % of 56.908; observed order reported (expected 1.83; G1's band is 1.8 to 2.2).
The series self-check reproduces 56.908 and 62.192 to `10^{-4}`.

**V8 Mass bookkeeping (every flow run).** At every step
`\left|\sum_P\sum_{f\in P}m_f - (\dot m_{out} - \dot m_{in})\right| \leq 10^{-12}\dot m_b` per bore (the
telescoping identity of the face bookkeeping, to round-off); at convergence per bore
`\frac{|\dot m_{in} - \dot m_{out}|}{\dot m_b} \leq 10^{-10}` and
`\max_P\frac{|\sum_f m_f|}{\dot m_b} \leq 10^{-9}` (G6). Also, for every assembled momentum row after
step 0: `a_P > 0`, `a_{nb} \geq 0`, `a_P \geq \sum a_{nb}`, with violations counted by cause:
`mMatrixViolations.interior` (rows with no backflow outflow neighbour; must be 0) and
`mMatrixViolations.outflowBackflow` (rows whose deficit comes from the fold of a backflow outflow
face; recorded, not gated). The count of outflow faces with `m_{out} < 0` (backflow at the outlet)
is recorded.

**V9 Field file round trip.** A synthetic field on `bore cpm 2` (face fluxes and pressures from a
fixed formula of the indices): save, load, save; the two files are byte-identical and the loaded
arrays equal the originals bit for bit.

**V10 Exchange-loop energy balance (every seam run, every outer iteration).** Fluid:
`|Q_{wall} - Q_{adv}| \leq 10^{-9}\,\mathrm{W} + 10^{-8}|Q_{wall}|`; solid:
`|P_{die} - Q_{solid}| \leq 10^{-6}P_{die}`; at `kProduction`: `|P_{die} - Q_{adv}|` is recorded, not
gated (production checks its ledger after the polish solve, `couple.cpp:615-631` and `:716-736`,
not on the raw iterate; with `fNorm < 0.05` K over 147,456 faces of `G_{sf} = 3.05\times10^{-4}` W/K the
raw iterate can be up to about 2.2 W off, against a 1 W band); at the end of a run with status
`converged` or `floor`: `|P_{die} - Q_{adv}| \leq 10^{-6}P_{die}` (gated). A `not converged` run reports
the value only. The fixed point is the monolithic discrete solution because both partial residuals
vanish at it; G7's oracle stays θ's.

**V11 Width invariance.** `flow` on `par cpm 2` and `seam` on `serp cpm 2` at `--threads 1` with
`CRYO_HOST_THREADS=1` and at `--threads 8` with it unset: all compared files byte-identical.

**V12 Momentum convection operator, manufactured solution.** V7 runs developed flow, where
`\mathbf{u}\cdot\nabla\mathbf{u}` vanishes, and P1 compares two solvers of one operator, so neither sees a
bug in the lateral `F` signs, the face-CV flux averages, the `UU` selection on staggered lines or
the outflow fold. V12 tests them directly. Box: V5's 4 x 4 x 16 mm box at the same three `\Delta x`
(built in `checks.cpp`), with inflow port faces on `-x` and `-y`, outflow port faces on `+x` and
`+y`, walls on `\pm z`. Frozen, uniform, divergence-free advecting flux `(U, V, 0)`, `V = 0.5U`,
`U` for a cell Reynolds number `\frac{\rho U\Delta x}{\mu} = 10` on the coarsest grid; no pressure
(the components are passive under a frozen flux). Manufactured fields with
`\xi = \frac{x - x_0}{L}`, `\eta = \frac{y - y_0}{W}`, `\zeta = \frac{z - z_0}{H}`:

`u = \cos(\pi\xi)\cos(\pi\eta)\sin(\pi\zeta)` on the `x`-faces, `v = \frac{1}{2}\cos(\pi\xi)\cos(\pi\eta)\sin(\pi\zeta)` on
the `y`-faces, `w = 0`,

which vanish on the `z` walls (no-slip), have zero normal gradient at both outflow planes (so the
zero-gradient fold is consistent) and give the inflow values at both inflow planes (the tangential
value at an inflow plane is the field's value there instead of 0, through the known-value path of
2.5). Source per unit volume `S_u = \rho(U\partial_x u + V\partial_y u) - \mu\nabla^2 u` (and the same for
`v`), added at each face-CV centre times `\Delta x^3`. Pass: upwind `0.8 \leq p \leq 1.2`, van Leer
`1.8 \leq p \leq 2.2`, in L1 and L2 for both components; maximum norm reported. (The optional
reversal check the numerics review mentioned, the bore with the inlet at `x = 75` mm, is left out:
it needs a generator spec with swapped ports, and V12 covers the operator.)

## 6. Run matrix (E19.a2, a3, a4)

### 6.1 Command forms

```
e19_alpha flow    --case par|serp|bore --cpm 2|3|4 --mdot-total-kg-s X --scheme vanleer|upwind
                  --dtau-rule cfl|visc --dtau-c C [--max-steps 3000] [--save-field F] --threads N --out DIR
e19_alpha simplec --case bore --cpm 2|4 --mdot-total-kg-s X --alpha-u 0.8 --threads N --out DIR
e19_alpha seam    --case serp|par --cpm 2|4 --load-field F --ks 390|15 --alpha-f 1|0.5
                  --power-w 100 --die-mm 30,20,20,20 [--dc-lagged] --threads N --out DIR
e19_alpha flow    ... --restart-field F --perturb 1e-3 --dtau-s X --no-stop --max-steps 4000
                  (time-accurate probe, 2.10)
e19_alpha coupled --case serp --cpm 2 --mdot-total-kg-s X --dtau-rule R --dtau-c C
                  --power-w 100 --die-mm 30,20,20,20 --threads N --out DIR      (envelope, 3.5)
e19_alpha bench-poisson  --case serp --cpm 2|3|4 --repeat K --threads N --out DIR
e19_alpha bench-bicgstab --case serp --cpm 2|3|4 --repeat K --threads N --out DIR
e19_alpha check   --which smoke|all|duct|... [--out DIR]
e19_alpha --version                       (prints E19A_GIT_SHA; used by the scripts, 1.2)
common: --rss-file F (peak memory from the OS at exit; not compared)
```

`--out` must not exist (the program refuses an existing directory). `--threads 0` is the default
width. `--die-mm x,y,w,d` in plate-local mm on the bottom face. `--load-field` refuses a file whose
header (case, cpm, fluid count, face counts) does not match.

### 6.2 Files per run

| File | Compared byte for byte | Content |
| --- | --- | --- |
| `result.json` | yes | summary, fixed key order (6.3) |
| `history.tsv` | yes | flow and simplec: one row per step |
| `outer.tsv` | yes | seam: one row per outer iteration (3.4) |
| `field.bin` | yes | flow with `--save-field`: the final field, whatever the status (the header records status and step) |
| `admission.json` | no | the `admission[]` block (Vogel fit, a libm `pow`), kept out of the compared files |
| `run-info.json` | no | command line, `E19A_GIT_SHA`, requested and resolved widths, the values of `CRYO_HOST_THREADS` and `CRYO_SOLVER_THREADS` as seen by the process, host |
| `build-id.txt` | no | written by the script: `git rev-parse HEAD`, dirty flag (must be clean), `sha256sum` of the executable |
| `load.txt` | no | written by the script before the run: `uptime` and `ps -eo pid,pcpu,rss,comm --sort=-pcpu \| head -n 8` |
| `time.txt` | no | `/usr/bin/time -v` output |
| `rss.txt` | no | `--rss-file` |
| `stdout.txt`, `stderr.txt` | no | logs |

Compared files carry no path, command line, width, host, time, git SHA or libm-transcendental value
(section 0); those live only in the files marked "no".

`history.tsv` columns: `step dtau rMom rMomNorm rMomU rMomV rMomW rCont dmMax massImbMaxRel pcgIts pcgRelRes pcgColdIts bicgU bicgV bicgW stallFlag probe1 probe2 probe3`
(row 0 is the step-0 field; `pcgColdIts` is `-1` when no cold probe ran). Probes (m/s, the nearest `x`-face to the point; ties
go to the lower face index): `serp` P1 `(63.0, 15.1, 5.1)` mm (pass 1 after turn 1), P2
`(17.0, 33.1, 5.1)` (pass 4 after turn 3), P3 `(63.0, 51.1, 5.1)` (pass 7 after turn 6); `par` and
`bore` `(40.0, 9.1, 5.1)`, `(20.0, 9.1, 5.1)`, `(60.0, 9.1, 5.1)`.

`result.json` for `flow` (keys in this order): `schema` (`"e19-alpha-flow-2"`), `case`, `cpm`,
`nx`, `ny`, `nz`, `totalCells`, `solidCells`, `fluidCells`, `bores`, `inflowFaces[]`,
`outflowFaces[]`, `interiorFaces{x,y,z}`, `wettedFaces`, `mdotTotal`, `mdotPerBore`, `rho`, `mu`,
`uIn`, `Ub`, `reBore300K`, `scheme`, `dtauRule`, `dtauC`, `dtau`, `poissonTol`, `bicgTol`, `status`
(`converged|stalled|oscillating|cap`), `steps`, `firstStallStep` (-1 if never), `stepsToNorm[]`
(first step below `10^{-6}`, `10^{-8}`, `10^{-10}` of `\dot m_{tot}U_b`, -1 if never), `rMom0`,
`rMomFinal`, `rMomNormFinal`, `rContFinal`, `momFloorMargin`, `massImbalanceRel[]`,
`poisson{coldStep0, coldProbes[[step,its]...], warmMean, warmMax, warmOverCold, total}`,
`bicgstab{u{total,max}, v{...}, w{...}, breakdownRestarts, residualRestarts, breakdowns, stagnated,
maxReached}`, `mMatrixViolations{interior, outflowBackflow}`, `outletBackflowFaces`, `dpCorePa[]`,
`passMidPressurePa[]` (`serp`: the section mean at `x = 40` mm per pass),
`recirculationFaceFraction` (`x`-faces in the straight runs `9 < x < 71` mm whose flux opposes the
pass direction), `probesFinal[]`, `stallLastRatio`; for a time-accurate probe also `ta{dtau,
steps, perturb, growthRate, period, detectionThreshold}`. (`coldStep0` is the step-0 Poisson,
always cold; a2's comparison with the derived 2,006 uses it and the step-1 cold probe.)

`admission.json` (not compared): for 100 and 200 W, `Tgate`, `reGate` (2.1 fit, D-E19-3 formula
`T_{gate} = T_{in} + \max\left(10\,\mathrm{K},\ \frac{1.5Q}{\dot m c_p}\right)`, `Re = \frac{4\dot m}{\mu P}`).
`summarize.py` may recompute it; it never enters a byte comparison.

`field.bin` (little-endian): magic `E19AFLD1`, int32 version 2, int32 case, int32 cpm,
int32 status (0 converged, 1 stalled, 2 oscillating, 3 cap), int32 steps, int64 fluidCells,
int64 faces[3], double mdotTotal, then `m` on every face of `F[0]`, `F[1]`, `F[2]` (inflow and
outflow included), then `p` per fluid cell. Every header field is written by its own `fwrite`
call (no struct, so no padding bytes), and read with size checks. `seam` refuses a field whose
status is not 0; `--restart-field` accepts any status.

### 6.3 Formatting

`fmt(double)`: `std::to_chars(first, last, value)` (shortest round-trip, no precision argument),
NaN and infinities written as `null`. Integers through `std::to_chars`. JSON: one key per line, two
spaces of indent, arrays inline with `", "`, no trailing spaces, final LF. TSV: a header line, tab
separators, LF. Files opened with `std::ios::binary`.

### 6.4 Flows and their numbers

Reynolds numbers `Re = \frac{4\dot m_b}{\mu P}` with `P = 16` mm; gate values from 2.1 (scratch, they
reproduce the kickoff's):

| Flow id | Case | `\dot m` total | Per bore | `U_b` (m/s) | Re at 300 K | Re at gate, 100 W | Re at gate, 200 W |
| --- | --- | --- | --- | --- | --- | --- | --- |
| TW-R01 | par | 0.010 kg/s | 1.25 g/s | 0.0784 | 366 | 451 | |
| TW-R02 | par | 0.020 kg/s | 2.5 g/s | 0.157 | 732 | 903 | 903 |
| TW-R03 | par | 0.040 kg/s | 5 g/s | 0.314 | 1,464 | 1,805 (at 300 W, TW-R03's load) | |
| SP2 | serp | 0.002 kg/s | 2 g/s | 0.125 | 585 | 839 | 1,125 |
| SP3 | serp | 0.003 kg/s | 3 g/s | 0.188 | 878 | 1,125 | 1,396 |
| SP4 | serp | 0.004 kg/s | 4 g/s | 0.251 | 1,171 | 1,444 | 1,678 |
| SP5 | serp | 0.005 kg/s | 5 g/s | 0.314 | 1,464 | 1,805 | 1,963 |
| B20 | bore | `6.832\times10^{-5}` kg/s | | 0.0043 | 20 | | |
| B732 | bore | 0.0025 kg/s | | 0.157 | 732 | | |

### 6.5 The matrix

Times are rough estimates for this machine with nothing else running: `T1` at one thread (solver
pools and host passes at width 1, 6.6), `Td` at the default width. They are built from a per-step
cost times a step range, with the arithmetic in
`/home/jiachengliu/e19-scratch/alpha/scratch/cost-v2.txt`. Basis (scratch `est.cpp`, single thread,
re-run 2026-12-11): cold Jacobi-PCG takes 1,943 / 2,954 / 3,970 iterations to `10^{-6}` on `serp` at
1/2, 1/3, 1/4 mm (1,989 and 4,066 to `10^{-10}`; the count barely depends on the tolerance; the
kickoff derived 2,006 / 3,048 / 4,089) and 259 on `par` at 1/2 mm (kickoff 284); a surrogate
momentum system needs 926 to 1,175 BiCGStab iterations per solve at 1/2 mm and 1,964 to 2,232 at
1/4 mm for `\Delta\tau` of 1 s and above (to `10^{-8}`; the plan's `10^{-10}` needs more); the energy
operator 1,418 (2 g/s) and 9,460 (3 g/s, erratic) at 1/2 mm and 2,768 at 1/4 mm to `10^{-10}`.
Rates: 2.5 ns per cell-iteration for the conduction PCG (kickoff), 9 ns per unknown-iteration for
BiCGStab (scratch 7.3 to 11.1). Per pseudo-step at T1 (warm Poisson 0.6 to 1.0 of cold, three warm
momentum solves, plus 10 %): `serp` 1.2-2.8 s at 1/2 mm, 6-14 s at 1/3 mm, 21-45 s at 1/4 mm;
`par` 0.27-0.52 s, 1.3-2.7 s, 4.5-9 s. The momentum BiCGStab, not the Poisson, is the larger share
on `serp` at every grid (about 0.9-2.2 s of the 1.2-2.8 s at 1/2 mm). Pseudo-steps: 150 to 400 at
1/2 mm, 150 to 500 at 1/3 mm, 150 to 600 at 1/4 mm (assumed; B12 measures). Default width 2.5 to
3.5 times faster at width 4, 3 to 5 at width 8, 4 to 7 at width 16 (assumed; the W2 probe gave 2
times on a whole app run). Every figure below is an estimate, not evidence.

**Calibration (build step B12):**

| Run | Case, cpm, flow | Variants | Records | Td each | Above 600k total |
| --- | --- | --- | --- | --- | --- |
| C1-C8 | serp 2, SP3 | `cfl` C in {10, 40, 160, 640}; `visc` c in {0.003, 0.01, 0.03, 0.1} | steps, work, status | 1 to 8 min | no |
| C9-C16 | par 2, TW-R02 | the same eight | the same | 0.2 to 1.5 min | no |
| C17-C18 | serp 3, SP3 | the best `cfl` and the best `visc` | scaling of steps with `\Delta x` | 3 to 40 min | yes (repeat set, 6.7) |

Selection rule (the builder applies it and records it; the lead may overrule): the rule and constant
with the least total weighted work `\sum_{solves}\mathrm{iterations}\times n\times t`, with `t` the measured
ns per cell-iteration of BP1 (PCG) and BB1 (BiCGStab) from build step B11, summed over C1-C18
among those that converge on every calibration case; ties (within 5 %) go to `cfl` (the kickoff's
rule).

**E19.a2, cost (all `--scheme vanleer`, the frozen `\Delta\tau` rule):**

| Run | Case, cpm | Flow | Total cells | Fluid | Above 600k total | T1 | Td | RSS (est.) |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| F1 | par 2 | TW-R02 | 384,000 | 71,680 | no | 0.5-3.5 min | 0.2-1.5 min | 60-90 MB |
| F2 | par 3 | TW-R02 | 1,296,000 | 241,920 | yes | 2-23 min | 0.5-8 min | 180-250 MB |
| F3 | par 4 | TW-R02 | 3,072,000 | 573,440 | yes | 8-90 min | 1-23 min | 400-550 MB |
| F4 = M3a | serp 2 | SP3 | 384,000 | 73,472 | no | 3-19 min | 1-8 min | 60-90 MB |
| F5 = M3b | serp 3 | SP3 | 1,296,000 | 247,968 | yes | 15-115 min | 3-40 min | 180-250 MB |
| F6 = M3c | serp 4 | SP3 | 3,072,000 | 587,776 | yes | 53-450 min | 8-110 min | 400-550 MB |
| F7 | par 2 | TW-R01 | 384,000 | 71,680 | no | 0.5-3.5 min | 0.2-1.5 min | 60-90 MB |
| F8 | par 2 | TW-R03 | 384,000 | 71,680 | no | 0.5-5 min | 0.2-2 min | 60-90 MB |
| BP1-BP3 | serp 2/3/4 | bench-poisson, K = 20 cold | | | 3, 4: yes | 0.3-1 / 1-2 / 2.5-5 min | | |
| BB1-BB3 | serp 2/3/4 | bench-bicgstab, K = 20 | | | 3, 4: yes | 0.5-2 / 2-6 / 5-15 min | | |

F1 to F6 at one thread and at the default width give the a2 table. The bench runs give ns per
cell-iteration from `/usr/bin/time` (a K = 0 run subtracts setup), so the Poisson share of a flow
run is `\frac{\sum\mathrm{PCG\ its}\times n\times t_{PCG}}{\mathrm{wall}}` without any clock in the program.
Every Poisson count is recorded with its tolerance beside it (`poissonTol` in `result.json`).

**D-E19-16 envelope (3.5, `coupled` mode, `serp cpm 2`, 100 W, `k_s = 390`, `\alpha_f = 1`):**

| Run | Flow | Total cells | Solid / fluid | Above 600k | T1 | Td |
| --- | --- | --- | --- | --- | --- | --- |
| E2 | SP2 (2 g/s) | 384,000 | 310,528 / 73,472 | no | 3-25 min | 1-10 min |
| E3 | SP3 (3 g/s) | 384,000 | 310,528 / 73,472 | no | 3-25 min | 1-10 min |
| E4 | SP4 (4 g/s) | 384,000 | 310,528 / 73,472 | no | 3-30 min | 1-12 min |

Each at the default width, run alone, timed with `/usr/bin/time -v` (and once at T1 for the a2
table). The envelope figure is the wall time and peak RSS of the one process; the published step's
run is the envelope case, the other two are information. The estimate (1 to 10 min at the default
width) says the 120 s envelope is likely missed, and that the momentum BiCGStab, not the Poisson,
would be the larger share of the miss.

Contingency evidence recorded with the numbers (the owner rules; open choice 15 and section 9
item 14): at 1/2 mm, the envelope run of the published step against 120 s and 512 MiB, with its
phase shares (Poisson, momentum BiCGStab, energy, solid PCG) from the bench rates; F4's step-0 cold
count and warm mean against the derived 2,006. At 1/3 and 1/4 mm, which have no envelope
(D-E19-16) and whose Poisson question the kickoff leaves to κ ("Outstanding for the owner"), F5 and
F6's cold and warm counts and the warm/cold ratio are reported as evidence for κ, with no α rule
attached.

**E19.a4, steadiness map (`serp`, all four flows at all three grids; the 3 g/s row is F4-F6):**

| Run | cpm | Flow | Above 600k | T1 | Td | Notes |
| --- | --- | --- | --- | --- | --- | --- |
| M2a, M2b, M2c | 2, 3, 4 | SP2 | b, c | 3-19 / 15-115 / 53-450 min | 1-8 / 3-40 / 8-110 min | M2a and M2c with `--save-field` (a3 inputs) |
| M3a-c | 2, 3, 4 | SP3 | b, c | as F4-F6 | | = F4, F5, F6 |
| M4a-c | 2, 3, 4 | SP4 | b, c | 3-25 / 15-150 / 53-600 min | 1-10 / 3-50 / 8-150 min | more steps likely |
| M5a-c | 2, 3, 4 | SP5 | b, c | as M4 | as M4 | |
| U* | as the stalled run | as the stalled run | as it | up to the cap of 3,000 steps: 17.5-37.5 h T1 at 1/4 mm, 5-12 h at 1/3 mm | 2.5-9.4 h at 1/4 mm | `--scheme upwind`, for a run whose final status is `stalled`, `oscillating` or `cap` |
| T* (open choice 9) | as the stalled run | as the stalled run | as it | as U* | as U* | limiter at `\Delta\tau/4`, only when the U* run also ends `stalled`, `oscillating` or `cap` |
| TA1, TA2 (open choice 16) | 2 | the published candidate step, and the next step up | no | 10-27 min | 3-11 min | time-accurate probe (2.10), restarted from the run's final field (TA2 from its last iterate whatever its status), `\Delta\tau = 0.05/\omega_{est}`, 4,000 steps |

A flow step that stalls with the limiter but converges under upwind is recorded as a numerical
stall, not CFD_UNSTEADY_SUSPECTED (kickoff). The map records, per grid, the highest flow step whose
pseudo-time iteration converges, each entry labelled "pseudo-time convergent at `\Delta\tau = X`",
with `firstStallStep` beside it (what a fixed-window detector would have said). The candidate VC-1
point is the highest step that converges at all three grids (G9 needs it at three levels); TA1
reports whether a perturbation of it grows or decays above the stated detection threshold, TA2 the
same for the next step up. The 100 and 200 W axis is `admission.json`, computed, not solved.

**E19.a3, seam (`serp cpm 4`, the SP2 field from M2c, 100 W, die 30,20,20,20 mm):**

| Run | `k_s` | `\alpha_f` | Total cells | Solid unknowns | Fluid | Above 600k | T1 | Td |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| S1 | 390 | 1.0 | 3,072,000 | 2,484,224 | 587,776 | yes | 6-200 min | 1-50 min |
| S2 | 390 | 0.5 | | | | yes | 10-300 min | 1.5-75 min |
| S3 | 15 | 1.0 | | | | yes | 6-200 min | 1-50 min |
| S4 | 15 | 0.5 | | | | yes | 10-300 min | 1.5-75 min |
| S5-S8 (recommended, open choice 7) | the same four at `serp cpm 2` with the M2a field | | 384,000 | 310,528 | 73,472 | no | 0.5-30 min | 0.2-12 min |
| S5L (open choice 6) | as S5 with `--dc-lagged` | | 384,000 | 310,528 | 73,472 | no | 0.5-24 min | 0.2-10 min |
| S9-S10 (recommended) | par cpm 2, TW-R01 field (F7 with `--save-field`), 100 W, `k_s` 390 and 15, `\alpha_f = 1`, Robin order per channel (2.2 step 6) | | 384,000 | 312,320 | 71,680 | no | 0.5-10 min | 0.2-4 min |

If M2c does not converge, a3 uses its upwind re-run's field when that converges (recorded as
a deviation) and otherwise stops and reports; it never runs on an unconverged field.

Per outer iteration at 1/4 mm (estimate): a warm solid PCG of about 300 to 1,500 iterations at
2.48 million unknowns (1.9 to 9.3 s at T1) plus 2,000 to 8,000 energy BiCGStab iterations summed
over the deferred-correction sweeps (11 to 42 s); 25 to 200 outer iterations to `10^{-7}` K for
`\lambda` between 0.5 and 0.95. The energy counts are erratic in the scratch (9,460 at 3 g/s against
1,418 at 2 g/s at 1/2 mm), so the upper end may be exceeded.

**SIMPLEC (section 4):**

| Run | Case | Flow | Variants | Above 600k | T1 |
| --- | --- | --- | --- | --- | --- |
| P1 | bore 2 | B20 | projection and SIMPLEC (`\alpha_u` 0.8) | no | under 1 min each |
| P2 | bore 2 | B732 | projection; SIMPLEC at `\alpha_u` 0.7, 0.8, 0.9 | no | 0.5-3 min each |
| P3 (optional) | bore 4 | B732 | projection and SIMPLEC 0.8 | yes (921,600 total; repeat set) | 1.5-6 and 2-15 min |

**Checks above 600,000 cells:** `check --which v4,v7` at `bore cpm 4` (921,600 total cells), 1 to
3 min; in the repeat set as label V47c4 (the check's printed PASS/FAIL lines and its JSON output
are the compared files).

**Windows timing subset (owner's machine, when available):** F1, F3, F4, F6, the envelope run of
the published step (E2, E3 or E4; D-E19-16 asks for it "also recorded on the owner's Windows
machine"), S5, BP1-BP3, P2, each once at one thread (`CRYO_HOST_THREADS=1`) and once at the default
width, timed with the PowerShell form of 6.6; compared outputs checked against the Linux outputs and
the result reported, not gated (D-E19-18). `admission.json` is not compared.

### 6.6 Timing and memory evidence

Run directory layout (no file under `docs/` or the worktree):

```
/home/jiachengliu/e19-scratch/alpha/runs/<series>/commands.log        every command line as executed
/home/jiachengliu/e19-scratch/alpha/runs/<series>/<label>/t1-01 ... t1-10/   one-thread runs
/home/jiachengliu/e19-scratch/alpha/runs/<series>/<label>/td-01 ... td-10/   default-width runs
    each: result.json, history.tsv or outer.tsv, field.bin (if any), admission.json, run-info.json,
          build-id.txt, load.txt, time.txt, rss.txt (Windows), stdout.txt, stderr.txt
/home/jiachengliu/e19-scratch/alpha/runs/<series>/<label>/repeat-sha256.txt  sha256sum of every compared
          file of every run plus the verdict line (written with tee)
/home/jiachengliu/e19-scratch/alpha/runs/README.md                     the table index (summarize.py)
```

A run that is not repeated uses `t1-01` or `td-01` only. Linux, one run (the program writes into
`$RUN/out`, since `--out` must not exist; the script moves the files up afterwards):

```bash
# one-thread run: solver pools AND host passes at width 1
uptime > "$RUN/load.txt"; ps -eo pid,pcpu,rss,comm --sort=-pcpu | head -n 8 >> "$RUN/load.txt"
env -u CRYO_SOLVER_THREADS CRYO_HOST_THREADS=1 /usr/bin/time -v -o "$RUN/time.txt" \
  "$EXE" flow --case serp --cpm 2 --mdot-total-kg-s 0.003 --scheme vanleer \
  --dtau-rule "$RULE" --dtau-c "$C" --threads 1 --out "$RUN/out" > "$RUN/stdout.txt" 2> "$RUN/stderr.txt"
# default-width run: both left to the defaults
env -u CRYO_SOLVER_THREADS -u CRYO_HOST_THREADS /usr/bin/time -v -o "$RUN/time.txt" \
  "$EXE" flow ... --threads 0 --out "$RUN/out" > "$RUN/stdout.txt" 2> "$RUN/stderr.txt"
```

`run-info.json` records both environment values as the process saw them. A timing run with a load
average above 2 in `load.txt` is repeated later and the loaded one is kept as non-timing evidence.
Setting `CRYO_HOST_THREADS=1` on the one-thread runs also makes the 20-run byte comparison vary the
host-pass width (the library's `BlockedFor` output is width-independent by design,
`parallel.hpp:55-62`), which strengthens it.

Windows, one run:

```powershell
$env:CRYO_HOST_THREADS = "1"      # one-thread runs only; Remove-Item Env:CRYO_HOST_THREADS for --threads 0
$t = Measure-Command { & $exe flow --case serp --cpm 2 --mdot-total-kg-s 0.003 --scheme vanleer `
       --dtau-rule $rule --dtau-c $c --threads 1 --out "$run\out" --rss-file "$run\rss.txt" }
"$($t.TotalSeconds)" | Out-File -Encoding ascii "$run\wall.txt"
```

### 6.7 The repeat protocol and its cost

Rule (binding): every run above 600,000 cells runs ten times at `--threads 1` and ten times at
`--threads 0`, and every compared file of all twenty runs must be byte-identical (outputs are
width-independent by design, so the twenty are compared with each other, not only within a width).
A difference stops α.

**Choice (the reading of "cells"):** total grid cells, the cells the run cuts its masks from. Under
that reading the repeat set is every run at 1/3 or 1/4 mm and every `bore cpm 4` run, checks and
calibration included (the plan does not exempt any on its own authority; open choice 2 asks the
lead whether to): F2, F3, F5, F6, M2b, M2c, M4b, M4c, M5b, M5c, S1 to S4, BP2, BP3, BB2, BB3, C17,
C18, P3 (both variants), V47c4 (V4 and V7 at `bore cpm 4`), and every U* or T* re-run at those
grids. 23 labels before re-runs. Under the fluid-unknown reading no flow run exceeds 600,000 (the
largest is 587,776) and only S1 to S4 qualify (their solid has 2.48 million unknowns).

Scripts: `scripts/repeat.sh N1 ND LABEL... ` (each label's arguments come from `run_matrix.sh`)
first re-configures and builds (1.2), refuses a dirty tree, then:

1. runs, for every label, the first one-thread and the first default-width run alone, one after
   the other (the timing runs, 6.6);
2. packs the remaining `N1 - 1` one-thread runs of all labels into one queue of `-j` concurrent
   processes (default 8, each with `CRYO_HOST_THREADS=1`), so no label waits for a half-empty batch;
3. runs the remaining `ND - 1` default-width runs one at a time;
4. writes `repeat-sha256.txt` per label (the `sha256sum` lines of every compared file of every run,
   then `IDENTICAL` or `DIFF: <file> <run>`), and exits 1 on any difference.

Concurrent runs are byte evidence only, never timing evidence. `repeat.ps1` does the same on Windows
without concurrency. Truncated repeats (R2, R3 below) pass `--max-steps 100 --save-field` and compare
`result.json`, `history.tsv` and the step-100 `field.bin`.

Cost (arithmetic in `scratch/cost-v2.txt`; ranges from the low and high ends of the run estimates,
"central" the geometric mean; each one-thread repeat in the packed queue slowed 1.75 times):

| Coverage | Serial | Packed one-thread queue |
| --- | --- | --- |
| One pass of the repeat set (T1 + Td) | 7-85 h, central 24 h | |
| R1, literal: 10 + 10 on all 23 labels | 69-851 h, central 243 h (about 10 days; up to 5 weeks) | 27-379 h, central 102 h (about 4 days; up to 16 days) |
| R2 (recommended), below | 42-302 h, central 113 h | 18-168 h, central 55 h |
| R3, minimal, below | 20-210 h, central 65 h | 11-133 h, central 39 h |

Each 1/4 mm serpentine flow that runs to the 3,000-step cap (17.5 to 37.5 h at T1) adds 77 to 205 h
to R1 packed (200 to 470 h serial); under R2 and R3 it adds only its full one-thread and
default-width pair, 20 to 47 h. Without any repeat, one pass of the whole matrix at the default
width is 1.4 to 23 h, and the one-thread timing runs (F1-F6, BP, BB, S1-S4) 2 to 29 h.

- R1, literal: as stated. The literal protocol is a matter of weeks at the high end.
- R2, risk-focused (recommended): 10 + 10 full on S1 and S3 (the 2.48-million-unknown conduction,
  the case most like the recorded 1.84-million-cell variation) and F3; for the four 1/4 mm
  serpentine flows (M2c, F6 = M3c, M4c, M5c): 10 + 10 truncated at 100 pseudo-steps plus the full
  one-thread and default-width pair compared byte for byte (a deviation the lead accepts or
  refuses: the first 100 steps exercise every kernel, but a variation that appears only late would
  be missed); 3 + 3 full on every other label. Any difference anywhere promotes that label to the
  full 10 + 10 and stops α.
- R3, minimal: 10 + 10 full on S1; truncated 10 + 10 plus the full pair on F6; 2 + 2 on the rest.

## 7. Build order

Each step ends with its check and a commit on `agent/e19/e19.a1-prototype`. A failure stays local
to its step. File names refer to `native/spikes/e19_alpha/`. From B1 on, every step's check also
includes `cmake --build build/e19-alpha-mingw --target e19_alpha` with no warning (1.3).

| Step | Builds | Check (command and pass condition) |
| --- | --- | --- |
| B0 | Worktree, branch, the option block, `CMakeLists.txt`, `main.cpp` printing usage and `--version`, `README.md` | Configure with the option OFF: `ninja -C build/e19-alpha -t targets all` lists no `e19_alpha`; ON: builds with `-Werror`; mingw cross compile builds; `git diff --stat` touches only `native/CMakeLists.txt` and `native/spikes/` |
| B1 | `common.hpp/.cpp`: `Pool`, `resolveWidth`, `dotFixed`, `sumFixed`, `maxAbs`, `forEach`, `fmt`, `JsonWriter`, `TsvWriter`, `--rss-file` (the one `#ifdef _WIN32` block, `WIN32_LEAN_AND_MEAN` and `NOMINMAX` before `windows.h`) | `check --which v1`; mingw cross build with the Windows block compiled |
| B2 | `geometry.hpp/.cpp`: `CaseSpec`, `Geometry`, `buildCase`, port faces (2.3), Robin order and `wallFace` (2.2 steps 6 and 8); `e19_alpha geometry` mode prints the counts as JSON | The nine rows of the 2.2 table, exact, for every case and cpm; port faces as in 2.3 item 5; every `wallFace` entry set at most once and the number of set entries equal to the wetted count; on `serp` the Robin order equals the `collectBoundaryFaces` order, on `par` it is grouped by channel |
| B3 | `mac.hpp/.cpp`: `FaceSpace`, `Mac`, `buildMac`, `cellFace` | Interior face counts equal the 2.2 table; every Interior face has two fluid sides; every fluid cell's six entries are a face, a wall (`wallFace` set) or a port, consistent with `fid`; round trip face -> cells -> face |
| B4 | `bicgstab.hpp/.cpp`: `Op7`, `applyOp7`, `bicgstab` | `check --which v2`: (a), (b), (b'), (c), (d) |
| B5 | `poisson.hpp/.cpp`: `PoissonWrapper` | `check --which v3,v4` |
| B6 | `convection.hpp` (the limiter kernel), `energy.hpp/.cpp` (operator of 3.1, assembled for given fluxes and walls, wall sums as gathers) | `check --which v5` (van Leer band 1.8 to 2.2) |
| B7 | `momentum.hpp/.cpp`: assembly (2.5), steady residual; `projectStartField` (step 0) | `check --which v12` (momentum MMS, upwind and van Leer orders); `mMatrixViolations.interior = 0` on `serp cpm 2` on the step-0 field; zero field with zero pressure and zero inflow gives a zero residual |
| B8 | `projection.hpp/.cpp`: the pseudo-step loop (2.6), stall flag, plateau stop and classification (2.10), history writer, probes, mass checks | `check --which v6,v7` (V6 cases a to e; V7 is the G1 two stages on `bore`); V8 on V7's runs |
| B9 | `fieldio.hpp/.cpp`: `field.bin` version 2 | `check --which v9`; a header written field by field (no struct) |
| B10 | `flow` mode on the generated plates | F1-like run (`par cpm 2`, TW-R02) and `serp cpm 2` at SP3 end with a status; V8; V11 for the flow half; `momFloorMargin` recorded in `README.md` |
| B11 | `bench-poisson`, `bench-bicgstab` modes | BP1 and BB1 at K = 0 and 20 run; outputs byte-identical at `--threads 1` (with `CRYO_HOST_THREADS=1`) and 8; the ns per cell-iteration recorded for B12's weights |
| B12 | Calibration C1-C18 (6.5) | The frozen rule and constant recorded in `README.md` with the weighted-work table; the lead is told before a2 starts |
| B13 | `seam.hpp/.cpp`: the loop of 3.2 with the floor rule, `outer.tsv`, solid problem, die, Robin order | S5 (`serp cpm 2`, Cu, `\alpha_f = 1`) runs; V10 on every row; V11 for the seam half; `evalsProduction = kProduction + 1` in `result.json`; S9 builds its Robin list grouped by channel |
| B14 | `coupled` mode (3.5) and the time-accurate probe (2.10) | An E3-like `coupled` run on `serp cpm 2` ends with a status; its flow block equals the `result.json` of the same `flow` run byte for byte; a 400-step time-accurate probe on `bore cpm 2` at `Re = 20` (stable) reports a negative growth rate |
| B15 | `simplec.hpp/.cpp`: SIMPLEC with the hand-built `AssembledSystem`, from the step-0 field, with the absolute target | P1 agreement within the 4 tolerances; P2 runs |
| B16 | `scripts/run_matrix.sh`, `scripts/repeat.sh`, `scripts/repeat.ps1`, `scripts/summarize.py` (reads the JSON files, prints the a2/a3/a4 tables as markdown with LaTeX in code spans) | Dry run `repeat.sh 3 2 F1 F7` with `-j 2`: the layout of 6.6, `repeat-sha256.txt` per label ending `IDENTICAL`, `run-info.json` of every `t1-*` showing `CRYO_HOST_THREADS=1`; a deliberately edited copy of one output prints `DIFF` and exits 1; a dirty tree and an `E19A_GIT_SHA` that differs from `HEAD` each make the script refuse |
| B17 | `check --which smoke` registered as `e19alpha::smoke` | `ctest -L e19spike` passes in under a minute; no smoke case above 600,000 total cells |

Then the campaigns, in this order (cheapest and most decisive first): a2 at 1/2 mm (F1, F4, F7, F8,
P1, P2, BP1, BB1), a4 at 1/2 mm (M2a, M4a, M5a, re-runs for stalls), the envelope runs E2-E4,
seam at 1/2 mm (S5-S10), a2 and a4 at 1/3 mm, a2 and a4 at 1/4 mm (with M2c saving its field), a3
at 1/4 mm (S1-S4), the time-accurate probes TA1-TA2 once the candidate step is known, the repeat
protocol at the coverage the lead rules, the Windows subset. After each campaign the builder writes
its table (by `summarize.py`) into `/home/jiachengliu/e19-scratch/alpha/runs/README.md` with the
commands (from `commands.log`), and reports to the lead; E19.a5 drafts the status-table rows from it.

## 8. What is not in the spike (later milestones own it)

- Any code under `native/libs`; the directory `libs/plate/src/channels/singlePhase/cfd/` (D-E19-8).
- The contract: `ChannelCfdSpec`, `PlateFlowField`, `E19_SP_CFD_ENGINE_VERSION`, JSON, persistence,
  the user mutator, document state (β).
- Admission and refusal codes, registered warnings, messages naming the admissible flow, the
  fluid-cell admission cap (β; α only supplies numbers for D-E19-3, D-E19-16 and D-E19-19).
- The port-face refusal machinery beyond the asserts of 2.3 and the sphere-snap and open-mouth cases.
- The shared reduction header refactor, the public `cryo/nonsymmetric.hpp`, the axial line-Jacobi
  option, the operator-type assert as an API, per-component bounding-box numbering, G10 at 16, 32
  and 64 threads, translation-identical and mirror checks, cancellation polling (γ, δ).
- The developed-inlet profile option (verification only in D-E19-9; V7 uses a long bore at
  `Re = 20` instead), G3, the full G8 Stokes MMS (δ).
- The 1-D projection onto `ChannelResult` bins, `cfdHeatClosed`, the strict ledger, `dP` with the
  modelled port terms, `totalDP`, the boiling ceiling (θ).
- The second `LiquidPropTable` and temperature-dependent `k`, `c_p`, `h` (η); the viscosity and
  buoyancy diagnostics (η).
- The monolithic oracle and G7 (θ); the production placement of the seam inside `evalG` and the
  bootstrap (θ); TEC, transient, solve-for, FlowFieldCache (ι).
- Result member, canonical dump, self-golden, VTK, export stamp, UI, section view (ε, ζ).
- The VC-1 example file, the grid study with GCI, the twin CSVs, documents (κ).
- GPU anything; Adaptive; loops.

## 9. Kickoff conflicts and gaps the builder must not work around

1. The kickoff says 1/4 mm needs both the total and the solid cap override (and 1/3 mm the solid
   override). With the default caps raised to 10,000,000 and 5,000,000 neither is needed; the spike
   passes explicit caps (2.2 step 2), so it builds on either base.
2. The kickoff fixes "a global `\Delta\tau` from a fixed CFL rule" but no number. The duct analysis in
   2.10 says the best step is set by `\frac{\rho D_h^2}{\mu}`-type times, not by `\Delta x`, so a fixed
   CFL number costs more steps at 1/4 mm. B12 measures both rules; the lead rules (open choice 5).
3. The kickoff's "static-pressure reference at the outflow" is not fixed by the steady equations of
   an incremental projection with zero-gradient outflow velocity: the pressure level per bore stays
   whatever the pseudo-time history left. The spike shifts at output (2.6). δ must define the
   reference (for example a momentum row on outflow faces with a ghost pressure of 0).
4. "Every prototype run above 600,000 cells" does not say grid cells or unknowns (6.7), nor whether
   checks and calibration runs count. The plan counts total grid cells and exempts nothing (open
   choice 2).
5. "Momentum residual reduced by `10^{-8}`" does not say relative to what. The residual of the raw
   start field depends on the grid and differs by orders of magnitude from that of the first
   predictor, and SIMPLEC has no transient term. The spike measures from the steady residual of the
   projected start field (step 0, 2.10), applies the same absolute target to SIMPLEC, and records
   the steps to `10^{-6}`, `10^{-8}` and `10^{-10}` of `\dot m_{tot}U_b`.
6. a3 names 2 g/s and 0.25 mm but not the geometry or the load; the spike uses the VC-1 serpentine
   with the 100 W, 20 x 20 mm die of the value case. G7 also names TW-R, which a3 does not; S9-S10
   add it at 1/2 mm.
7. The kickoff's energy uses `h(T)`, `c_p(T)` and `k(T)` from a second table; the spike uses
   constants (2.1).
8. The kickoff does not say whether the energy deferred correction converges inside an evaluation or
   lags in the outer loop; the spike converges it inside (3.3), which isolates the seam.
9. The D-E19-9 alignment test has a threshold but no defined measure (2.3).
10. The kickoff's power axis of a4 needs `\mu(T)`; it names only "an external fit". The Vogel fit
    of 2.1 reproduces its numbers.
11. a2's "against the derived 2,006" is a cold count from an unspecified right-hand side. The
    spike's step-0 Poisson is cold and its right-hand side is the inflow divergence alone, which is
    the scratch's unit-inlet-source problem (1,943 at 1/2 mm); the spike reports it (`coldStep0`)
    and the step-1 cold probe.
12. The kickoff's detector ("a stall or oscillation over a fixed monitor window gives
    CFD_UNSTEADY_SUSPECTED") would label a steady flow that converges slowly (for example at 0.99
    per step) as unsteady and cut it off. α does not stop on the window flag: it records
    `firstStallStep`, continues to the cap unless the residual plateaus, and classifies after the
    run (2.10). Both labels are reported, so δ can choose the production detector from evidence
    (open choice 17).
13. D-E19-14 and E19.a4 publish "the highest one that solves steady". The implicit pseudo-time
    iteration at large `\Delta\tau` converges onto an unstable steady branch when the instability is weak
    (backward Euler damps a mode unless `\sigma \geq \frac{\omega^2\Delta\tau}{2}`), so pseudo-time
    convergence does not show that the flow is steady. α labels the map "pseudo-time convergent" and
    adds two time-accurate probes whose detection threshold is stated (open choice 16).
14. D-E19-16 says "If α measures a run over the envelope, the Poisson contingency is pulled into
    the epic". The envelope is a Coupled run (flow plus seam, 3.5), and the estimate says the
    momentum BiCGStab, not the Poisson, would be the larger share of a miss at 1/2 mm. Pulling in the
    Poisson contingency would then not bring the run inside the envelope. α records the phase
    shares; the owner rules (open choice 15).
15. The kickoff's energy tolerance is `10^{-10}` relative per evaluation; the a3 runs use `10^{-12}` to
    resolve `fNorm` to `10^{-7}` K, and the envelope runs use `10^{-10}` (a named deviation, 3.3).
16. E19.a3's "a count above 30" does not say whether the bootstrap counts. Production counts it
    (`couple.cpp:550-552`, `:571`); α reports `evalsProduction = kProduction + 1` and triggers on
    `evalsProduction > 30` (3.4).
17. The repeat protocol as written (10 + 10 on every run above 600,000 cells) costs about 10 days of
    machine time serially at the central estimate and up to about five weeks at the high end, plus
    77 to 205 hours for every 1/4 mm flow that runs to the cap (6.7). It can be followed, but the
    recommended R2 replaces the full repeats of the long 1/4 mm flows with truncated ones, which is a
    deviation the lead must accept (open choice 3).

## 10. Risks

- **BiCGStab with Jacobi on convection-dominated momentum.** The surrogate needs about 1,000 (1/2 mm)
  to 2,200 (1/4 mm) iterations per solve for `\Delta\tau` of 1 s and above; three solves per pseudo-step
  are the larger share of the cost at every grid (6.5), and the envelope run at 1/2 mm is estimated at
  1 to 10 min at the default width against 120 s. Mitigation inside α: the `\Delta\tau` calibration; the
  measured counts are evidence for γ's line-Jacobi option and for the owner's envelope ruling.
- **The unexplained run-to-run variation** recorded at 1.84 million cells (PLAN-v2.md:927-935) lives
  in `cg_cpu` or the plate finalization; S1-S4 run the same PCG at 2.48 million unknowns hundreds of
  times. A difference stops α by rule; the plan has no fix for it. Truncated repeats (R2, R3) would
  miss a variation that appears only after step 100 of a 1/4 mm flow.
- **Machine time.** The repeat protocol takes days to weeks (6.7); a 1/4 mm serpentine flow that runs
  to the 3,000-step cap takes 17.5 to 37.5 h at one thread. Because the stall flag no longer stops a
  run, slow runs are more likely to reach the cap. The machine is shared with other agents (timings
  must be taken on a quiet machine; `load.txt` is kept per run).
- **Pseudo-time convergence mistaken for steadiness**, and the reverse. A limiter stall that is not
  an upwind stall is numerical by rule; a stall under both could still be a `\Delta\tau` artefact (open
  choice 9). The time-accurate probe detects only instabilities growing faster than about
  `0.025\,\omega`, and `\omega` itself is a Strouhal-type estimate.
- **Seam floor.** The solid PCG's relative residual bounds how small `fNorm` can get (about
  `10^{-7}` K at `10^{-12}`); `\lambda` is measured above it, the "floor" label needs `fNorm < 10^{-5}` K.
- **Energy BiCGStab counts are erratic** in the scratch (9,460 at 3 g/s against 1,418 at 2 g/s at
  1/2 mm, with no restart logic in the scratch solver); the a3 and envelope times may exceed the
  upper estimates.
- **Outlet backflow.** Zero-gradient outflow with reversed flux at outflow faces can destabilise the
  projection; V8 counts such faces and the rows they make non-dominant.
- **GCC 16 warnings** on Windows that GCC 13 does not raise; the mingw cross check at every step
  uses GCC 13 too, so it catches the `_WIN32` paths but not GCC 16's new warnings.
- **Memory** is not a risk at these sizes: about 0.6 to 0.7 GB for S1-S4, under 8 GB for eight
  concurrent one-thread repeats (repository-fit check).

## 11. Not verified by this plan

- Nothing was built or run in the E19 worktree; the spike code does not exist.
- The face and cell counts of 2.2 come from an analytic mask in scratch `faces.cpp`, not from
  `voxelize`; B2 checks them.
- Pseudo-step counts, warm PCG counts, the momentum BiCGStab counts on the real operator, every
  time and RSS figure in 6.5 and 6.7, the multi-thread speed-ups, the 1.75 slowdown of packed
  one-thread repeats and the seam contraction factors are estimates or assumptions. The scratch
  estimator was re-run on 2026-12-11 (single thread, analytic masks; `scratch/cost-v2.txt`).
- The Hopf argument and the detection threshold of the time-accurate probe come from a linear
  backward-Euler model; the shedding frequency is an external Strouhal-type estimate.
- The `coupled` mode reproduces production's acceptance, cap, tolerances and polish solve, not its
  1-D split, property table or projection onto bins; its time is therefore the spike's, not the
  final product's.
- The Vogel fit is inferred to be the kickoff's external fit because it reproduces its numbers.
- `cmake --preset ... -B ...` was checked with CMake 3.28 here, not with the Windows CMake.
  The PowerShell timing form, `CRYO_HOST_THREADS` under PowerShell and `--rss-file` on Windows are
  untested.
- The default-cap commit the spike branches from was not yet final when this plan was written (the
  E19 worktree's head was 806afb31 when the repository-fit check read it).
- The claim that SIMPLEC and the projection converge to the same discrete solution rests on the
  algebra of 2.6 and 4; P1 checks it.

## 12. Revision log (findings of the two checks)

Numerics check:

| Finding | Severity | Where it changed |
| --- | --- | --- |
| F4 is not the envelope; VC-1 is Coupled | blocking | 3.5 (`coupled` mode), 6.5 (E2-E4, rule), 6.1, 7 (B14), 9 item 14, open choices 14, 15, 18 |
| Start field not divergence-free; M-matrix claim wrong | should-fix | 2.5 (margin), 2.10 (step 0), V8 (by cause), B7 |
| `r_{mom}(1)` ambiguous, grid-dependent, biased against SIMPLEC | should-fix | 2.10 (`r_{mom}(0)`, `stepsToNorm`, floor margin), 4, 6.2, B10, 9 item 5 |
| Stall rule stops slow-but-steady flows; "oscillating" fires on drift | should-fix | 2.10 (flag, plateau stop, classification), V6, 6.5, 9 item 12, open choice 17 |
| Pseudo-time convergence is not steadiness (Hopf) | should-fix | 2.10 (time-accurate probe), 6.5 (TA1, TA2), 9 item 13, open choice 16. Applied with corrections: the check proposed `\Delta\tau \leq 0.2/\omega` and about 1,000 steps for "about 5 flow-through times"; at 2 g/s one flow-through of the 588 mm path is about 4.7 s, so 1,000 steps of 5 ms are about one flow-through, not five, and at `0.2/\omega` the integrator itself damps any mode growing more slowly than `0.1\,\omega` (about 4 s⁻¹). The plan uses `0.05/\omega` and 4,000 steps (threshold `0.025\,\omega`) |
| kProduction off by one | should-fix | 3.4 (`evalsProduction`, trigger), 9 item 16, open choice 15 |
| Floor stop unconditional | should-fix | 3.2 step 6, 3.4 (safeguard rows), V10 |
| No check of momentum convection | should-fix | V12, B7 |
| Run-time estimates low | should-fix | 6.5 (all time columns, basis), 6.7, `scratch/cost-v2.txt`, open choice 3 |
| Contingency rule mis-scaled at 1/4 mm | should-fix | 6.5 (contingency evidence), open choice 15 |
| V2(b) zero diagonal | minor | V2 (b) |
| BiCGStab continues after a true-residual miss | minor | 2.8 (`Stagnated`, `residualRestarts`), V2 (b') |
| V5 band, energy tolerance, V10 at kProduction, B11 weights | minor | V5, 3.3, V10, 6.5 calibration rule, B11/B12 order |

Repository-fit check:

| Finding | Severity | Where it changed |
| --- | --- | --- |
| `--threads 1` is not one-threaded (host passes) | should-fix | section 0, 6.6, V11, B11, B16 |
| Repeat cost computed wrongly | should-fix | 6.7 (recomputed with the new run estimates and a packed queue), open choice 3 |
| Repeat set omits C17, C18, P3, T*, V4/V7 at cpm 4 | should-fix | 6.5, 6.7, section 5 (smoke uses V4-lite), open choice 2 |
| kProduction off by one | should-fix | as in the numerics table |
| Stale `E19A_GIT_SHA` | should-fix | section 0, 1.2, 6.2 (`build-id.txt`), 6.7, B16 |
| Evidence not persisted | should-fix | 6.6 (layout), 6.7 (`repeat-sha256.txt`, `commands.log`) |
| Per-cell wall sums not deterministic by construction | should-fix | section 0 (gather rule), 2.2 step 8, 2.4, 2.12 |
| Windows side compile-checked only at B0 | should-fix | section 0, 1.3, 7 |
| `admission[]` uses libm `pow` in a compared file | minor | 6.2 (`admission.json`) |
| `field.bin` padding; paths in compared files | minor | 6.2, section 0 |
| Robin order on the parallel plate | minor | 2.2 step 6, 6.5 (S9, S10), B2, B13 |

No finding was rejected.
