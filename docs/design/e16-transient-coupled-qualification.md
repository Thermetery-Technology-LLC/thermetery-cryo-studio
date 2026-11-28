# E16 fixed-mesh transient and cycle-coupled qualification

Date: 2026-11-01. Scope: the native ζ fixed-mesh transient and the prescribed-level
cycle-coupled ε seam. This document states the admitted combinations and the exact tests;
it does not close the kickoff [F] gates, promote defaults, or physically validate coolant laws.
The main ledger remains [e16-adaptive-cartesian-status.md](e16-adaptive-cartesian-status.md).

## Admitted matrix

| Operation | Implemented/admitted | Explicit refusal or qualification limit |
| --- | --- | --- |
| Generic conduction transient | One immutable adaptive mesh; scalar/per-cell conductivity; positive finite actual cell capacities; complete explicit initial temperatures or a real steady seed; backward-Euler endpoint cell/boundary data | Mass/time/history belongs to orchestration; an incomplete or prefilled mass trio refuses. No plate-mode capability follows from this primitive. |
| Actual plate transient | One fixed prepared adaptive mesh; rectangle source programs; uniform-h cooling, frozen prescribed-level flooded pool, frozen nucleate bath, or frozen open IPA natural-convection bath | Channels, source bodies, IHS, TEC, dynamic pool posture, experimental gamma posture and dynamic mesh changes refuse. Flooded charge inverse/jet refuse. Natural bath retains the rectangular horizontal-floor geometry restriction. |
| Frozen pool/bath | Solve the physical seed closure, then retain its reservoir reference, wet fractions and Robin coefficients for the march | Coefficients are not re-equilibrated as wall temperatures change. Actual cell storage and instantaneous independently measured boundary fluxes are still marched. `TRANSIENT_CHF_APPROX` discloses frozen CHF evidence. This is not dynamic inventory, boil-off or moving-level physics. |
| Physical replay | Completed-frame index on the original owned preparation, schedule and source programs; exact backward-Euler re-solve from an earlier completed keyframe; frame zero re-solves the actual steady seed | No interpolated visualization is returned as a solved field. No fabricated uniform grid or temperature vector. Cancelled/incomplete replay returns a typed refusal with no partial field. |
| Cycle-coupled Adaptive | Prescribed-level flooded solids; one authored geometry-owned mesh across the whole pressure/power search; operating-point rebinding changes source powers and coolant closure without changing ownership/material/contact/source footprints | Source bodies, IHS, TEC, channels, bath, charge inverse and jet refuse on this seam. The focused real-property test qualifies a single-loop R134a case, not every cycle/fluid composition. |
| Loop stations | Separate physical station cache uses structural rebind checks and immutable prepared meshes | Qualification of SP/TP stations, curved geometry and branch/secondary-loop compositions belongs to ε's station/channel evidence. The generic transient primitive does not enable channel transients. |

All unsupported selections refuse rather than executing Uniform on the user's behalf. Legacy
absent-mode E9 remains on its original uniform path. Mesh-fixed coupled results explicitly report
`NotChecked` and `E16_ADAPTIVE_FIXED_MESH`; a converged cycle search does not earn a mesh-resolution
badge. Geometry uses the authored minimum and maximum sizes: fixed mesh does not mean forcing
all bulk cells to the finest size.

## State, conservation and replay contract

`DiffusionTransientInput` owns actual cell capacity in J/K and a positive finite dt schedule.
The conduction mass primitive adds backward-Euler storage to the same physical-cell operator.
It is active only with the complete capacity/dt/previous-temperature trio. The update is
`\frac{C_c}{\Delta t}(T_c^{n+1}-T_c^n)+\sum_f Q_{cf}^{n+1}=P_c^{n+1}`.

The generic ledger separately sums bulk-source energy, outward reconstructed boundary energy
and capacity-weighted temperature change. It records
`E_{\mathrm{defect}}=E_{\mathrm{source}}-E_{\mathrm{boundary}}-\Delta E_{\mathrm{stored}}`;
no component is assigned from the other two to force closure. Neumann power is inward boundary
power, so it appears with a negative sign in outward boundary energy. The actual plate ledger
reports the authored landed rectangle power as input and independently sums non-Neumann outward
cooling flux. Its relative-error denominator has a declared 1e-9 J floor.

Only complete solves enter the ledger/keyframes. Cancellation during an attempted step retains
the previous complete step; callback cancellation after a complete step retains that step. The
retained frame is a physical `PlateSimResult.adaptive`, with run content fingerprint, step index
and actual time. Runtime job sequence/revision identity is separate: content equality never
permits a late worker completion to overwrite a newer selection.

An immutable replay snapshot owns the schedule and all endpoint source values. Editing the live
design cannot alter an old run. The run fingerprint binds the accepted seed physical fingerprint,
engine version, schedule, labeled power profiles and relevant solver/retention settings. A
physical field fingerprint additionally describes the actual accepted boundary data at that
frame, not the seed powers. These hashes are provenance, not authority to rebind physical entities.

## Deterministic resource and cancellation behavior

- Retained keyframe temperatures have a deterministic count budget. The plate reserves seed,
  final and a possible distinct peak frame, and coarsens only retention cadence when needed;
  it does not coarsen the physical mesh or interpolate a solved frame.
- The schedule is compact: one frozen base boundary, one normalized physical patch footprint
  per source, one endpoint scalar per source/step, and dt-only step records. Overlapping source
  programs add their watts. The scaling is `O(N_f+N_tN_s)`, not `O(N_fN_t)`.
- Generic full boundary replacements remain available to low-level callers, but both those
  replacements and compact programs are counted before the owned replay snapshot is copied.
  The generic default schedule cap is 64 MiB. Actual plate orchestration estimates its own
  step/program payload before allocation and subtracts it from the authored retention budget.
  Program indices, exterior Neumann kind, finite nonnegative normalized shares and exact finite
  endpoint counts are validated. There is no program/full-boundary replacement mixing.
- Mesh/DOF/nonzero/iteration and step/cell-product limits are separate from retained-frame
  payload. Payload caps do not claim to cap total process peak RAM; mesh, assembly, current
  field, publication and snapshot copies coexist. η measures the complete process separately.
- Budget and allocation failures remain typed resource refusals. Cancellation is cooperative
  through adaptive geometry, pool iteration and HMM. Cycle searches check before/after each
  Newton solve and property-table build; the current atomic Newton/table operation can finish
  before cancellation is observed. Auxiliary stage-one property searches poll the same
  thread-safe scoped predicate and are joined before return.

## Numerical and behavioral evidence

| Test | Reference / acceptance in the test | What it establishes |
| --- | --- | --- |
| `cpu::adaptive_transient`, one cell | Closed-form backward-Euler lumped recurrence including the HMM half-cell and Robin resistances; comparison helper uses 2e-8 times the larger of one and the compared magnitudes | The mass/RHS/Robin signs and scalar endpoint update, independently of plate orchestration. |
| Same target, isolated dt study | Fixed spatial slab mesh, 1/2/4 steps at the same final time; exact semidiscrete sine-mode backward-Euler recurrence and exponential decay; successive error ratios below .7 | Temporal refinement is tested independently of spatial refinement. |
| Same target, isolated spatial study | 8/64/512 cells; fixed 40 steps of 0.25 ms; continuous solution `T(x,t)=\sin(\pi x)\exp(-\pi^2t)`; successive maximum-error ratios below .4 and finest maximum error below .0015 for unit initial amplitude | Spatial refinement approaches an independent continuous transient reference with fixed small timestep. It does not claim a universal certified error estimator. |
| Same target, heterogeneous capacities | Proportional cell power and capacity in an insulated domain give exact uniform warming | Actual J/K is used per cell and signed source/storage accounting is correct. It does not enable plate source-body transients. |
| Same target, Neumann heating | Prescribed inward watts equal independently integrated negative outward boundary energy and positive stored energy | Source/boundary/storage sign convention is not inferred from a forced balance. |
| Same target, compact programs | Expanded and compact endpoint schedules give byte-identical final temperature, flux, integrated energy and between-keyframe replay | Compact storage preserves the numerical/replay contract; overlapping programs add. Malformed program and exact-payload budget counterexamples also refuse. |
| `plate::adaptive_transient` | Actual plate source step, independent per-step relative energy error below 1e-5; integrated defect below 1e-5 J in the fixture; exact final replay and repeated-run field bytes | Actual plate dispatch, source-footprint endpoint schedule, immutable run/frame identity, complete-step cancellation, typed cancelled replay, and absent-mode uniform regression. |
| `plate::adaptive_pool` | Physical clipped wet patches, independently summed flux closure, exact piecewise sealed-cavity level, shared property/correlation sources; frozen flooded and natural-bath transient replay | Actual pool/bath seed and physical-field replay, without claiming dynamic inventory or validation of the empirical boiling/natural-convection correlations. |
| `coupled::adaptive` | Real CoolProp single-loop R134a forward and inverse runs; exactly one preparation over the whole run, unchanged mesh fingerprint, finite physical junction objective and actual CHF readout | Cycle/probe reuse of one mesh and structural operating-point rebinding. Pre-cancel touches no fake properties; cancel after one real pool solve exposes no candidate; a later independently scoped run succeeds. |
| `plate::adaptive_publication` | Hostile finite contact/conductivity/temperature values and malformed footprint/trace counterexamples | Derived nonfinite readouts refuse with `E16_FIELD_INVALID`; `ok=true` must not carry infinite physical observables. Focused final-tree publication test passed with the other four physics targets; see the later command below. |

The analytic references verify code and numerical behavior. No measured cold-plate dataset is
used here, so this is not physical validation of the complete model. The spatial/temporal fixtures
also do not certify every imported geometry, nonlinear coolant closure or coupled operating point.

## Executed checks and final integration boundary

On 2026-10-31/2026-11-01 local GCC/w64devkit at `C:/cryo-toolchain`:

- Rebuilt `plate_adaptive_pool_test`, `adaptive_transient_test`,
  `plate_adaptive_transient_test`, `coupled_adaptive_test`; four focused ctests passed in
  2.57 seconds after compact-schedule, hostile-property and scoped coupled-cancellation fixes.
- Subsequently rebuilt `adaptive_transient_test` and ran `cpu::adaptive_transient` with the
  added isolated spatial study; passed in 0.08 seconds.
- Later typed transient/replay failure mappings, publication guards and native default-preset
  worker execution are included in the coordinated final-tree rebuild; record those new results
  after execution rather than treating the earlier run as their evidence.

- On 2026-11-01, `ctest --test-dir native/build/dev-w64devkit -R '^(plate::adaptive_publication|plate::adaptive_pool|plate::adaptive_transient|cpu::adaptive_transient|coupled::adaptive)$' --output-on-failure` passed 5/5 in 1.42 seconds after publication guards and transient publication-failure propagation. The seed-refusal regression confirms a valid conduction field with an unrepresentable junction readout cannot become a successful transient result.

The seven proposed eligible preset defaults require their actual authored .25 mm/four-pass
worker solves, not only schema tests. The new `cryostudio::e16_defaults` harness exercises that
path and prints timing, leaves, levels, resolution reason and warnings. A retained unmet/budget
field must be reported honestly; the harness does not convert it into `TargetMet`. TEC and jet
remain explicit Uniform. Default adoption still requires the exact supported-matrix resource,
full regression, package and live θ evidence.

## Actual proposed-default worker run — first pass

The initial full proposed-default run used the real `SolverThread::submitPlateAuto` property
preparation and complete authored .25 mm / four-pass policy. It did not reduce the requested
mesh or replace a coolant mode. The worker selected the CPU engine. Web correctness gates
were running concurrently, so these durations are observations, not η performance budgets.

| Preset | First-run outcome | Leaves / levels | Observed seconds / caveats |
| --- | --- | --- | --- |
| LN2 pot | Complete physical field, resolution unmet | 9,420 / 4 | 2.936; overfilled, open-atmosphere, film-risk/CHF caveats retained. |
| Dry-ice/IPA pot | Refused on initial coarse floor representation | No field | .031; strict rectangular-floor admission failed before finer levels could run. Geometry-unresolved retry fix pending rerun. |
| Waterblock | Complete physical field, requested refinement budget exhausted | 55,940 / 4 | 60.725; outer channel closure nonconvergence warning retained. |
| Novec immersion | Refused property admission | No field | .029; embedded Novec intentionally has unavailable unused vapor cp equal to zero. Validator correction pending rerun; no invented CHF. |
| Water vacuum bath | Complete physical field, resolution unmet | 9,420 / 4 | 4.105; Cooper range, overfilled, subambient/pumped and low-reduced-pressure caveats retained. |
| Supercritical CO2 block | Complete physical field, requested refinement budget exhausted | 54,876 / 4 | 52.688; outer closure nonconvergence and SC_EXPERIMENTAL retained. |
| R404A pool | Complete physical field, requested refinement budget exhausted | 36,262 / 3 | 22.318; CHF margin warning retained. |

Command: `native/build/dev-w64devkit/apps/cryostudio/cryostudio_e16_defaults_test.exe`.
Exit code 1 correctly exposed the two failed defaults; none of the five retained complete
fields was labeled TargetMet. Log: `native/build/dev-w64devkit/e16-defaults-qualification.log`.
Binary SHA-256: `5812b2a989ca75058fc4f3814f6a961cc599d12866450ad1fd8418b9ba1e043e`.
Log SHA-256: `4c632defc94a08b585605e561838f55ecb270e969729dd7075d29c02b6851e03`.
The build's parent is `efc6802` plus the integration working tree; this is not a clean-commit
artifact claim. Record fixed reruns separately rather than overwriting the first failure evidence.

This result demonstrates why creation-schema tests alone cannot qualify a default. The slower
channel/coupled-pool observations need their own accepted workload/resource disposition;
three prescribed-cooling solid benchmarks do not establish these modes' usability budgets.

## Fresh-process resource trials and convergence follow-up

The channel default outer-iteration cap was increased from 12 to 30 within the existing allowed
cap, preserving explicit user values and all convergence tolerances. The subsequent actual .25 mm
worker run converged the waterblock in 24 outer iterations but took 114.657 seconds during the
remaining web run. The SC case still did not converge at 30 iterations (127.457 seconds). A
successful solid field and tiny solid/fluid transfer defect did not override that failed outer
convergence certificate.

Before the next trial, the engineering candidate was changed to an explicitly authored new-template
Balanced minimum of .5 mm, with the same 4 mm bulk maximum, .2 K target and cell/pass budgets.
This was a harness-only trial: no loaded design or runtime policy was silently changed. The
candidate responsiveness budget was 30 seconds / 1 GiB for the named channel workload; the
prescribed pool/bath candidate budget was 60 seconds / 1 GiB. These are scoped engineering budgets,
not universal application guarantees. Final default adoption requires a recorded policy decision
and final-tree regression; failed cases cannot become eligible merely by increasing a stopwatch
limit.

| Fresh process / actual policy | Convergence and resolution | Seconds | Peak working set bytes | Disposition |
| --- | --- | --- | --- | --- |
| Waterblock, .5 mm trial | Channel converged, 24 outer iterations; transfer defect 1.42e-15, steady energy defect 7.40e-12; 23,306 leaves / 3 levels; resolution unmet | 29.2228 | 184,401,920 | Single observation meets the candidate budget with little time margin; final repeat/margin review needed. |
| SC CO2, .5 mm trial | Channel not converged after 30; relative heat-duty change .000155; transfer defect 3.94e-12, steady energy defect 2.49e-12; 22,802 leaves / 3 levels; resolution unmet | 32.4379 | 180,158,464 | Fails outer-convergence and time criteria. Not qualified as an Adaptive default by this trial. |
| LN2, .25 mm | Complete field, 9,420 leaves / 4 levels, resolution unmet | 2.93507 | 93,777,920 | Meets scoped pool resource candidate; film/CHF applicability warnings remain. |
| Novec, .25 mm | Complete field, 4,352 leaves / 4 levels, oscillating temperature evidence/unmet | 1.78157 | 48,689,152 | Meets scoped pool resource candidate; Cooper extrapolation and ideal-condenser warnings remain; unavailable sigma does not invent CHF. |
| Water vacuum bath, .25 mm | Complete field, 9,420 leaves / 4 levels, resolution unmet | 4.17916 | 93,671,424 | Meets scoped pool resource candidate; low-pr/subambient/Cooper warnings remain. |
| R404A pool, .25 mm | Complete field, 36,262 leaves / 3 levels, refinement-request budget exhausted | 22.0647 | 258,555,904 | Meets scoped pool resource candidate; CHF margin warning and unmet refinement remain. |

Each row is one fresh process (`processCases=1`), with PSAPI process peak working set read
fail-closed. The harness additionally requires `channels.converged` for nominal channel defaults
and independently sums published coolant-patch heat against the fluid duty with a .1% criterion;
steady total energy has the same .1% criterion. It prints full warnings and resolution reason.
These observations followed completion of the web correctness run and were sequential; they are
not the three-repeat E0 solid benchmark series.

Frozen harness SHA-256 for these trials:
`43cbb9222d1b5e7b826bb16de42e4aef4b034dc06baccc3e892125d213391a32`.
Logs are under `native/build/dev-w64devkit/`: `e16-default-waterblock-balanced-trial.log`,
`e16-default-sco2-balanced-trial.log`, and `e16-default-{ln2,novec,watervac,r404a}-fresh.log`.
This binary predates only the corrected channel warning text/type mapping; the old warning's
misleading W suffix on the dimensionless relative residual is not a physical unit claim here.
The production creation API remained unchanged while these trials ran.

## Seal-collar counterexample and superseded bath observations

Subsequent independent geometry inspection found the dry-ice mouth was still coarse after the
flat-axis-boundary optimization: its cell center lay below the fractional logical seal. The real
cavity leaked to the exterior graph; only a .736 mL rim component (14–16 mm height) was retained,
rather than the authored 23.04 mL cavity above the 6 mm floor. Requesting a smaller minimum did
not repair an unrefined logical seal. The natural-floor guard refused correctly. A nucleate
closure can numerically complete on an incorrect mask, so earlier bath completion/resource
rows are historical observations and cannot certify the physical template until rerun.

A bounded seal-collar refinement clipped to the original CAD bounds restored the full cavity in
the independent reproducer without changing the strict natural-floor criterion. Root is integrating
that request; `plate::adaptive_pool` now includes the actual shipped dry-ice geometry/seal, exact
23.04 mL free volume and the 12.5104167 mm liquid level for 15 mL. Rebuild/run and actual bath
worker/default resource reruns are required before disposition. The seal's padding to 42 mm must
not trigger refinement of irrelevant exterior padding above the 16 mm pot.

## Recorded creation-policy decision before final repeats

Recorded, accepted engineering policy (2026-11-01, before the final fresh repeats): generic
eligible native creation still authors Adaptive with a .25 mm minimum. A new waterblock template
explicitly authors Balanced Adaptive with a .5 mm minimum; 4 mm bulk maximum, .2 K temperature
target, 600,000-cell and four-pass budgets are unchanged. Detailed .25 mm remains an explicit
advanced user choice. This policy is authored when the template is created; it is not runtime
coarsening and does not replace an existing loaded or explicitly requested method/policy.

A new supercritical CO2 template explicitly authors Uniform/manual with a creation notice: this
experimental operating point did not qualify Adaptive coupling within the default budgets. Small
qualified SC adapter cases remain available through explicit Adaptive; there is no global SC
capability refusal. TEC and jet templates likewise retain explicit Uniform and their scope notice.
The resulting nominal matrix is six Adaptive templates and three explicit Uniform templates.

The shared app-tier `nativePlateTemplateCreationMethod(input,presetId)` returns the typed method
and optional notice, so presentation code does not duplicate numerical policy or composition
knowledge. Generic/native creation is still opt-in at the shell seam until η/θ acceptance.
Legacy creation APIs and authoritative document loads retain their existing semantics, including
absent-mode Uniform and preservation of inactive manual settings.

For the final measured decision the named waterblock envelope is 45 seconds / 512 MiB; named
bath/pool envelope is 60 seconds / 512 MiB; the three prescribed-cooling E0 benchmark workloads
retain 5 seconds / 512 MiB. The 45-second channel envelope provides engineering headroom over the
single 29.2228-second .5 mm observation rather than claiming a statistical bound from one sample.
It was recorded before the final three fresh waterblock repeats. All nominal channel cases must
actually converge and meet the .1% independent transfer/energy criteria; a resource pass cannot
excuse failed coupling. Honest unmet/budget spatial-resolution evidence is allowed and stays
visible. Corrected-cavity bath worker runs and final waterblock repeats remain required.

## Natural-IPA outer-iteration diagnosis

After the corrected physical seal, the actual dry-ice pot reached .0524757 K wall residual at
iteration 12, narrowly missing the unchanged .05 K criterion. An observer-only overload preserves
the existing three-argument API and exposes iteration, wall residual, duty and relative duty change;
it adds no engine clocks or printing. The actual history was 84.3989, 59.6217, 25.2285, 13.4116,
6.65757, 3.36327, 1.67585, .839818, .419532, .209893, .104929 and .0524757 K. Duty stayed 30 W
with changes around 1e-12 after bootstrap. The later residuals contracted by approximately one half.

The Adaptive natural-convection cap is therefore 24, leaving the .05 K wall and 1% relative-duty
criteria unchanged. The actual case converged at iteration 13 with .0262385 K wall residual and
3.58e-13 relative duty change. Uniform and Adaptive nucleate-pool caps remain unchanged. The
published OuterCHT audit reports the actual 24-step cap. The nominal preset harness now requires
OuterCHT convergence and .1% steady energy for every bath/pool, including R404A, in addition to the
existing channel convergence and .1% transfer/energy checks. A completed best iterate is not a
nominal-default qualification pass.

Diagnostic reproduction used a strict standalone compile of the pool object and an actual-pot
helper against the existing libraries, without invoking Ninja or changing shared build objects.
Histories are `native/build/dev-w64devkit/e16-pool-diagnostic/history-{12,24}.log`.
The coordinated harness/pool rebuild and `plate::adaptive_pool` then passed (0.41 seconds,
root-reported). Final isolated resource runs follow below.

## Final isolated nominal-default evidence — 2026-11-01

Root explicitly released the CPU after the clean suite, and root/clean builds, tests and GUI
processes were held until completion. Each row below ran in a separate process, sequentially,
with the actual authored template policy and the worker-owned property preparation. No trial
minimum override was supplied. The frozen image hash was checked before and after and matched:
`06ea42a33d0cedf8cb537fdb4c4b78d583a3ab97134fcdc28bd90efab014f6e1`.
Its parent stamp was `85d80b40c3d2738a6b17743d7d6879c830079d55` plus the final integration
working tree including the diagnosed natural-iteration change. This is an exact-image evidence
record, not a claim that the image was built from a completely clean commit.

| Actual nominal template | Seconds | Peak working set bytes | Outer iterations | Relative steady energy defect | Outcome |
| --- | --- | --- | --- | --- | --- |
| LN2 pot | 1.88709 | 68,067,328 | 7 | 1.46043e-11 | Converged; resource pass; spatial target remains unmet. |
| Dry-ice/IPA pot | 2.24248 | 89,075,712 | 13 | 1.31043e-11 | Converged; resource pass; spatial target remains unmet. |
| Novec immersion | 1.41949 | 51,990,528 | 7 | 2.98213e-11 | Converged; resource pass; spatial target remains unmet. |
| Water vacuum bath | 2.48051 | 69,824,512 | 8 | 1.27402e-11 | Converged; resource pass; spatial target remains unmet. |
| R404A pool | 29.6068 | 258,301,952 | 8 | 5.33744e-12 | Converged; resource pass; spatial target remains unmet. |
| Balanced waterblock, repeat 1 | 41.1431 | 184,016,896 | 24 | 7.39732e-12 | Converged; resource pass; spatial target remains unmet. |
| Balanced waterblock, repeat 2 | 41.1858 | 184,000,512 | 24 | 7.39732e-12 | Converged; resource pass; spatial target remains unmet. |
| Balanced waterblock, repeat 3 | 41.0863 | 184,033,280 | 24 | 7.39732e-12 | Converged; resource pass; spatial target remains unmet. |

All five bath/pool cases passed 60 seconds / 512 MiB. All three Balanced waterblock repeats
passed 45 seconds / 512 MiB; median 41.1431 seconds, observed range 41.0863–41.1858 seconds,
maximum measured peak 184,033,280 bytes. Each waterblock repeat independently summed coolant
patch heat against fluid duty with relative defect 1.42109e-15, and published the same 23,306 leaves,
three levels and 24-iteration coupled convergence. The three-repeat observation is scoped to this
host/image/workload; it is not a universal latency guarantee.

Dry ice converged in 13 of 24 iterations at .0262359 K wall residual; the nucleate cases converged
in 7–8 of 12 iterations. Every nominal bath/pool had an actual converged OuterCHT audit and steady
energy defect below .1%. Slurry idealization, Cooper extrapolation, ideal condenser, pumped-pool
and R404A CHF-margin warnings remain where applicable. LN2 no longer inherited the spurious
film/CHF warnings caused by the earlier wrong rim-only cavity. No physical-model warning was
suppressed to pass qualification.

All eight runs returned a complete physical Adaptive field and `qualified=1`; every observed
spatial-resolution state remained unmet/budget rather than TargetMet. Oscillating or insufficient
inter-level evidence was preserved. Passing resource/coupling criteria does not certify the .2 K
mesh target. SC/TEC/jet remain the three explicit Uniform defaults; explicit qualified Adaptive SC
adapter operation remains supported separately.

Note, 2026-11-24 (E17 1D.8, [F] ruling 51; appended, the record above stands for the defaults it
measured). The owner decided that no template may have defaults whose first run ends with a
resolution warning. The four bath templates now author a 0.125 mm minimum cell, 5 passes and a
marking fraction of 0.5 (cells are marked above half the 0.2 K target), and the trend test's tie
band is 1% of the target (`adaptive-hmm-0.1.2`, see the amendment in
[e16-adaptive-plate.md](e16-adaptive-plate.md)). Measured with the built code on Linux aarch64,
`dev-linux-gcc`, two runs each with identical output:

| Template | Before: levels, cells, time, state | Now: levels, cells, time | State | Plate peak | Source mean | Source peak |
|---|---|---|---|---|---|---|
| `ln2-pot` | 4, 4716, 1.7 s, unmet (a 0.354 K step) | 5, 14236, 6.5 s | TargetMet | 86.2807 K | 85.6536 K | 86.4588 K |
| `dry-ice-pot` | 3, 3480, 2.0 s, unmet (a 0.46 mK reversal) | 3, 6364, 3.1 s | TargetMet | 246.1717 K | 245.7633 K | 246.2679 K |
| `novec-immersion` | 4, 3428, 1.2 s, unmet (a 0.05 mK reversal) | 4, 5164, 1.9 s | TargetMet | 335.3564 K | 335.1208 K | 335.5345 K |
| `water-vacuum-bath` | 4, 5052, 2.1 s, unmet (a 0.350 K step) | 5, 15496, 8.6 s | TargetMet | 321.8735 K | 321.2190 K | 322.0515 K |

Before, the plate peaks were 86.1166, 246.0930, 335.3727 and 321.7146 K: 0.16, 0.08, -0.02 and
0.16 K away from now. The new values equal the investigation's emulation of the option to within
1e-5 K, and the emulation put every observable within 0.07 K of the finest Adaptive run. That
finest run is not a converged limit: no Adaptive run refines these hot spots below 0.25 mm. The
Waterblock and the R404A pool keep the defaults recorded above, with their unmet state and its
warning, and their first runs are unchanged. The full levels are in the 1D.8 entry of
[the E17 status ledger](e17-document-workflow-status.md).

Note, 2026-11-24 (E17 1D.9, [F] ruling 52, owner decision of 2026-11-24; appended, the records
above stand for the defaults they measured). The Waterblock is no longer an Adaptive template. A
new Waterblock is created Uniform/manual at a voxel size of 0.25 mm with no adaptive policy, and
the generated parallel cold plate of E18 (`cold-plate-parallel`) Uniform at 0.5 mm, because no
Adaptive policy measured meets the 0.2 K target on either plate within the default budgets. The
"Balanced waterblock" policy recorded above (minimum cell 0.5 mm, four passes) is no longer
authored by any template; it stays in `cryostudio::e16_defaults` as an explicit-policy case,
`waterblock-explicit-adaptive`, with the same channel-convergence, transfer and energy checks, so
the qualification of Adaptive coupling on a channel plate keeps running. Measured with the built
code on Linux aarch64, `dev-linux-gcc`: the Uniform Waterblock at 0.25 mm gives a plate peak of
364.7475 K in 2.1 s with 542,720 solid voxels, 0.21 K below Uniform at 0.125 mm (364.9580 K); the
explicit Adaptive case gives 364.1240 K in 29 s with 23,670 cells and its unmet state. The exit
rise of 1D test 7 is 2.39234 K on both. A Uniform run has no Resolution check, so the template's
first run carries no resolution warning for that reason alone; the template's notice says so. The
R404A pool keeps the default recorded above and its warning, as a stated exception. The tables are
in the 1D.9 entry of [the E17 status ledger](e17-document-workflow-status.md).

Machine-readable evidence: `native/build/dev-w64devkit/e16-qualified-defaults-summary.json`.
It contains each exact log SHA-256, duration, process peak, iterations, energy/transfer values,
leaves/levels and resource-pass assertion. Logs are `e16-qualified-{ln2,dryice,novec,watervac,r404a}.log`
and `e16-qualified-waterblock-{1,2,3}.log` in that directory. The parser inspected every result and
asserted `qualified=1` and the pre-recorded resource budget for all eight; the overall sequential
command exited 0. These final corrected-mask observations supersede all provisional bath timings
above for default qualification. Earlier failed/refused trials remain recorded rather than erased.

Committed machine-readable evidence: [e16-default-workload-evidence.json](e16-default-workload-evidence.json). It binds the exact frozen image and log hashes, relevant source hashes, measurement scope, pre-recorded budgets and all eight qualified outcomes. It contains repository-relative paths only and no machine or user name. Final combined gates and package acceptance remain owned by the main status ledger.
