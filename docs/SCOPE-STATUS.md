# Scope status

Current through Cryo Studio 0.8.0 (`fbbb33f`). This page is the reading key for the repository's
dated architecture and planning records. It does not create a roadmap.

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

- Adopted execution epics **E1–E5** and **E7–E10** are closed.
- **E6 is an unadopted, unimplemented draft.** It has no engine module, golden fixtures, native
  port, or implementation-status record. It is not an unshipped milestone.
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
- E10 composition with E9 transient runs, a TXV suction-line-HX model, a revised base cap-tube
  correlation, and bench recalibration when a suitable dataset exists.
- v0.6's native forward-golden coverage path, bracketed-secant stage-2 optimization, oil-return
  warnings, and capacity-control models.

These items require a new proposal and adoption before they become roadmap work.

## E6 proposal boundary

The current E6 document explores field inverse identification from measured operating points. Its
headline charge and replacement-tube use cases are not supported by the present forward model:
`refrigerantCharge` does not close the cycle solve, and `computeCharge()` is a partial
solved-state inventory decoration. A single steady point can identify only conditional effective
parameters; it cannot establish actual system charge, a physical replacement-tube length, or a
fault cause.

The following remain firm safety and identifiability boundaries for any successor proposal:

- no grams charging target or charging-by-weight instruction;
- no cut-once replacement-tube prescription;
- no fault attribution from a square one-point fit;
- no inference of unmeasured volume, geometry, bore, motor, or correlation parameters from one
  operating point; and
- no presentation of the partial inventory decoration as measured system charge.

A future **lab-only, multi-point calibration** concept may be considered for one named
forward-model parameter, but it would require controlled measured-flow data, held-out prediction
gates, and a separate product decision. It is not the current E6 milestone.

## Durable product and architecture boundaries

- Full 3D two-phase CFD (F3) stays research-grade and outside Cryo Studio's reduced-order solver.
- Asperity/void-scale TIM contact, pressure-dependent bond-line evolution, and thermal-cycling
  pump-out remain materials-research problems rather than current product features.
- Repository licensing remains proprietary. Approved native-only capability modules may differ
  from the mirrored web baseline only under the canonical-absent and absent-byte-identity rules in
  `AGENTS.md` / `CLAUDE.md`. E9 transient orchestration and E10 SLHX are the recorded examples.
