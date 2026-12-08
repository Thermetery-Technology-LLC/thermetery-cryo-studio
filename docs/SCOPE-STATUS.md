# Scope status

Current through 2026-10-30; the latest packaged release is Cryo Studio 0.10.0 (`88a0354`), and a
0.11.0 E14 Preview 1 pre-release (`ca4175e`) is also published. This page is the reading key for the
repository's dated architecture and planning records. It does not create a roadmap.

## How to read scope language

- **Shipped / superseded** — later work delivered or replaced the earlier exclusion.
- **Deferred capability** — plausible future work, but not an adopted milestone or commitment.
- **Requires new physics or architecture** — cannot be added honestly by extending the current
  implementation alone; it needs a new model, validation basis, or solver class.
- **Durable boundary** — intentionally excluded for product, safety, licensing, or research-scope
  reasons.
- **Draft proposal** — design work only. It is not part of the execution queue until explicitly
  adopted.

In `PLAN-*.md` files, “out of scope,” “deferred,” “stretch,” and “droppable” describe the
particular plan at adoption unless a current status record or this page says otherwise. Those words
must not be read as the current roadmap by themselves.

## Current roadmap state

- **E14 3-D load placement**: PR #71 delivered M0–M3, M5 and the import-default/voxel-advisor
  work. PR #72 incorporated it alongside CPU optimization. M4 component bodies and M6 interactive
  authoring are implemented in draft PR #74 (`feat/e14-completion`) and were audited on 2026-10-28;
  final acceptance remains open (the DGX Spark interactive walkthrough and the owner's review of
  the lateral-protrusion boundary) as detailed in
  [the E14 status record](design/e14-load-placement-status.md).

- **E15 secondary coolant loop is an adopted epic** (`PLAN-E15-kickoff.md`, proposed 2026-10-30,
  adoption recorded 2026-11-24): a pumped single-phase loop between the chiller's evaporator and the
  cold plate with a fluid-agnostic property source (water, glycol and alcohol brines through
  CoolProp's incompressible backend, isopropanol from a native table, user-defined fluids), grown
  out of the E13/P2 loop of plates. M0 to M4 are on `main`. M5, the Plate Lab loop panel, is built
  on the E17/E18 integration branch as E18 spec 2F; its web note is on hold, and its walkthrough has
  not been run, so nothing of the panel has been seen on screen. Evidence is in
  [e15-coolant-loop-status.md](design/e15-coolant-loop-status.md).

- **E19 resolved single-phase laminar coolant flow (F2-SP) is an adopted epic**
  ([PLAN-E19-kickoff.md](PLAN-E19-kickoff.md), adopted 2026-12-08): opt-in, Uniform grid, CPU f64,
  laminar admission; turbulent and transitional flow are refused for now. It is not F2 and not F3;
  full 3-D two-phase CFD remains a durable boundary. Nothing is built yet. Evidence goes in
  [e19-sp-flow-field-status.md](design/e19-sp-flow-field-status.md).

- Adopted execution epics **E1–E5** and **E7–E10** are closed.
- **E6 is an unadopted, unimplemented product draft.** It now proposes only RP-948-qualified
  capillary characterization; the earlier broad inverse-HVAC plan is superseded. It has no
  product engine module, UI, golden fixtures, or implementation-status record. It is not an
  unshipped milestone.
- **E11 is a proposed native-first game-layer epic.** Its kickoff covers a parts catalog,
  compatibility advice, scenario scoring, cost rollups, and one-way OpenUSD export. Until its
  status line records adoption, it remains a proposal rather than execution evidence.
- The complete **F2** fidelity bundle has no adopted kickoff. Some ingredients originally described
  under F2 shipped independently—native Vulkan f64 conduction, routed line segments, and E9
  transient capabilities—but WebGPU live preview and a full coupled flow-network CHT tier have not.
- **F3 full 3D two-phase CFD** remains a durable research boundary.

## Shipped or superseded scope claims

| Earlier record | Current disposition |
|---|---|
| E1/E2 native Builder, Results, Workshop, and E1 native plate work were deferred | Shipped through E2/E3 and the later native program. |
| E1/E2 native transient work was stretch scope | E9 later shipped native plate transient, dynamic flooded-pool inventory, and experimental reduced-order loop/film behavior. This does not imply every channel-transit model envisioned by F2. |
| v2.0 tube collision handling was out of scope | v2.1 shipped auto-route part avoidance plus non-blocking tube–part and tube–tube detection. Manual-route avoidance and part–part detection remain deferred. |
| E4 transient pool-level behavior was excluded | E9 β later shipped dynamic flooded-pool inventory and boil-off. |
| E5 spatially resolved IHS behavior was excluded indefinitely | E8 shipped a same-material, spreading-resolved meshed IHS. Microscopic TIM/contact physics and multi-material conduction remain outside the current solver. |
| E7 transient/depletion and film-boiling behavior was excluded | E9 later shipped these for the dynamic flooded-pool path, with the film/transition model explicitly experimental. E7 bath-pot dynamics remain deferred. |
| E8 adiabatic IHS flanks were excluded | E8 γ shipped the face-classification support. |
| v0.6 deferred E9's use of the stage-1 capacity variable | E9 shipped. |

## Deferred capabilities — not commitments

- WebGPU f32 live preview, raymarched field visualization, and broader cross-vendor GPU validation.
- Manual-route collision avoidance and part–part collision detection.
- High-fidelity bath-pot dynamics, broader bath-fluid data, multi-stage TECs, dedicated TIM2
  composition, condenser/pump dynamics, and non-CO2 supercritical-fluid models.
- Multi-material FDM, multiple independent IHS slabs, measured-effective-area spreading, meshed TIM
  layers, and anisotropic vapor-chamber or heat-pipe lids.
- E10 composition with E9 transient runs, a TXV suction-line-HX model, and a revised base
  cap-tube correlation.
- v0.6's native forward-golden coverage path, bracketed-secant stage-2 optimization, oil-return
  warnings, and capacity-control models.

These items require a new proposal and adoption before they become roadmap work.

## E6 proposal boundary

The current E6 draft is [RP-948-qualified capillary characterization](PLAN-E6-kickoff.md), not
general inverse system identification. It separates three possible claims:

- forward correlation prediction for a declared geometry;
- comparison with independently measured mass flow, reporting inconsistency without diagnosis;
  and
- a physical-length interval only for Eq. (11.1) when bore, measured mass flow, oil status,
  uncertainty, and all source-applicability context are known.

Without independent mass flow, E6 may characterize a declared geometry but cannot infer a
physical length. Eq. (11.2) quality-inlet use is forward/compare-only. Missing or out-of-range
adiabatic entrance length or suction-line diameter makes a result unqualified.

The following remain firm safety and identifiability boundaries:

- no grams charging target, charging-by-weight instruction, or presentation of
  `computeCharge()` as measured system charge;
- no fault attribution—an inconsistency is not a diagnosis;
- no cut-once replacement-tube prescription;
- no inference of bore, oil fraction, unmeasured geometry, compressor condition, or other
  correlation parameters; and
- no extension of the RP-948 claim to blends with material glide outside the named R-410A basis,
  transcritical/cryogenic conditions, or other fluids without new validation.

The licensed RP-948 report also unblocks the separate E10γ UA′ calibration lane. The committed
harness keeps source rows operator-local and produces aggregate fit/holdout evidence; it does not
change the shipped constant or adopt E6. A future constant change and E6 adoption each require
their own product decision and gates.

## Durable product and architecture boundaries

- Full 3D two-phase CFD (F3) stays research-grade and outside Cryo Studio's reduced-order solver.
- Asperity/void-scale TIM contact, pressure-dependent bond-line evolution, and thermal-cycling
  pump-out remain materials-research problems rather than current product features.
- The web TypeScript app and engine are the designated open-source core; the native application
  remains closed and may evolve independently. Native must keep reading web-authored v5 designs
  and preserve unknown document keys. Determinism and golden/version gates bind each engine
  separately; former cross-engine mirror/parity rules are transitional dismantlement debt.
