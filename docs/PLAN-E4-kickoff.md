# Cryo Studio — E4 Kickoff: Cold-Plate Lab Upgrades (P1–P4)

> **Historical scope note.** Exclusions and deferrals below describe this plan at adoption,
> not the current roadmap. See [Scope status](SCOPE-STATUS.md) for their present disposition.
> **Repealed 2026-08-04.** Cross-engine mirror and parity decisions below — web-first
> physics, 1:1 transliteration into `native/libs/`, byte-verbatim UI twins, twin commits, and
> any requirement that one engine or one machine reproduce another's bytes — were
> permanently REPEALED and survive here only as the record of what was decided at adoption
> time; see `CLAUDE.md` § "Open core / closed native" and `docs/PLAN-v2.md` Amendment
> 2026-08-04.

Status: CLOSED — adopted 2026-07-07. P1–P4 and the E4 exit review are complete; see the
companion [status record](design/e4-coldplate-status.md).

## What E4 is

The cold-plate lab grows from "solve the geometry you imported" toward Thermetery's actual
validation workflow: real industry evaporators (multi-body STLs with the thermal axis in the
wrong orientation and mounting hardware in the bounding box), flooded pool-boiling evaporators
(coaxial entrance, dip-tube bottom injection, vapor-dome suction — the E1 flow-boiling channel
march does NOT model these), and charge-driven liquid levels. Reference part:
`cpu-evap.stl` (binary mm STL, 3 disconnected bodies, thermal face at −Y, mounting frame
50 mm off-body) — the E2E anchor for P1/P2.

## Decisions of record (user, 2026-07-07)

- **D-E4-1 TS-engine-first**: physics lands in the web TS engine first with tests/goldens —
  the web solver remains the golden oracle every native port gates against (the E1→N4
  discipline). Never native-first physics.
- **D-E4-2 Dual UI**: every milestone ships its UI on BOTH web and native (the native
  follow-up is a lane inside the milestone, not a deferred epic).
- **D-E4-3 E4 before N8**: flooded-evap validation value lands first; N8 starts against the
  stable v5 schema (see the exit checklist).
- **D-E4-4 Bake-at-import mesh transforms**: rotation/center/hide are applied to the session
  mesh at import; the solver contract (load at z-min base, TbaseAvg/Rjc semantics) is
  untouched. The TRANSFORM PARAMS persist (design v5 `plate.meshImport`), never geometry
  (mesh positions are not serialized — only `meshName`, appStore.ts:753).
- **D-E4-5 Level-from-charge is load-bearing** (M2/P3); M1 user-set level ships first.
  Level-vs-load is quasi-static (load sweeps via a couple.ts-style outer Picard) — the
  engine was steady-state at E4 adoption; E9 β later shipped dynamic flooded-pool inventory
  and boil-off. Those later capabilities are outside E4's historical gate record.
- **D-E4-6 Delegation tiers**: as D-E3-6 ([S]/[O]/[F], stuck-report rule, adversarial
  review before every [F] gate). Worktree lanes reset onto the branch tip first (the
  N7 worktree-base fix is a standing setup step).

## Corrections of record / verified facts (executor briefs must not re-derive these wrong)

1. The FDM core needs ZERO changes for floodedPool: `fdm.ts RobinFace{cell,h,Tf}` (and the
   native `cc::RobinFace`) are already per-face; the E0 uniform case is just a map. The new
   work is a Robin BUILDER (web `plate/index.ts:230` region; native `simulate.cpp:182-191`).
   `couple.ts:318 buildRobin` is the working template for spatially-varying h.
2. `collectBoundaryFaces` mode switch: web `voxelize.ts:427-428`, native
   `conduction/src/faces.cpp:110-112`. `floodedPool` selects the SAME wetted set as
   `allExceptBase`.
3. `cooperPoolH` (web `plate/channels/correlations.ts:131`, native mirror in
   `plate/src/channels/correlations.cpp`) is the submerged-cell coefficient. It is
   FLUX-DEPENDENT and needs a SatTable (today built only when `channels` is present —
   `worker/channelsPrep.ts`).
4. **Native v5 traps**: `design_file.cpp:218` hard-rejects `version > 4` (web `loadDesign`
   ignores `version` entirely — asymmetric); `save()` at `:364` stamps the version;
   `types.hpp:440 toString(WettedMode)` is a 2-way TERNARY that silently mis-serializes any
   third value as `"allExceptBase"` (must become a switch); WettedMode has TWO native parse
   sites with different failure modes (`json_adapters.cpp:125` throws on unknown;
   `design_file.cpp:298-301` silently ignores) — both need the new branch.
5. Charge today is forward/lumped/output-only (`cycle/charge.ts:235 computeCharge` →
   per-segment `ChargeItem`s incl. a lumped 'evaporator' item). No commanded-charge input
   exists anywhere. Level-from-charge is a net-new INVERSE.
6. There is no triangle-level component splitter in the tree (`channels/label.ts` is
   voxel-based). `stl.ts` has parseSTL/scaleMesh/meshBounds only.
7. The workshop treats `coldplate` as a part kind only (registry/ports/mesh/tint); it never
   reads plate-lab state — N8's coupling to E4 is the design-file schema, not semantics.

## Milestones

### P1 — Mesh-import tools + the complete v5 schema landing (~6–7 agent-days)

- **P1.0 [F] v5 schema contract, FIRST and COMPLETE** (readers/writers on both sides accept
  the full v5 field set even though consuming UI arrives across P1/P2):
  `plate.meshImport { rotation, center, hiddenBodies[] }` + `plate.floodLevel` +
  `wettedMode: "floodedPool"`. Web: `serializeDesign` → version 5, `PLATE_FILE_KEYS`,
  `WettedMode` union. Native: version bound + stamp, `PlateView` fields, enum + toString
  switch, both parse sites, `plateSectionToOjson`/patch. Solve-time GUARDS both sides:
  a floodedPool solve is REJECTED with a clear "lands in P2" message until P2 (never a
  silent allExceptBase fallback). v4 fixtures still open everywhere; a v5 fixture is added;
  round-trip byte tests pin the toString trap.
- **P1.1 [S] web engine helpers + tests**: `rotateMesh90`/`translateMesh`/`splitComponents`
  (vertex-weld + union-find) beside `scaleMesh` in `src/engine/plate/stl.ts`.
- **P1.2 [O] web UI**: `MeshPanel.tsx` import flow (load-face selector, center toggle,
  per-body visibility list), `appStore` multi-body state (visible bodies merged into the one
  `TriangleMesh` handed to `runPlate`), `Viewport3D.tsx` per-body render; `meshImport`
  params re-apply at import (expectedMeshName-style hint machinery).
- **P1.3 [S] native port**: `stl.cpp` helpers + transliterated tests; Geometry card
  additions in `plate_panels.cpp`; import path.
- **P1.4 [O] parallel lane — load-map UX native port** (independent files): typed x/y/w/d
  fields + multi-select (ctrl toggle, marquee via `marqueeHits`, rigid group drag with the
  ANCHOR-snapped delta `snapM(anchor+d)−anchor` — pinned by the off-grid web test),
  selection reindex on remove. [F] amends `cryo/app/loadmap.hpp` first.
- **Gate P1**: web vitest+tsc; native ctests; v5 open→save byte-stable both directions incl.
  natively-saved v5 opening clean on web; `cpu-evap.stl` E2E (import → rotate −Y→z-min →
  hide mounting frame → footprint 66×75 mm, not 110×139 → solve).

### P2 — floodedPool M1: user-set liquid level (~7 agent-days)

- [F] contracts + closure design: Cooper h via LAGGED WALL-FLUX PICARD (the couple.ts
  qpp-lag precedent; fixed small iteration count; wall-field convergence gate) — fixed
  representative qpp is the initial guess only. Fluid/pressure source: reuse the channels
  source plumbing (`fromCycle` loop[0] Pe / manual refrigerant+pressure) consumed WITHOUT
  ports/ṁ; the worker builds a SatTable whenever `wettedMode === 'floodedPool'`.
- [O] TS physics + tests (Robin builder, closure, warnings: level outside solid z-extent,
  fin-tip dryout margin, Cooper validity envelope — mirror the GW-envelope warning pattern).
- [S] goldens (`generate-goldens.mjs`: new system case — sample plate, R134a, level 50%) +
  web UI (`ControlsPanel.tsx` third mode option — the WETTED_HELP record and the mode cast
  are hardcoded 2-value — + level NumberField).
- [O] native port (`faces.{hpp,cpp}`, `simulate.cpp` per-face build + 3-way mode map, enum
  trio, `design_lower.cpp`) + [S] native panels.
- **Gate P2**: module golden for the Robin builder + system-level golden case; native parity
  within NATIVE_GATES; WettedMode round-trip byte test; ALL pre-existing goldens untouched
  (floodedPool is strictly additive).

### P3 — Level-from-charge M2 (~6 agent-days)

- [F] design: commanded charge = optional `refrigerantCharge` (grams) on the COMPRESSOR node
  (absent ⇒ M1 manual level). Inverse: commanded − (lines + condenser + vapor-side from
  `computeCharge`) → evaporator liquid inventory → level via the plate's per-z-layer
  internal-void volume profile (reuse the conduction internal-void classification; layer
  count × dx³) with Zivi void correction at operating flux (swell falls out of the void
  term). Quasi-static duty↔void↔level↔h outer Picard.
- [O] engine inverse + tests; [S] UI both sides (level/swell/margin readouts); [O] native
  port; [F] gate.
- **Gate P3**: golden case with commanded charge; monotonicity property tests (charge↑ ⇒
  level↑; duty↑ ⇒ level↑ at fixed charge); native parity; bench-harness hook for rig data.

### P4 — Flooded cycle exit (sketch; ~3–4 agent-days; decide at P3 exit)

Coldplate part option "flooded": evaporator exit saturated vapor (x≈1), TXV-superheat loop
bypassed (accumulator assumption). Touches the cycle solver + coldplate node schema + demos
(⇒ fixture regeneration). **Never straddles N8**: fully lands inside E4 or is formally
deferred past N8. Default: attempt inside E4 if P1–P3 land on estimate.

## E4 exit review = N8 pre-flight checklist (binding)

- v5 accepted + stamped on BOTH sides; native version bound = 5; toString is a switch; both
  native WettedMode parse sites handle `floodedPool`.
- All round-trip fixtures regenerated + green: `cryostudio::save_roundtrip`,
  `cryostudio::plate_e2e_ui`, `validation/designs/*` (v4 files still open everywhere).
- Full suites green (`-L app/cpu/coolprop`), `--solve-async` tripwire, plate gates
  byte-untouched.
- P4 fully landed (fixtures regenerated) or formally deferred past N8.
- `app_state.cpp`/`app_state.hpp` stable — no pending plate-section work for N8 to collide
  with (N8 reifies the workshop section in the same functions).

## Risks (mitigations of record)

| Risk | Mitigation |
|---|---|
| v5 breaks v4 round-trips | v4 fixtures stay in the gate set unmodified; version stamp bumps only when a v5 field is present? NO — stamp is always 5 after P1.0 (simpler), and the byte gates re-baseline ONCE at P1.0 with an [F] byte-audit attributing every diff |
| toString ternary silently corrupts saves | dedicated round-trip byte test with wettedMode=floodedPool lands WITH the enum, same commit |
| floodedPool solved before P2 physics exists | solve-time guards both sides (explicit error, never a silent allExceptBase fallback) |
| Cooper flux closure diverges at low flux | lagged Picard with fixed iteration cap + convergence warning (E1 precedent); dryout/validity warnings surfaced, never silent |
| Multi-body state breaks the single-mesh solver contract | store merges visible bodies into ONE TriangleMesh before PlateSimInput; voxelize/solver signatures untouched |
| P4 node-schema churn hits N8 fixtures | P4 never straddles N8 (D-E4-3 note; exit checklist item) |
