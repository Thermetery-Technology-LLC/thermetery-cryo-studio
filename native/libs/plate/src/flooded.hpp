// ============================================================================================
// flooded.hpp — E4/P2 flooded pool-boiling evaporator closure (wettedMode floodedPool).
//
// 1:1 transliteration of src/engine/plate/flooded/{robin,index,warnings}.ts. Private header
// (faces.hpp idiom): simulate.cpp and the plate tests reach it through the src/ include path.
//
// robin.ts half — PURE Robin-face builder: no property lookups, no solver calls — takes the
// wetted face list, a liquid level, and a per-face h vector, and emits the Robin set for one
// conduction solve. Every rule below is deliberate (module-golden pinned):
//  - zLevel spans the SOLID z-extent of the grid (kminSolid..kmaxSolid), not the full domain:
//    zLevel = kminSolid·dx + floodLevel·((kmaxSolid+1)·dx − kminSolid·dx), all in grid-index z
//    (origin-relative, like cell centers).
//  - PINNED classification: the face owns cell c; k = floor(c/(nx·ny)); zc = (k + 0.5)·dx;
//    the face is SUBMERGED iff zc <= zLevel (tie → liquid).
//  - Submerged face i → { cell, h: hFace[i], Tf: Tsat }, EXCEPT hFace[i] == 0 which emits NO
//    entry: a zero-h Robin face is a no-op in the FDM assembly, and skipping it keeps the set
//    minimal and pins the subcooled-face rule (wall at/below Tsat ⇒ no boiling ⇒ adiabatic).
//  - Above-level face → { cell, h: floodVaporH, Tf: Tsat } ONLY when floodVaporH > 0; at
//    floodVaporH = 0 the vapor space is adiabatic and the face gets no entry.
//
// index.ts half — the outer problem mirrors channels/couple simplified: there is no hydraulics
// (the pool is one saturated reservoir at fixed pressure), so the fixed point is on the
// wall-temperature field at the SUBMERGED wetted faces only, with the EXACT Cooper closure
// evaluated at the LAGGED wall field (lagged wall-flux Picard, ω = 0.4; see flooded.cpp).
//
// E4/P3 M2 — level-from-charge inverse (input.flooded->chargeInverse present): the P2 solve
// becomes the inner stage of a quasi-static outer loop
//   level_i → P2 flooded solve at level_i → Q_liq (pool duty) → x_char → Zivi α →
//   re-solve the level equation (level.hpp) → level_{i+1}
// capped at FLOODED_CHARGE_MAX_OUTER = 6, converged when |Δlevel| < 0.005; on cap the best
// iterate (smallest Δlevel) is reported with FLOODED_LEVEL_NOT_CONVERGED. The bootstrap α
// uses Q_liq = total applied load. input.floodLevel is IGNORED on this path (the inverse owns
// the level), and the outcome carries a FloodedChargeResult the caller surfaces as
// PlateSimResult.flooded — ONLY on the chargeInverse path, keeping the M1 result byte-stable.
// Warnings from intermediate P2 solves are discarded; the accepted iterate's solve
// contributes its warnings exactly once.
//
// v0.7 (coupled probe-efficiency change set) — CROSS-SOLVE WARM START (`input.warmStart`,
// runtime-only, see cryo/types.hpp PlateWarmStart): when a previous solve's full-grid field is
// supplied and its length matches the grid total, (a) the FIRST ladder conduction solve starts
// from it instead of the constant-field guess, and (b) the Picard wall field is bootstrapped by
// SAMPLING that field at the wetted faces INSTEAD of running the uniform-flux bootstrap
// evaluation — which is what the bootstrap evaluation exists to produce, so this REPLACES a whole
// conduction solve rather than adding one. The coupled orchestrator's candidates differ by a few
// percent of load, so the sampled field is a far better starting wall than the uniform-flux
// guess. The fixed point, the convergence tests (W_TOL_K / Q_TOL_REL), the safeguard rule and the
// evaluation cap are ALL unchanged: a warm start can only change how many evaluations the fixed
// point costs, never whether the accepted iterate met the tolerances. A sampled field with NO
// submerged face above the new Tsat is rejected and the cold bootstrap runs instead
// (warmWallUsable — it would seed zero Robin faces). Absent (or length-mismatched, or
// unusable) ⇒ byte-identical to pre-v0.7. On the chargeInverse quasi-static path the
// warm start applies to the FIRST level iterate only — later iterates start from their own
// level's neighborhood, which the level loop already tracks. The warm start is DATA (a starting
// guess), not a schedule — and the caller's choice of field is itself a deterministic function of
// its input.
//
// warnings.ts half — SimWarning factories. Message strings are PINNED byte-copies of the web
// (parity compares warning sets verbatim): toFixed/toExponential formatting mirrors JS.
//
// Units: strict SI (m, K, W/(m²·K), Pa).
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"      // ConductionSolution, RobinFace, NeumannSource, ConductionBackend
#include "cryo/plate/voxelize.hpp"  // VoxelGrid
#include "cryo/types.hpp"           // PlateSimInput, SatTable, SimWarning
#include "faces.hpp"                // cryo::conduction::BoundaryFaces

namespace cryo::plate {

// --------------------------------------------------------------------------------------------
// robin.ts — flooded Robin-face builder
// --------------------------------------------------------------------------------------------

struct FloodedRobinArgs {
  int64_t nx{0};
  int64_t ny{0};
  /// Voxel edge length, m.
  double dx{0};
  /// Wetted faces: owning solid cell linear index per face (a cell may repeat).
  const std::vector<int64_t>* wetted{nullptr};
  /// Lowest solid k-layer index (inclusive).
  int64_t kminSolid{0};
  /// Highest solid k-layer index (inclusive).
  int64_t kmaxSolid{0};
  /// Liquid level as a fraction of the solid z-extent — ALREADY clamped into [0, 1].
  double floodLevel{0};
  /// Vapor-space Robin h applied at Tsat above the level, W/(m²·K); 0 = adiabatic.
  double floodVaporH{0};
  /// Pool saturation temperature (dew at pool pressure), K.
  double Tsat{0};
  /// Per-face h for SUBMERGED faces, W/(m²·K), parallel to `wetted`.
  const std::vector<double>* hFace{nullptr};
};

/// Liquid-level height in grid-index z (origin-relative), spanning the SOLID z-extent:
/// floodLevel 0 → bottom of the lowest solid layer, 1 → top of the highest solid layer.
double floodedZLevel(int64_t kminSolid, int64_t kmaxSolid, double dx, double floodLevel);

/// The authored level fraction clamped into [0, 1] (NaN ⇒ 0, the historical arm of `!(raw >= 0)`).
/// Extracted verbatim from runFloodedPool's M1 arm (E12δ) so the level the jet-eligibility guard
/// evaluates and the level the run actually solves at are ONE expression, with no second copy to
/// drift. The FLOOD_LEVEL_CLAMPED warning stays at the M1 site — this is the value, not the
/// disclosure. Web twin: clampFloodLevel (src/engine/plate/flooded/robin.ts).
double clampFloodLevel(double raw);

/// PINNED classification (see module header): per face i owning cell c, submerged (1) iff the
/// cell-center z, zc = (k + 0.5)·dx with k = floor(c/(nx·ny)), satisfies zc <= zLevel
/// (tie → liquid); else 0.
std::vector<uint8_t> classifySubmerged(int64_t nx, int64_t ny, double dx,
                                       const std::vector<int64_t>& wetted, double zLevel);

/// Build the flooded-pool Robin set for one conduction solve (rules in the module header).
std::vector<cryo::conduction::RobinFace> buildFloodedRobin(const FloodedRobinArgs& args);

/// E12 (D-E12-1) JET FOOTPRINT STAMPING: per-wetted-face membership in the jet target region.
/// 1 iff the face is canonical +z (`dir == 5`), its owning cell COLUMN (i, j) lies inside the
/// rect, AND it is that column's SKYLINE face — the +z face of the topmost solid cell the column
/// exposes. The rect rule is the EXACT same eps-inclusive cell-centre rule findLoadedCells applies
/// to heat-source rects
/// (eps = 1e-9·dx; i in [ceil((x−eps)/dx − 0.5), floor((x+w+eps)/dx − 0.5)], same in j, clamped
/// to the grid) — so a jet aimed at a die's rect covers exactly the columns that die loads.
///
/// E12δ (#56 AC-2/AC-3) — WHY SKYLINE AND NOT ORIENTATION ALONE. `dir == 5` is necessary but not
/// sufficient: the floor of an outside-connected bore or cross-drilled channel is a `+z` face too,
/// it is wetted under AllExceptBase (classifyVoids marks a boundary-connected void OUTSIDE), and a
/// jet impinging from above cannot reach it — the solid above it is in the way. Exposure is what
/// `dir` cannot express, so the mask keeps, per column, the single `+z` face with the greatest
/// layer index k and drops every one beneath it. A column exposes a second wetted `+z` face only
/// where an OUTSIDE-connected void sits under solid; the reference plate's five channels are
/// sealed (VOID_INTERNAL) and therefore not wetted at all in flooded mode, so this predicate is a
/// measured IDENTITY on every committed golden (46/46 byte-identical across the change).
///
/// `dir` and the returned mask are parallel to `wetted`, like classifySubmerged. Still purely
/// geometric with respect to the pool: submergence is classifySubmerged's job, and the two masks
/// compose at the seam (and, since E12δ, at runFloodedPool's eligibility guard).
std::vector<uint8_t> classifyJetFootprint(int64_t nx, int64_t ny, double dx,
                                           const std::vector<int64_t>& wetted,
                                           const std::vector<int64_t>& dir,
                                           const cryo::FloodedJetTarget& target);

// --------------------------------------------------------------------------------------------
// index.ts — runFloodedPool
// --------------------------------------------------------------------------------------------

/// Outer-evaluation cap (bootstrap counts as evaluation 1). Mirrors FLOODED_MAX_OUTER.
inline constexpr int FLOODED_MAX_OUTER = 12;

/// E4/P3 M2: quasi-static level-from-charge outer-iteration cap (mirrors the web export).
inline constexpr int FLOODED_CHARGE_MAX_OUTER = 6;

struct FloodedArgs {
  /// PlateSimInput with `flooded` present (caller-checked).
  cryo::PlateSimInput input;
  VoxelGrid grid;
  /// Void classification from classifyVoids(grid) (mode passthrough).
  std::vector<uint8_t> cls;
  /// Boundary faces from collectBoundaryFaces(grid, cls, floodedPool → AllExceptBase).
  cryo::conduction::BoundaryFaces faces;
  cryo::SatTable table;
  /// Neumann loads built by the caller exactly as in the E0 path.
  std::vector<cryo::conduction::NeumannSource> neumann;
  /// Total applied load power, W (bootstrap flux guess).
  double appliedPower{0};
  /// E8/γ (D-E8γ-2): meshed-IHS slab layers below the plate (0 when no slab). The pool floods
  /// the PLATE, so the level datum (kminSolid scan) and the charge free-volume profile start at
  /// k = baseLayers, NOT 0 — the slab must not lower the level datum nor donate the socket gap to
  /// the free-volume inventory. baseLayers = 0 ⇒ byte-identical.
  int64_t baseLayers{0};
  /// Conduction parallel-for width (D-N5); 0 ⇒ the backend's default width. The flooded
  /// result is byte-identical regardless of this value.
  int threadCount{0};
  /// Conduction engine; null ⇒ a fresh CPU-f64 backend.
  cryo::conduction::ConductionBackend* backend{nullptr};
  /// Progress callback (no effect on solver math).
  std::function<void(std::optional<double>, const std::string&)> onProgress;
};

struct FloodedOutcome {
  bool ok{false};
  /// Final conduction solution (tol 1e-6, accepted robin set). Valid iff ok.
  cryo::conduction::ConductionSolution sol;
  /// Robin faces of the accepted iterate (for energy balance). Valid iff ok.
  std::vector<cryo::conduction::RobinFace> robin;
  /// Pool saturation temperature (fluid reference for Rjc), K. Valid iff ok.
  double Tsat{0};
  std::vector<cryo::SimWarning> warnings;
  /// E4/P3 M2 level-from-charge readouts. Present IFF the input carried
  /// flooded->chargeInverse AND the inverse reached a usable iterate; the caller copies it
  /// onto PlateSimResult.flooded (never set on the M1 user-set-level path — the P2
  /// byte-stability rule).
  std::optional<cryo::FloodedChargeResult> charge;
  /// D-V4-8: the accepted solve's peak-flux / Zuber-CHF ratio and whether that bound is ENFORCEABLE.
  /// NOT serialized onto PlateSimResult (the M1 flooded goldens are byte-frozen and carry no
  /// `flooded` field) — the caller (simulate.cpp) stashes it on PlateSimResult.solveForFloodedChf,
  /// which canonicalPlateResultJson does NOT write, for the solve-for orchestrator's CHF feasibility
  /// test. Valid iff ok (mirror of the web FloodedOutcome chfRatio/chfEvaluable, flooded/index.ts).
  double chfRatio{0};
  bool chfEvaluable{false};
  /// E12 (D-E12-1) jet diagnostics for the accepted solve, carried NEXT TO chfEvaluable and
  /// stashed alongside it on PlateSimResult::solveForFloodedChf. `jetChfApplied` is the
  /// HARD-DROP-class flag (false ⇒ no credit granted, chfRatio is against the plain Zuber
  /// ceiling everywhere and every byte matches the pre-E12 path). `jetChfMultiplier` is the
  /// applied multiplier — exactly 1 when not applied; `jetChfCapped` records that the 3.0 cap
  /// bound and `jetChfFloored` that the sub-unity floor bound, so the printed claim can be
  /// "capped at 3.0x Zuber" / "floored at 1.0x" rather than a correlation value the model did
  /// not use.
  bool jetChfApplied{false};
  double jetChfMultiplier{1};
  bool jetChfCapped{false};
  bool jetChfFloored{false};
  /// Set iff !ok — there is no solution to post-process (the caller returns an error result;
  /// floodedPool NEVER falls back to another wetted mode).
  std::string error;
};

/// Run the flooded pool-boiling closure. The caller (simulate.cpp) voxelizes, classifies
/// voids, collects faces, and builds the Neumann loads exactly as E0 does; this module owns
/// the Robin sets and the outer loop. The returned { sol, robin, Tsat } slot into the caller's
/// finalizeResult with Tsat as the fluid reference for Rjc — hCoolant/Tcoolant are unused in
/// this mode.
FloodedOutcome runFloodedPool(const FloodedArgs& args);

// --------------------------------------------------------------------------------------------
// warnings.ts — SimWarning factories (message strings PINNED, byte-copied from the web)
// --------------------------------------------------------------------------------------------

/// The requested flood level fell outside [0, 1] and was clamped.
cryo::SimWarning floodLevelClamped(double raw, double clamped);
/// Zero submerged faces AND adiabatic vapor space: nothing to solve (system singular).
cryo::SimWarning floodedNoWetted();
/// Zero submerged faces but floodVaporH > 0: single vapor-space convection solve.
cryo::SimWarning floodedNoSubmerged();
/// Outer CHT loop hit its cap; best-iterate fallback reported. The value is the wall-field
/// residual fNorm in kelvin (NOT a duty — Gate-P2 finding relabelled the template).
cryo::SimWarning floodedOuterNotConverged(double fNormK, int iterations);
/// The floodedPool saturation table could not be built (prep returned null).
cryo::SimWarning floodedTableMissing();
/// PlateSimInput.flooded is absent: the store could not resolve a pool source.
cryo::SimWarning floodedSourceMissing();
/// Peak submerged-face pool flux vs Zuber (1959) flat-plate CHF: 'warning' at ratio >= 0.7,
/// 'critical' at ratio >= 1.0 (severity picked from the ratio). Threshold check, not a
/// dryout prediction — the message says so.
///
/// E12 review B-1/C-1: the DENOMINATOR is the EFFECTIVE ceiling, so the sentence has to name it.
/// `jetApplied` false ⇒ the message is BYTE-IDENTICAL to the pre-E12 one ("% of Zuber CHF"), which
/// is what keeps every jet-absent golden and every jet-absent SHA-matrix leg frozen. `jetApplied`
/// true ⇒ it names the jet-informed ceiling and quotes `multiplier` — because on a capped jet run
/// the old sentence understated the fraction of the PLAIN pool limit by the full multiplier
/// (92.22 % printed where the rig sat at 276.7 % of Zuber).
///
/// E12ε F4: the arm is chosen by the EFFECTIVE state — `jetApplied && multiplier > 1`. A FLOORED
/// credit is applied at multiplier exactly 1.0, where the effective ceiling IS the plain Zuber
/// ceiling, so it takes the plain-Zuber arm. JET_CHF_FLOORED remains and is what discloses that a
/// jet was authored and bought nothing.
cryo::SimWarning floodedChfMargin(double ratio, bool jetApplied, double multiplier);
/// Pool state outside the Cooper (1984) fitted envelope (pr in [0.001, 0.9], M in [2, 200]
/// g/mol) — the pool-boiling h is extrapolated. Emitted once per solve.
cryo::SimWarning cooperRange();
/// E4/P3 M2: the evaporator's share of the commanded charge cannot even cover the vapor fill
/// (commandedKg − externalInventoryKg − V_total·ρ_g ≤ 0). Level pins to 0; the solve
/// CONTINUES — the P2 degenerate paths take over.
cryo::SimWarning floodedChargeInsufficient();
/// E4/P3 M2: even a full liquid column (L = 1) cannot hold the evaporator's share of the
/// commanded charge. Level pins to 1; the surplus liquid is NOT modeled.
cryo::SimWarning floodedOvercharged();
/// E4/P3 M2: the bbox-minus-solid z-profile volume disagrees with the cycle-side
/// volumes.evaporator by more than 25%. FACTORY-ONLY pin (web parity): PlateSimInput /
/// FloodedPoolSpec carry no cycle-side evaporator volume to compare against, so the runtime
/// NEVER emits this (compute-and-warn deferred until the input grows such a field).
cryo::SimWarning floodedVolumeMismatch();
/// E4/P3 M2: the quasi-static outer loop (level → P2 flooded solve → duty → void → level)
/// hit its iteration cap. The reported level is the best iterate (smallest Δlevel).
cryo::SimWarning floodedLevelNotConverged(int iterations, double deltaLevel);

// --- E12 jet-impingement effective CHF (D-E12-5/6). Emitted once per accepted solve, exactly
// where cooperRange is (so the charge loop's keep-the-accepted-iterate rule applies unchanged),
// and never on the vapor-only path where no CHF check runs at all. -------------------------

/// HARD-DROP class: the requested jet credit was WITHDRAWN and the ceiling is the plain Zuber
/// value everywhere. `reason` is the JetChfReason spelling (jetChf.hpp toString).
cryo::SimWarning jetChfDropped(const std::string& reason);
/// TRANSFER-WARN class, STANDING/DIRECTIONAL arm (E12ε F2). The confined→unconfined configuration
/// transfer fires on every applied correlation credit and has NO magnitude anywhere in the model:
/// [P2] §2.1 gives only the direction (confined rigs give the highest CHF), so the sentence gives
/// only the direction. It deliberately quotes no percentage. Never silenceable.
cryo::SimWarning jetChfConfigurationTransfer();
/// TRANSFER-WARN class, QUANTIFIED arm: the credit IS applied, but the evaluation sits outside the
/// fitted DATABASE, so the jet-informed ceiling carries the ±30–50 % correlation-transfer
/// uncertainty. `reasons` is the numeric-envelope reason list ONLY — configurationTransfer has its
/// own row above and must never be folded in here, because the band says nothing about it.
/// For this product's pool pressures the density-ratio term always fires, so this row is in
/// practice standing too — but for a reason that IS quantified.
cryo::SimWarning jetChfTransfer(const std::string& reasons);
/// The 3.0 cap bound on the CORRELATION path: the reported ceiling is THE CAP, not the
/// correlation value (`raw`).
cryo::SimWarning jetChfCapped(double raw);
/// The 3.0 cap bound on the OVERRIDE path (review C-3): a distinct sentence, because the old one
/// said "correlation gave 7.00x" about a number the user authored and the correlation never
/// produced. `authored` is the user's own pre-clamp chfMultiplier.
cryo::SimWarning jetChfOverrideCapped(double authored);
/// The sub-unity FLOOR bound on the CORRELATION path (review A-4): Eq. (9) asked for less than
/// 1.0 and the ceiling was held at the plain Zuber value inside the footprint. `raw` is that
/// sub-unity value — the exact mirror of jetChfCapped's disclosure.
cryo::SimWarning jetChfFloored(double raw);
/// The sub-unity FLOOR bound on the OVERRIDE path — same split as jetChfOverrideCapped.
cryo::SimWarning jetChfOverrideFloored(double authored);
/// The labeled chfMultiplier escape hatch is in force (the correlation was not evaluated).
/// `authored` is the user's own value, NOT the clamped one (review C-3).
cryo::SimWarning jetChfOverride(double authored);

}  // namespace cryo::plate
