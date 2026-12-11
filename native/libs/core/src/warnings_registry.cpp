// ============================================================================================
// warnings_registry.cpp — the (code -> severities) table. Every entry below is anchored to a
// TS emission site (file:line at the time of N1.1); comments carry the source so a reviewer
// can line-lock the byte-match. See warnings_registry.hpp for the multi-severity rationale.
// ============================================================================================
#include "warnings_registry.hpp"

namespace cryo {

namespace {
using S = WarningSeverity;
const S kInfo = S::Info;
const S kWarn = S::Warning;
const S kCrit = S::Critical;
}  // namespace

const std::vector<WarningRegistryEntry>& warningsRegistry() {
  static const std::vector<WarningRegistryEntry> kRegistry = {
      // ---- cycle solver: cycle/warnings.ts ----
      {"HIGH_DISCHARGE_TEMP", {kWarn, kCrit}, "cycle/warnings.ts"},   // >110C warn / >135C crit
      {"HIGH_PRESSURE_RATIO", {kWarn, kCrit}, "cycle/warnings.ts"},   // >10 warn / >16 crit
      {"SUBATMOSPHERIC_EVAP", {kInfo}, "cycle/warnings.ts"},
      {"LOOP_DEEP_VACUUM", {kWarn}, "cycle/warnings.ts"},              // D-V6-4: Pe < ~0.5 atm
      {"COMPRESSOR_TURNDOWN_CLAMPED", {kWarn}, "cycle/warnings.ts"},   // D-V6-4: etaVolEff at 0.05 floor
      {"NEAR_CRITICAL_COND", {kWarn}, "cycle/warnings.ts"},
      {"CAPTUBE_APPROX", {kInfo}, "cycle/warnings.ts"},
      {"NEGATIVE_SUPERHEAT_LIMIT", {kWarn}, "cycle/warnings.ts"},
      {"HIGH_SUPERHEAT_LIMIT", {kWarn}, "cycle/warnings.ts"},
      {"SUCTION_DP_EXCESSIVE", {kCrit}, "cycle/warnings.ts"},
      {"LIQUID_LINE_FLASH", {kWarn}, "cycle/warnings.ts"},
      {"TWO_PHASE_DP_APPROX", {kInfo}, "cycle/warnings.ts"},
      {"LINE_VISCOSITY_FALLBACK", {kInfo}, "cycle/warnings.ts"},

      // ---- cycle solver: cycle/report.ts + cycle/cascade.ts ----
      {"NO_CONVERGENCE", {kCrit}, "cycle/report.ts"},        // report.ts:326,371; plate/index.ts:375
      {"LOOSE_CONVERGENCE", {kWarn}, "cycle/report.ts"},     // report.ts:329
      {"CASCADE_DT_INVERTED", {kWarn}, "cycle/cascade.ts"},  // cascade.ts:232

      // ---- cycle top-level failure results: cycle/index.ts → report.ts errorResult() ----
      // errorResult() emits a single critical warning carrying the failure code.
      {"INVALID_SPEC", {kCrit}, "cycle/index.ts"},     // index.ts:27 (spec validation failure)
      {"PROPS_ERROR", {kCrit}, "cycle/index.ts"},      // index.ts:38 (PropsError → ok=false)
      {"INTERNAL_ERROR", {kCrit}, "cycle/index.ts"},   // index.ts:38 (unexpected throw → ok=false)

      // ---- cycle env: cycle/env.ts (frost vs condensation, both warning) ----
      {"FROST_RISK", {kWarn}, "cycle/env.ts"},         // env.ts:57 (frost branch)
      {"CONDENSATION_RISK", {kWarn}, "cycle/env.ts"},  // env.ts:57 (condensation branch)

      // ---- plate voxelize: plate/voxelize.ts ----
      {"GRID_TOO_LARGE", {kCrit}, "plate/voxelize.ts"},         // voxelize.ts:87
      {"GRID_CAP_UNSUPPORTED", {kCrit}, "plate/voxelize.ts"},   // D-V4-2 cap > MAX_STRUCTURAL_CELLS
      {"MESH_PARITY", {kWarn}, "plate/voxelize.ts"},            // voxelize.ts:269
      {"TOO_MANY_SOLID_CELLS", {kCrit}, "plate/voxelize.ts"},   // voxelize.ts:279
      {"HOST_MEMORY_EXCEEDED", {kCrit},
       "native: plate/simulate_prep.hpp, apps/cryostudio/solver_thread.cpp"},  // E19 no-cap: run needs more memory than the machine gives one run

      // ---- plate BC / loads / solve: plate/index.ts ----
      {"ENERGY_IMBALANCE", {kWarn}, "plate/index.ts"},        // index.ts:140
      {"POWER_DROPPED", {kInfo}, "plate/index.ts"},           // index.ts:148
      {"EMPTY_MESH", {kCrit}, "plate/index.ts"},              // index.ts:184
      {"BAD_COOLANT_BC", {kCrit}, "plate/index.ts"},          // index.ts:189
      {"NO_SOLID_VOXELS", {kCrit}, "plate/index.ts"},         // index.ts:204
      {"PLATE_NOT_WETTED", {kCrit}, "plate/index.ts"},        // index.ts:220
      {"AMBIENT_BC_INCOMPLETE", {kInfo}, "plate/index.ts"},   // index.ts:243
      {"BAD_LOAD_RECT", {kWarn}, "plate/index.ts"},           // index.ts:263
      {"LOAD_OUTSIDE_PLATE", {kWarn}, "plate/index.ts"},      // index.ts:273
      {"BAD_CONTACT_RESISTANCE", {kWarn}, "plate/index.ts"},  // E5/α invalid R″, ignored
      {"NO_LOAD", {kInfo}, "plate/index.ts"},                 // index.ts:290
      {"CHANNEL_TABLE_MISSING", {kCrit}, "plate/index.ts"},   // index.ts:336 + worker/channelsPrep.ts:78
      {"ISOLATED_SOLID", {kWarn}, "plate/index.ts"},          // index.ts:363

      // ---- E5γ solve-for-power (D-E5-6): plate/index.ts orchestrator ----
      {"SOLVEFOR_BAD_SOURCE", {kCrit}, "plate/index.ts"},         // label matches != 1 rect / invalid limit
      {"SOLVEFOR_LIMIT_UNREACHABLE", {kWarn}, "plate/index.ts"},  // Tj(0) > limit ⇒ allowable power 0
      {"SOLVEFOR_NOT_CONVERGED", {kWarn}, "plate/index.ts"},      // non-finite probe / bracket or iteration cap
      {"SOLVEFOR_BURNOUT_UNBOUNDED", {kWarn}, "plate/index.ts + coupled/index.ts"},  // D-V4-8: qCHF unavailable ⇒ Tj-only fallback
      {"SOLVEFOR_LOOP_LIMITED", {kWarn}, "coupled/index.ts"},     // D-V5-4: bindingConstraint == 'loop'
      {"LOOP_CAPACITY_EXCEEDED", {kCrit}, "coupled/index.ts"},    // D-V6-3: coupled-forward refusal (ok:false)

      // ---- E8α meshed IHS (D-E8-1..4): plate/ihs/warnings.ts ----
      // Cardinalities: PARTIAL_OVERLAP once/offending source (refuses); TIM_SPLIT_IGNORED
      // once/offending source; THIN_GRID once/solve (non-refusing). D-E8γ-3: the D-E8-2
      // IHS_WETTED_MODE_UNSUPPORTED row is RETIRED (all four wetted modes now support a slab).
      {"IHS_PARTIAL_OVERLAP", {kCrit}, "plate/ihs/warnings.ts"},          // source straddles slab edge; refuse
      {"IHS_TIM_SPLIT_IGNORED", {kWarn}, "plate/ihs/warnings.ts"},        // split TIMs / lumped R″ mismatch placement
      {"IHS_THIN_GRID", {kWarn}, "plate/ihs/warnings.ts"},               // slab < 2 voxel layers

      // ---- E18 / spec 2C thin-feature check (D-E18-4): native thin_features.cpp (native-only) ----
      // Once per result, like IHS_THIN_GRID. Measured on the plate mesh; LOST = the grid dropped
      // (or filled) a feature under 2 cells across, UNRESOLVED = it survives with fewer than 2.
      {"THIN_FEATURE_LOST", {kWarn}, "native thin_features.cpp"},          // t + tol < 2h, wrong occupancy
      {"THIN_FEATURE_UNRESOLVED", {kWarn}, "native thin_features.cpp"},    // t + tol < 2h, feature survives
      {"THIN_FEATURE_CHECK_SKIPPED", {kInfo}, "native thin_features.cpp"}, // triangle-test budget spent

      // ---- E13/P0 source bodies (D-E13-1..5): native simulate_prep.hpp (native-only) ----
      // MODE_UNSUPPORTED / RECT_OVERLAP refuse the solve; the rest are once per offending body.
      {"SOURCE_BODY_MODE_UNSUPPORTED", {kCrit}, "native simulate_prep.hpp"},  // bodies + IHS/channels/TEC/solve-for/flooded/bath
      {"SOURCE_BODY_RECT_OVERLAP", {kCrit}, "native simulate_prep.hpp"},      // a rect over a body footprint; refuse
      {"BAD_SOURCE_BODY", {kWarn}, "native simulate_prep.hpp"},               // invalid geometry/power; body skipped
      {"SOURCE_BODY_OUTSIDE_PLATE", {kWarn}, "native simulate_prep.hpp"},     // no plate above the footprint; power dropped
      {"SOURCE_BODY_MATING_NONPLANAR", {kWarn}, "native simulate_prep.hpp"},  // recessed/stepped underside (P0); power dropped
      {"SOURCE_BODY_OVERLAP", {kWarn}, "native simulate_prep.hpp"},           // overlaps an earlier body; power dropped
      {"SOURCE_BODY_TOO_THIN", {kWarn}, "native simulate_prep.hpp"},          // body < 2 voxel layers (non-refusing)
      {"SOURCE_BODY_INTERFACE_IGNORED", {kInfo}, "native simulate_prep.hpp"}, // interfaces[] entry unmatched/invalid/duplicate
      {"SOURCE_BODY_MATERIAL_INVALID", {kWarn}, "native simulate_prep.hpp"},  // E13/P1: body material k invalid; plate k used
      {"SOURCE_BODY_TIM_IGNORED", {kWarn}, "native simulate_prep.hpp"},       // E13/P1: TIM layer half-specified or invalid

      // ---- E14 3-D load placement (D-E14-3..24): native simulate_prep.hpp / faces.cpp ----
      {"SOURCE_BODY_REGION_OVERLAP", {kCrit}, "native simulate_prep.hpp"},        // two regions claim one cell; refuse
      {"SOURCE_BODY_REGION_OVERSUBSCRIBED", {kCrit}, "native simulate_prep.hpp"}, // Sigma region power > body power; refuse
      {"SOURCE_BODY_REGION_EMPTY", {kWarn}, "native simulate_prep.hpp"},          // region finer than a voxel; power dropped
      {"BAD_HEAT_REGION", {kWarn}, "native simulate_prep.hpp"},                   // non-finite/non-positive region geometry; skipped
      {"SOURCE_BODY_COMPONENT_UNRESOLVED", {kWarn}, "native simulate_prep.hpp"},  // component index names no imported component
      {"SOURCE_BODY_COMPONENT_NOT_ADJACENT", {kCrit}, "native simulate_prep.hpp"},// a component voxel island is not face-adjacent to the plate; refuse
      {"SOURCE_BODY_COMPONENT_OUTSIDE_GRID", {kCrit}, "native simulate_prep.hpp"},// lateral extension would retranslate plate-local coordinates
      {"SOURCE_BODY_COMPONENT_EMPTY", {kCrit}, "native simulate_prep.hpp"},       // component rasterizes to no voxel at this dx; refuse
      {"SOURCE_BODY_COMPONENT_INTERSECTS_PLATE", {kCrit}, "native simulate_prep.hpp"}, // component claims plate voxels (CAD interference); refuse
      {"LOAD_FACE_UNSUPPORTED", {kCrit}, "native simulate_prep.hpp"},             // a side load on an analytic box body / IHS slab face
      {"LOAD_FACE_NON_PLANAR", {kInfo}, "native faces.cpp"},                      // the landed cells follow a per-column skyline
      {"LOAD_FACE_UNWETTED", {kInfo}, "native simulate_prep.hpp"},                // a loaded face stopped being a cooled face
      {"LOAD_FOOTPRINT_QUANTIZED", {kWarn}, "native simulate_prep.hpp"},          // |landed - authored| / authored > 5 %
      {"GRID_CAP_EXCEEDED_AFTER_AUGMENT", {kCrit}, "native voxelize.cpp"},        // augmentation crossed a cell cap; refuse

      // ---- E13/P2 loops of plates (D-E13-13..16): native plate_loop.cpp (native-only) ----
      {"LOOP_SPEC_INVALID", {kCrit}, "native plate_loop.cpp"},              // no branches / empty branch / bad ids / non-finite inlet; refuse
      {"LOOP_TABLE_MISSING", {kCrit}, "native plate_loop.cpp"},             // the phase's property table absent or empty; refuse
      {"LOOP_STATION_UNSUPPORTED", {kCrit}, "native plate_loop.cpp"},       // flooded/bath/solve-for station; refuse (the bodies+channels arm was lifted with E14/M0)
      {"LOOP_STATION_FAILED", {kCrit}, "native plate_loop.cpp"},            // a station solve returned ok=false (or no channels block)
      {"LOOP_SPLIT_NOT_CONVERGED", {kWarn}, "native plate_loop.cpp"},       // branch split hit the cap; last iterate stands
      {"LOOP_LEDINEGG_RISK", {kWarn}, "native plate_loop.cpp"},             // a STRICTLY negative branch ΔP–ṁ slope was seen
      {"LOOP_FLOW_MALDISTRIBUTION", {kInfo, kWarn}, "native plate_loop.cpp"}, // max/min branch ṁ > 1.5 info / > 2.0 warn
      {"LOOP_SPLIT_NO_HYDRAULICS", {kInfo}, "native plate_loop.cpp"},       // every branch ΔP == 0 (all-E0 manifold): equal split kept
      {"LOOP_TABLE_RANGE", {kWarn}, "native plate_loop.cpp"},               // a table clamp fired while resolving a coolant state
      {"LOOP_STATION_AMBIENT_BOOKED", {kInfo}, "native plate_loop.cpp"},    // E0 station with an ambient BC: ambient loss booked to the coolant
      {"LOOP_STATION_DUTY_REVISED", {kInfo}, "native plate_loop.cpp"},      // E0 station applied power ≠ authored (dropped/excluded power)
      {"LOOP_STATION_ENTHALPY_MISMATCH", {kInfo}, "native plate_loop.cpp"}, // channels mixedExitEnthalpy vs h_in + duty/ṁ beyond 1 % duty
      {"LOOP_STATION_FLUID_OVERRIDDEN", {kInfo}, "native plate_loop.cpp"},  // station channels named another fluid/phase; loop fluid wins
      {"LOOP_EXIT_SUPERHEATED", {kInfo}, "native plate_loop.cpp"},          // a two-phase station leaves with x ≥ 1

      // ---- E1 channel geometry / labeling: plate/channels/label.ts ----
      {"CHANNEL_PORT_LEAK", {kCrit}, "plate/channels/label.ts"},       // label.ts:292
      {"CHANNEL_PORT_SNAPPED", {kInfo}, "plate/channels/label.ts"},    // label.ts:382
      {"CHANNEL_PORT_UNMATCHED", {kCrit}, "plate/channels/label.ts"},  // label.ts:396,403
      {"CHANNEL_UNFED", {kWarn}, "plate/channels/label.ts"},           // label.ts:438

      // ---- E1 saturation table: plate/channels/satTable.ts ----
      // critical (read fail / empty range / <8 points) OR warning (>10% dropped)
      {"CHANNEL_PROPS_RANGE", {kWarn, kCrit}, "plate/channels/satTable.ts"},  // satTable.ts:152,173,266,278

      // ---- E1 two-phase channel march: plate/channels/warnings.ts ----
      {"DRYOUT_RISK", {kWarn, kCrit}, "plate/channels/warnings.ts"},          // warnings.ts:58,67 exit/interior
      {"LEDINEGG_RISK", {kWarn}, "plate/channels/warnings.ts"},               // warnings.ts:84
      {"FLOW_MALDISTRIBUTION", {kInfo, kWarn}, "plate/channels/warnings.ts"}, // warnings.ts:99 (>1.5 info / >2.0 warn)
      {"CHANNEL_SPLIT_NOT_CONVERGED", {kWarn}, "plate/channels/warnings.ts"}, // warnings.ts:110
      {"CHANNEL_OUTER_NOT_CONVERGED", {kWarn}, "plate/channels/warnings.ts"}, // warnings.ts:123
      {"CHANNEL_MARCH_PRESSURE_FLOOR", {kCrit}, "plate/channels/warnings.ts"},// warnings.ts:139
      {"PROPS_TABLE_CLAMP", {kInfo}, "plate/channels/warnings.ts"},           // warnings.ts:151
      {"CORRELATION_RANGE", {kInfo}, "plate/channels/warnings.ts"},           // warnings.ts:164
      {"CHANNEL_RESOLUTION_LOW", {kWarn}, "plate/channels/warnings.ts"},      // warnings.ts:179
      {"CHANNEL_TOPOLOGY_BRANCHED", {kInfo}, "plate/channels/warnings.ts"},   // warnings.ts:194
      {"KANDLIKAR_FFL_FALLBACK", {kInfo}, "plate/channels/warnings.ts"},      // warnings.ts:203

      // ---- E1 channel hard-failure codes: plate/channels/couple.ts fatal() (all critical) ----
      {"CHANNEL_SPEC_INVALID", {kCrit}, "plate/channels/couple.ts"},        // couple.ts:167,183
      {"CHANNEL_MODE_UNSUPPORTED", {kCrit}, "plate/channels/couple.ts"},    // couple.ts:172
      {"CHANNEL_NONE_FED", {kCrit}, "plate/channels/couple.ts"},            // couple.ts:200
      {"CHANNEL_CONDUCTION_FAILED", {kCrit}, "plate/channels/couple.ts"},   // couple.ts:447

      // ---- E4/P2 flooded pool boiling: plate/flooded/warnings.ts ----
      {"FLOOD_LEVEL_CLAMPED", {kWarn}, "plate/flooded/warnings.ts"},          // warnings.ts:34
      {"FLOODED_NO_WETTED", {kCrit}, "plate/flooded/warnings.ts"},            // warnings.ts:47
      {"FLOODED_NO_SUBMERGED", {kWarn}, "plate/flooded/warnings.ts"},         // warnings.ts:61
      {"FLOODED_OUTER_NOT_CONVERGED", {kWarn}, "plate/flooded/warnings.ts"},  // warnings.ts:75
      {"FLOODED_TABLE_MISSING", {kCrit}, "plate/flooded/warnings.ts"},        // warnings.ts:87
      {"FLOODED_SOURCE_MISSING", {kCrit}, "plate/flooded/warnings.ts"},       // warnings.ts:96
      {"FLOODED_CHF_MARGIN", {kWarn, kCrit}, "plate/flooded/warnings.ts"},    // warnings.ts:106 (>=0.7 warn / >=1.0 crit)
      {"COOPER_RANGE", {kInfo}, "plate/flooded/warnings.ts"},                 // warnings.ts:122

      // ---- E4/P3 M2 level-from-charge: plate/flooded/warnings.ts ----
      {"FLOODED_CHARGE_INSUFFICIENT", {kCrit}, "plate/flooded/warnings.ts"},  // warnings.ts:128
      {"FLOODED_OVERCHARGED", {kWarn}, "plate/flooded/warnings.ts"},          // warnings.ts:142
      {"FLOODED_VOLUME_MISMATCH", {kInfo}, "plate/flooded/warnings.ts"},      // warnings.ts:158 (factory-only pin)
      {"FLOODED_LEVEL_NOT_CONVERGED", {kWarn}, "plate/flooded/warnings.ts"},  // warnings.ts:172

      // ---- E12 jet-impingement effective CHF (D-E12-5/6): plate/flooded/warnings.ts ----
      // Two-class envelope semantics: DROPPED withdraws the credit (a requested feature did not
      // apply ⇒ warning), TRANSFER applies it with disclosed correlation-transfer uncertainty
      // (the COOPER_RANGE precedent for "outside the fitted envelope" ⇒ info, and it fires on
      // essentially every jet-enabled run at this product's pool pressures — by design).
      // CAPPED/FLOORED/OVERRIDE are advisories on an applied credit. Cardinalities: at most one
      // of each per accepted solve, emitted at the cooperRange emission point. FLOORED is the
      // cap's mirror (review A-4): the sub-unity clamp is load-bearing over more of the declared
      // envelope than the cap is, and gets the same disclosure row.
      {"JET_CHF_DROPPED", {kWarn}, "plate/flooded/warnings.ts"},    // hard-drop class
      {"JET_CHF_TRANSFER", {kInfo}, "plate/flooded/warnings.ts"},   // transfer-warn class
      {"JET_CHF_CAPPED", {kInfo}, "plate/flooded/warnings.ts"},     // the 3.0 cap bound
      {"JET_CHF_FLOORED", {kInfo}, "plate/flooded/warnings.ts"},    // the 1.0 floor bound
      {"JET_CHF_OVERRIDE", {kInfo}, "plate/flooded/warnings.ts"},   // labeled chfMultiplier

      // ---- E12γ (R1/R2) from-cycle jet drive: coupled/index.ts ----
      // The resolution disclosure, and the ONLY surface the resolved numbers have — R2 requires
      // them user-visible WITHOUT a result-schema change, and a warning is what costs nothing.
      // INFO because nothing went wrong: this reports a DERIVED quantity actually used
      // (mdot·(1−x_in)·CR/rhoF, and the U_n it implies), the COOPER_RANGE / JET_CHF_TRANSFER
      // precedent for "here is what the solve really ran on". Cardinality: at most one per
      // RETURNED result — each of the three coupled carryJetSpec sites appends it to its own
      // solve's result, and every returned result comes from exactly one of them (finish()'s
      // replay cache serves the accepted probe, which already carries its own). A run whose jet
      // drive is NOT from-cycle, or whose resolution was refused, emits nothing here — the
      // refusal surfaces as the plate's JET_CHF_DROPPED instead — naming circulationRatioOutOfRange
      // when the CR is out of contract, fromCycleUnresolved otherwise (E12δ, #60 AC-3).
      //
      // E12δ (#57's coupled half): the row's SEVERITY and CARDINALITY are unchanged, and so is the
      // code. What moved is the human text: when the plate landing granted no jet credit the
      // sentence carries the landing's verdict, so a resolved drive is never published as a granted
      // ceiling. The (code, severity) parity multiset this registry gates is therefore untouched.
      {"JET_FLOW_FROM_CYCLE", {kInfo}, "coupled/index.ts"},

      // ---- E7α bath family (LN2 pot / dry-ice bath): plate/bath/warnings.ts ----
      // Code SET frozen at α.0 (D-E7-7). Severities pinned here; emission sites land across
      // α.0 (dispatch), α.1 (solve), α.2 (outputs/decoration).
      {"BATH_NO_INTERIOR_VOID", {kCrit}, "plate/bath/warnings.ts"},   // D-E7-18 no enclosed cavity
      {"BATH_SOURCE_MISSING", {kCrit}, "plate/bath/warnings.ts"},     // input.bath unresolved
      {"BATH_TABLE_MISSING", {kCrit}, "plate/bath/warnings.ts"},      // nucleatePool SatTable unavailable
      {"BATH_EMPTY", {kCrit}, "plate/bath/warnings.ts"},             // zero/negative pour, level 0 (D-E7-3)
      {"BATH_POURED_AMBIGUOUS", {kInfo}, "plate/bath/warnings.ts"},   // both volume+mass (D-E7-3a)
      {"BATH_OVERFILLED", {kWarn}, "plate/bath/warnings.ts"},         // pour > interior free volume, level 1
      {"BATH_NO_SUBMERGED", {kCrit}, "plate/bath/warnings.ts"},       // no submerged face, adiabatic vapor
      {"BATH_OUTER_NOT_CONVERGED", {kWarn}, "plate/bath/warnings.ts"}, // outer CHT cap hit, best iterate
      {"BATH_CHF_MARGIN", {kWarn, kCrit}, "plate/bath/warnings.ts"},  // >=0.7 warn / >=1.0 crit (LN2)
      {"BATH_FILM_BOILING_RISK", {kWarn}, "plate/bath/warnings.ts"},  // peak superheat past nucleate validity
      {"BATH_OPEN_ATMOSPHERE", {kInfo}, "plate/bath/warnings.ts"},    // LN2 open-atmosphere caveat
      {"BATH_SLURRY_UNCERTAINTY", {kInfo}, "plate/bath/warnings.ts"}, // dry-ice slurry caveat
      {"BATH_IPA_PROPS_RANGE", {kInfo}, "plate/bath/warnings.ts"},    // film-T outside IPA table band

      // ---- E7ε loop discriminant + pressure semantics + fluid floors: plate/bath/warnings.ts ----
      // Extends the α set (D-E7-22/23/24 rev). Emission sites land at ε.1 (matrix in outputs.ts +
      // floor/loop refusals in couple.ts). Severities pinned here.
      {"BATH_CONDENSER_ASSUMED", {kInfo}, "plate/bath/warnings.ts"},  // closed loop: ideal condenser (D-E7-22)
      {"BATH_SUBAMBIENT_PUMPED", {kInfo}, "plate/bath/warnings.ts"},  // open + P < 95 kPa: sealed pumped pot
      {"BATH_PRESSURIZED", {kInfo}, "plate/bath/warnings.ts"},        // open + P > 110 kPa: pressurized vessel
      {"BATH_LOOP_INVALID", {kCrit}, "plate/bath/warnings.ts"},       // closed + naturalConvection: refuse
      {"BATH_LOWPR_COOPER", {kWarn}, "plate/bath/warnings.ts"},       // pr < COOPER_PR_FLOOR: extrapolated
      {"BATH_BELOW_FLUID_FLOOR", {kCrit}, "plate/bath/warnings.ts"},  // P < fluid triple/band floor: refuse
      {"BATH_NEAR_FLUID_FLOOR", {kInfo}, "plate/bath/warnings.ts"},   // P within margin of the floor: caveat

      // ---- E7β single-phase waterblock: plate/channels/singlePhase/warnings.ts ----
      // Code SET frozen at β.0 (D-E7-10). LEDINEGG_RISK is DROPPED on this path (review physics#9);
      // FLOW_MALDISTRIBUTION / CHANNEL_SPLIT_NOT_CONVERGED / CHANNEL_OUTER_NOT_CONVERGED are reused.
      {"SP_PROPS_RANGE", {kCrit}, "plate/channels/singlePhase/warnings.ts"},    // LiquidPropTable build fail → uniform-h fallback
      {"SP_BOILING_ONSET", {kWarn}, "plate/channels/singlePhase/warnings.ts"},  // local T_w > Tsat(P): coolant boiling
      {"SP_HIGH_EXIT_DT", {kInfo}, "plate/channels/singlePhase/warnings.ts"},   // exit ΔT a large fraction of subcooling
      // E18 2D.8 ([F] ruling 44, D-E18-6): native-only. A connected channel whose section between
      // the ports holds N > 1 parallel legs; shape per leg, equal split, header losses not modelled.
      {"SP_PARALLEL_LEGS", {kInfo}, "native singlePhase/warnings.cpp"},         // N > 1 legs, not branched

      // ---- E7γ TEC (Peltier) stage: plate/tec/warnings.ts ----
      // Code SET frozen at γ.0 (D-E7-14), extended by one post-γ-review (D-E7-14 rev.):
      // TEC_UNSUPPORTED_MODE (BLOCKER 1). Severities pinned here.
      {"TEC_OVERCURRENT", {kWarn}, "plate/tec/warnings.ts"},              // I > Imax (D-E7-14)
      {"TEC_DELTA_T_EXCEEDED", {kWarn, kCrit}, "plate/tec/warnings.ts"},  // near/at ΔTmax by margin
      {"TEC_NO_COOLING", {kWarn}, "plate/tec/warnings.ts"},              // lift Th-Tc <= 0, over-driven
      {"TEC_THERMAL_RUNAWAY", {kCrit}, "plate/tec/warnings.ts"},         // 1 - A*C <= 0 (D-E7-20)
      {"TEC_DATASHEET_INCONSISTENT", {kInfo}, "plate/tec/warnings.ts"},  // qMax cross-check (D-E7-12)
      {"TEC_NOT_CONVERGED", {kWarn}, "plate/tec/warnings.ts"},           // folded base-loop cap hit
      {"TEC_UNSUPPORTED_MODE", {kCrit}, "plate/tec/warnings.ts"},

      // ---- E7ζ supercritical sCO2 channels: plate/channels/supercritical/warnings.ts ----
      // Code SET frozen at ζ.0 (D-E7-28/29). SC_EXPERIMENTAL is ALWAYS on a supercritical-solved
      // result and NEVER on the SC_SUBCRITICAL_PRESSURE refusal (present-IFF-solve-produced-result).
      {"SC_EXPERIMENTAL", {kInfo}, "plate/channels/supercritical/warnings.ts"},          // the EXPERIMENTAL badge
      {"SC_SUBCRITICAL_PRESSURE", {kCrit}, "plate/channels/supercritical/warnings.ts"},  // P <= Pcrit refusal
      {"SC_DETERIORATION_RISK", {kWarn}, "plate/channels/supercritical/warnings.ts"},    // SBO > 5.126e-4 (Zhu 2019)
      {"SC_PSEUDOCRITICAL_CROSSED", {kInfo}, "plate/channels/supercritical/warnings.ts"}, // bulk T crossed Tpc
      {"SC_PROPS_RANGE", {kCrit, kInfo}, "plate/channels/supercritical/warnings.ts"},    // build fail (crit) / clamp (info)
      {"SC_LOW_RE", {kInfo}, "plate/channels/supercritical/warnings.ts"},                // Re_b < 4000 laminar fallback

      // ---- E9α transient orchestrator (D-E9-2 module B): NATIVE-ONLY, no TS emission site —
      // the anchor is native/libs/plate/src/transient.cpp. These codes never appear in a
      // cross-engine parity case (the module is native-only BY DESIGN; the mirrored surface is
      // the D-E9-3 primitive underneath). Registered here so the code set stays single-sourced.
      {"TRANSIENT_BAD_SPEC", {kCrit}, "native transient.cpp"},            // duration/dtMax/caps invalid: refuse
      {"TRANSIENT_BAD_PROFILE", {kCrit}, "native transient.cpp"},         // malformed bound PWL: refuse (fail closed)
      {"TRANSIENT_UNSUPPORTED_MODE", {kCrit}, "native transient.cpp"},
      {"TRANSIENT_WATER_QUASISTEADY", {kInfo}, "native transient.cpp"},
      {"TRANSIENT_MATERIAL_INCAPABLE", {kCrit}, "native transient.cpp"},  // material lacks density/cp (D-E9-6): refuse
      {"TRANSIENT_STEP_LIMIT", {kCrit}, "native transient.cpp"},          // maxSteps / maxStepCellProduct ceiling: refuse
      {"TRANSIENT_STEP_FAILED", {kCrit}, "native transient.cpp"},         // seed or mid-march solve failure: abort/partial
      {"TRANSIENT_PROFILE_UNMATCHED", {kWarn}, "native transient.cpp"},   // profile label matches != 1 source: binding ignored
      {"TRANSIENT_SOLVEFOR_IGNORED", {kInfo}, "native transient.cpp"},    // solveFor on a transient input: forward march only
      {"TRANSIENT_CHF_APPROX", {kInfo}, "native transient.cpp"},          // frozen-pool chfRatio series honesty badge (D-E9-9)
      {"TRANSIENT_CP_CONSTANT", {kInfo}, "native transient.cpp"},         // 300 K constant-cp honesty badge: timeToLimit reads LATE/optimistic below ~250 K (F-4)
      {"TRANSIENT_CSV_MALFORMED", {kCrit}, "native transient.cpp"},       // CSV compile refusal
      {"TRANSIENT_CSV_CLAMPED", {kWarn}, "native transient.cpp"},         // negative CSV powers clamped to 0
      // E9/β dynamic pool (D-E9β-1..10):
      {"TRANSIENT_POOL_RISING", {kWarn}, "native transient.cpp"},         // window duty > stage-1 capacity x: no equilibrium, pool must climb (honesty anchor)
      {"TRANSIENT_POOL_NO_CYCLE", {kInfo}, "native transient.cpp"},       // dynamic pool without an attached cycle: sealed-vessel semantics (Q_pump = 0)
      {"TRANSIENT_POOL_RANGE", {kCrit}, "native transient.cpp"},          // pool state left the SatTable span / update ill-conditioned: abort, partial (fail closed)
      {"TRANSIENT_POOL_DRYOUT", {kCrit}, "native transient.cpp"},         // liquid inventory exhausted: film/transition regime is γ — abort, partial
      {"TRANSIENT_PROFILE_INERT", {kWarn}, "native transient.cpp"},       // profile bound to a LOAD_OUTSIDE_PLATE-dropped source: silently inert no more (N-6)
      {"TRANSIENT_POOL_STABILIZED", {kWarn}, "native transient.cpp"},     // F-1: |energy defect| > 25% of ∫|Q_net| — pool series is quasi-static tracking, books open
      {"TRANSIENT_POOL_SLEW_LIMITED", {kWarn}, "native transient.cpp"},   // F-5: the 10%/window slew clamp engaged (count in message) — rate-limited windows, not physics
      // E9/γ (D-E9γ-1): the EXPERIMENTAL badge — always on a γ march's result (the
      // SC_EXPERIMENTAL pattern), absent on spec/mode refusals and on every non-γ march.
      {"TRANSIENT_GAMMA_EXPERIMENTAL", {kInfo}, "native transient.cpp"},  // γ film-boiling switch + reduced-order loop dynamics: research-grade

      // ---- cap-tube suction-line HX badge: NATIVE-ONLY, no TS emission site — the anchor is
      // native/libs/cycle/src/warnings.cpp. lengthHX is a native-only ExpansionCapTube field
      // (open-core exception: the web engine has no such field, per captube.hpp's header
      // comment); the code never appears in a cross-engine parity case because the web engine
      // can never set it BY DESIGN. Registered here so the code set stays single-sourced.
      // α (D-E10-1/5): the term is now MODELED — a single-constant ε-NTU closure — rather than
      // inert. β (amendment B1): UA′ is EFFECTIVENESS-ANCHORED (flow-side identification is
      // ill-posed under A2) and gate-pinned by --check-slhx-validation. RP-948 source access
      // unblocked the γ recalibration lane on 2026-07-30; the shipped value remains unchanged
      // pending fit/holdout qualification. The badge stays because the magnitude remains
      // correlation-grade. Still native-only, still parity-exempt.
      {"CAPTUBE_HX_APPROX", {kInfo}, "native cycle/warnings.cpp"},  // lengthHX > 0: modeled via ε-NTU, UA′ effectiveness-anchored (B1; see captube.hpp)
      // γ (recorded α limit (b)): REVERSE transfer cooled the compressor inlet below the dew
      // line — detection only, never a floor (the A1 kink lesson); wet suction is a real
      // machine risk so this one is a Warning, not Info. Native-only, parity-exempt.
      {"SUCTION_WET_VAPOR", {kWarn}, "native cycle/warnings.cpp"},  // slhxActive && h1 < hdew(P1) after reverse eps-NTU transfer

      // ---- E15/M0 coolant fluid source (D-E15-2/3): NATIVE-ONLY, no TS emission site — the
      // anchors are native/libs/props/src/coolant_table.cpp (the builder's refusals/clips) and
      // native/apps/cryostudio/solver_thread.cpp (the prep-owned remap + the inlet freeze check).
      // Reachable ONLY from an authored `channels.fluid` / `loop.fluid` object; the implicit Water
      // default emits none of them (absent ⇒ byte-identical). The two FREEZE codes are registered
      // here at M0 (D-E15-3 names them for the M1 loop guard; BELOW_FREEZE already fires at the
      // single-phase prep when the inlet sits at or below the table's freezing point).
      {"E16_DISCRETIZATION_INVALID", {kCrit}, "native discretization validation"},
      {"E16_ADAPTIVE_FIXED_MESH", {kInfo}, "native coupled fixed-mesh runtime cache"},
      {"E16_ADAPTIVE_UNAVAILABLE", {kCrit}, "native adaptive capability guard"},
      {"E16_PREPARATION_INVALID", {kCrit}, "native adaptive physical input validation"},
      {"E16_GEOMETRY_INVALID", {kCrit}, "native adaptive geometry validation"},
      {"E16_GEOMETRY_UNRESOLVED", {kCrit}, "native adaptive topology refusal"},
      {"E16_ASSIGNMENT_INVALID", {kCrit}, "native adaptive physical assignments"},
      {"E16_ASSIGNMENT_UNRESOLVED", {kCrit}, "native adaptive physical association refusal"},
      {"E16_RESOURCE_LIMIT", {kCrit}, "native adaptive deterministic resource budget"},
      {"E16_CANCELLED", {kCrit}, "native adaptive cancelled preparation or execution"},
      {"E16_SOLVE_FAILED", {kCrit}, "native adaptive diffusion refusal"},
      {"E16_FIELD_INVALID", {kCrit}, "native adaptive field publication validation"},
      {"E16_RESOLUTION_UNMET", {kWarn}, "native adaptive unmet inter-level target"},
      {"E16_GPU_CPU_FALLBACK", {kWarn}, "native adaptive GPU execution fallback"},
      {"COOLANT_TABLE_CEILING", {kWarn}, "native solver_thread.cpp"},          // dome-less table: wall above the validity ceiling (replaces SP_BOILING_ONSET)
      {"COOLANT_FREEZE_MARGIN", {kWarn}, "native coupled/secondary_loop.cpp"}, // E15/M1: the coldest loop state within 5 K of freezeT
      {"COOLANT_BELOW_FREEZE", {kCrit}, "native solver_thread.cpp"},           // inlet (prep) / setpoint or coldest loop state (secondary_loop.cpp) at or below freezeT: refuse
      // ---- E15/M1 secondary coolant loop (D-E15-5/6/18): NATIVE-ONLY, native/libs/coupled/src/
      // secondary_loop.cpp. Reachable ONLY from a `plate.loop.sink` object (absent ⇒ the shipped
      // loop of plates, byte-identical).
      {"LINE_LAMINAR", {kInfo}, "native coupled/secondary_loop.cpp"},                  // a coolant line's Re < 2300 (D-E15-6 disclosure)
      {"SECONDARY_LOOP_SINGLE_PHASE_ONLY", {kCrit}, "native coupled/secondary_loop.cpp"},  // a secondary block on a two-phase inlet; refuse (D-E15-18)
      // ---- E15/M2 evaporatorUA sink + the D-E15-9 closure (same TU, same reachability rule).
      {"LOOP_CLOSURE_NOT_CONVERGED", {kWarn}, "native coupled/secondary_loop.cpp"},  // the return-state fixed point missed the 1 µK exit in 20 evaluations; the best iterate is returned
      {"LOOP_SINK_INCAPABLE", {kCrit}, "native coupled/secondary_loop.cpp"},         // UA → 0 / the sink cannot reject the authored load inside the table band; refuse before any solve (M3: also a cycle that does not solve at an iterate)
      // ---- E15/M3 fromCycle sink (D-E15-7(c)/10): the Builder's thermal Evaporator is the sink.
      {"SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR", {kCrit}, "native coupled/secondary_loop.cpp"},  // the cold loop's absorber is a DX cold plate (imposed load); refuse before any solve
      // ---- E15/M4 pump curve + the absolute-pressure floor (D-E15-8; same TU, same reachability rule).
      {"PUMP_CURVE_NO_INTERSECTION", {kCrit}, "native coupled/secondary_loop.cpp"},   // the fixed-40 bisection saw no sign change of ΔP_pump − ΔP_sys inside the bracket; refuse (last probe reported)
      {"LOOP_PRESSURE_BELOW_FLOOR", {kCrit}, "native coupled/secondary_loop.cpp"},    // a loop state's absolute pressure at or below 0 Pa (drops exceed the pump discharge datum); post-solve refusal
      {"COOLANT_FLUID_UNKNOWN", {kCrit}, "native coolant_table.cpp"},          // name not in HEOS / INCOMP / the registry
      {"COOLANT_FRACTION_OUT_OF_RANGE", {kCrit}, "native coolant_table.cpp"},  // INCOMP mass fraction outside CoolProp's fitted [xmin, xmax]
      {"COOLANT_TABLE_INVALID", {kCrit}, "native coolant_table.cpp"},          // rho/k/cp <= 0 or non-finite inside the span; no usable rows
      {"COOLANT_TABLE_CLIPPED", {kWarn}, "native coolant_table.cpp"},          // span clipped by freezeT / Tmin / Tmax / the library band
  };
  return kRegistry;
}

bool isRegisteredWarning(const std::string& code, WarningSeverity severity) {
  for (const auto& e : warningsRegistry()) {
    if (code == e.code) {
      for (WarningSeverity s : e.severities) {
        if (s == severity) return true;
      }
      return false;
    }
  }
  return false;
}

bool isRegisteredCode(const std::string& code) {
  for (const auto& e : warningsRegistry()) {
    if (code == e.code) return true;
  }
  return false;
}

}  // namespace cryo
