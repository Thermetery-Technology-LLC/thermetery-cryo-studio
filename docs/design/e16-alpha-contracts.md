# E16 α — implemented compatibility and field-access contracts

2026-10-31. This records the first implementation increment on `codex/e16/alpha`.
It does not close α's final gate or qualify an adaptive plate thermal solver. The physical-assignment,
preparation-diagnostic and solve-job contracts still need their complete application adapters and
review. See [the kickoff](../PLAN-E16-kickoff.md) and [status ledger](e16-adaptive-cartesian-status.md).

## Persisted method and policy

The additive v5 key is `plate.discretization`. Its current version is 1. Absence preserves the
existing Uniform/manual path, including canonical result-field presence and arithmetic. An
explicit uniform request can retain an inactive adaptive policy. `plate.voxelSize` continues to
store the manual size independently; selecting Adaptive does not overwrite it.

```json
{
  "version": 1,
  "mode": "adaptive",
  "adaptive": {
    "minCellSize": 0.00025,
    "maxCellSize": 0.004,
    "maxCells": 600000,
    "maxRefinementPasses": 4,
    "temperatureTolerance": 0.2
  }
}
```

`mode` is `uniform` or `adaptive`. Adaptive requires the complete policy; all numeric values
must be finite and positive. Sizes are metres and temperature tolerance is kelvin. Maximum
size cannot be smaller than minimum size. Budgets are integer-valued JSON numbers within the
JavaScript safe-integer range. Numeric spelling such as `1.0` does not change validity. The
numbers above are authoring seeds, not qualified accuracy or performance guarantees.

Amendment, 2026-11-24 (E17 1D.8, [F] ruling 51): the adaptive policy has one optional member,
`markingFraction`, a JSON number above 0 and at most 1. Absent means 1: a box is marked for
refinement when its activity indicator exceeds the temperature tolerance, as before. When present
the marking threshold is `f_{mark}\,T_{tol}` and the levels are still assessed against `T_{tol}`.
The key is read when present and written only when present, so a policy without it keeps its
bytes, its canonical input and its run fingerprint; a value outside `(0,\,1]`, or one that is not
a number, refuses the document like any other invalid policy member. Native's patcher owns it
beside the five required members, after `temperatureTolerance`. The bath templates `ln2-pot`,
`dry-ice-pot`, `novec-immersion` and `water-vacuum-bath` author it as 0.5:

```json
{
  "version": 1,
  "mode": "adaptive",
  "adaptive": {
    "minCellSize": 0.000125,
    "maxCellSize": 0.004,
    "maxCells": 600000,
    "maxRefinementPasses": 5,
    "temperatureTolerance": 0.2,
    "markingFraction": 0.5
  }
}
```

A build before 1D.8 ignores the key and marks at the tolerance. The web validator ignores it too.

The Cartesian partition prototype interprets minimum size as the finest allowed requested
target; dyadic subdivision can realize smaller cells. The eventual geometry policy must expose
the realized resolution and reconcile this target semantics before its gate closes. A policy
value alone establishes neither topology preservation nor convergence.

Native document loading and standalone lowering reject malformed and future-version blocks
explicitly. A failed document open preserves the prior project. Native's ownership patcher
preserves unknown members within the method object and adaptive policy. Load, save, history,
input revision and standalone lowering carry the same typed request. Opening a legacy document
clears a stale session request instead of inheriting its adaptive mode.

Native resolution controls show the selected method. Explicit Adaptive selection is labeled
unavailable and disables the plate-run action; a real Uniform/manual recovery button preserves
the stored manual size and inactive adaptive policy. Mode changes use the existing grouped
undo/history and result-invalidation path. Loading a design preset clears the prior method
extension and restores the preset's legacy Uniform behavior, consistently with the web.
Canonical CLI input includes the method/policy only when present, so app-versus-standalone
comparisons cannot hide a policy mismatch.

The web carries the complete block as opaque authored state through supported load/save paths.
It accepts only version-1 Uniform requests with a valid optional inactive policy for execution.
Adaptive, malformed and future requests are refused before property preparation, store dispatch,
direct plate/coupled execution or fixture preparation. Earlier distributed web builds have not
been retroactively changed; their extension-preservation limits remain a compatibility concern.

## Execution capability during implementation

`plateDiscretizationRefusal` is the native capability check for this increment. Until a qualified
adaptive solver is connected, Adaptive produces a terminal `E16_ADAPTIVE_UNAVAILABLE` diagnostic.
An invalid typed native policy produces `E16_DISCRETIZATION_INVALID`. Both are critical and
return no fabricated temperature field. Steady/inverse/transient, worker property preparation,
coupled cycle evaluation, plate loops and secondary loops use the check before their expensive
work. CPU/GPU execution preference does not authorize changing the physical discretization.

This temporary refusal is an implementation-stage capability boundary. It is removed per mode
only when the corresponding adaptive geometry/operator/coupling gates supply an implementation.
New projects still use the legacy path; production-default promotion remains gated by η and θ.

## Physical result access

`cryo::app::PlateFieldView` introduces an immutable, grid-independent consumer surface:

- `PlateFieldIdentity` carries method, physical revision, topology, field and run identities,
  with optional loop-station and transient-frame identities supplied by the publication owner.
- `PlatePhysicalProbe` names a world position and an explicit sampling side on each axis.
  Contact-side selection is not implemented with an arbitrary spatial epsilon.
- `PlateFieldSample` distinguishes valid temperature, outside domain, void, excluded solid and
  unavailable data. Nonfinite temperatures never become valid samples.
- `PlatePhysicalSection` names a physical rectangle and a display raster size. Sampling that
  rectangle does not move its physical location when the solved grid resolution changes.
- `PlateSectionRaster` is bounded, cancellable display sampling. Cancellation and allocation
  failure publish no partial raster. Display interpolation adds no solved accuracy.

The implemented Uniform adapter owns a shared immutable result and validates its dimensions,
storage, occupancy values and every world-coordinate cell face. It rejects unrepresentable
collapsed faces, including interior collapses that endpoint-only checks would miss. Probe
values are piecewise cell samples; this adapter supplies no new heat-flux reconstruction,
junction model or claim of additional numerical accuracy.

The adapter is independently testable. Wiring published results, viewports, render caches,
transient frames and station selection to this contract remains incremental θ work. Existing
uniform visualization continues through its established path until those adapters are reviewed.

## Partition prototype relationship

`plate_backend_contract.hpp` now defines structured preparation reports and diagnostics plus a
pure sequence/revision-scoped job state machine. Completion, resolution and physical applicability
are separate states. Tests cover superseded cancellation, stale completion and immutable prior
identities. This contract is not yet wired through the existing worker or result publication.

The independent `cryo::conduction::adaptive::buildMesh` primitive can already partition a closed
axis-aligned box using physical refinement regions and emit explicit volumes and face patches.
Its documented scope is [e16-adaptive-mesh.md](e16-adaptive-mesh.md). It has no STL material
classifier, cut-cell model or thermal operator, and therefore does not make an adaptive plate
request executable. This separates useful partition testing from an unsupported physics claim.

A separate [box-only hybrid diffusion candidate](e16-adaptive-diffusion.md) now consumes the
partition for numerical verification. Its small-case results do not supply CAD classification,
plate orchestration or an executable saved Adaptive request.

## Remaining α acceptance work

Freeze the complete physical-assignment and structured preparation/job contracts, connect their
application adapters, record representative baseline designs and per-engine output/resource
evidence, and complete adversarial review before α [F]. The current implementation provides
schema and preservation, refusal boundaries and a tested Uniform field-access adapter; these
are concrete increments, rather than a completed epic or a closed phase gate.
