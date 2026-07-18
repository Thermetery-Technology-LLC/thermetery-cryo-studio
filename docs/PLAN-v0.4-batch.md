# Cryo Studio — v0.4 batch: peak-junction honesty + viz/UX polish

Status: ACTIVE — adopted 2026-07-18 from a five-item user report against release 0.3.0
(two bugs, three features; screenshots on record). Not a physics epic — a correctness +
polish batch — but D-V4-1 changes a goldened result shape, so it runs the full lane
discipline: this plan → executor lanes → 2-lens adversarial review → gates → merge to
`main` (direct push authorized 2026-07-18) → release 0.4.0 (publish authorized).

## Decisions of record

- **D-V4-1 Peak junction temperature (BUG: solve-for-power constrained the average).**
  The E5 junction decoration is average-anchored (`TbaseAvg` over the source's anchor
  cells + stack terms), and E5γ's `measureJunction` feeds exactly that to solve-for-power
  — while the UI promises "Max junction temperature". Observed: die constrained to 85 °C
  "achieved" with the true peak at 118.7 °C. Fix, both engines:
  - `ContactSourceResult` gains **`junctionTempPeak`**: identical stack arithmetic with the
    anchor replaced by the PEAK finite T over the same anchor cells (`TbasePeak`). TEC-anchored
    rects (scalar cold-side anchor, no spatial field): `junctionTempPeak === junctionTemp`.
    NaN rules mirror `TbaseAvg` (all-excluded ⇒ NaN). `junctionTemp` (average) is UNCHANGED —
    it stays the memo-anchored quantity; the two ship side by side.
  - `measureJunction` switches its objective to `junctionTempPeak`. The E0 closed-form affine
    path REMAINS EXACT: in E0 every cell's T(P) is affine with the SAME P=0 intercept (the
    coolant/fluid temperature), so the argmax cell is P-invariant and the max is affine —
    verify with the existing 2-probe + verification structure; other modes stay bisection.
    The ±2-solve cross-engine gate stands.
  - Goldens: every fixture carrying `contactSources` byte-changes (new key) ⇒ bump the
    owning engine-version constants (executor enumerates via `currentProvenanceVersions()`;
    expect the contact/E8 entries) and REGENERATE affected fixtures in the same commit
    (delete-then-gen, never --force). The memo-anchored ΔTj assertions read `junctionTemp`
    — values unchanged; extend `plate::system` assertions to pin `junctionTempPeak`.
  - UI both engines: Results/Junction-estimate rows show the PEAK as the headline "junction"
    (it is what the limit means) with the average alongside (labels manifest-pinned);
    solve-for-power copy unchanged — it becomes honest.
- **D-V4-2 Grid-cell cap override (FEATURE: 2.5M cap).** Rationale of record: the cap
  protects the WASM32 browser worker (whole-tab 2–4 GB address space; PCG working set
  ~60–70 B/cell ⇒ ~170 MB at 2.5M cells before voxelization/UI copies) and bounds
  interactive latency — it is NOT a solver limit and predates the native app. Fix:
  `PlateSimInput.maxTotalCells?` (absent ⇒ `MAX_TOTAL_CELLS` = 2.5M, byte-identical
  everywhere, message text byte-identical at the default); `voxelize` takes the cap as a
  parameter. UI both engines: an advanced "Grid cell cap" field beside voxel size with a
  live memory estimate and a browser-memory caution in the copy (strings manifest-pinned).
  Persistence: additive optional plate-section key (web serializer/sanitizer + native
  design_file reader + app_state writer), absent ⇒ default.
- **D-V4-3 Streamline arrowheads (BUG: no direction cues).** No arrow code exists in either
  engine's slice overlay. Add deterministic arrowheads at fixed arc-length spacing along
  each streamline, geometry derived PURELY from the parity-pinned polyline data (no new
  engine/parity data; same spacing/size constants both engines, mirrored as named
  constants). Arrowheads must survive dense fan-out regions (spacing by arc length, not
  vertex count) and short lines (≥1 arrowhead per line at the midpoint when shorter than
  one spacing interval).
- **D-V4-4 Smooth-shading toggle for the slice view.** Presentation-only bilinear smoothing
  toggle ("Smooth shading", default OFF = current nearest-voxel look): web slice canvas
  upscales through bilinear sampling; native switches the slice texture sampler
  nearest→linear. Toggle label manifest-pinned; no goldens touched.
- **D-V4-5 Hover temperature readout everywhere.** The per-axis slice viewer's hover
  readout extends to every temperature-colored surface: the 3D surface-voxel view in BOTH
  engines (web three.js raycast → cell → tooltip; native ray-grid DDA pick → ImGui
  tooltip), sharing the slice tooltip's byte-pinned formatter. The CAD-surface preview
  carries no temperature field — excluded. Slice view already compliant.
- **D-V4-6 Ship.** Sequential lanes (A: D-V4-1/2 engine+persistence+goldens; B: D-V4-3/4/5
  viz) to avoid manifest/panel collisions → one 2-lens adversarial review over the combined
  diff → full gate battery both engines → merge to `main` + direct push → local release
  lane `-Version 0.4.0` → publish (v0.3.0 release stays as history unless the user asks
  for its removal).

## Gates

Battery unchanged (web tsc/vitest/lint/goldens/modules/manifest; native ninja + ctest -E
gpu locally, full gpu battery in the release lane). D-V4-1's regen must leave every
fixture WITHOUT contactSources byte-untouched, and the review verifies the peak/average
pair against the 118.7 °C screenshot scenario shape (peak ≥ average on every source).
