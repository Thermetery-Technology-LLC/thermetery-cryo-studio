// ============================================================================================
// cryo/plate_loop.hpp — E13/P2 loops of plates: PLAIN spec/result types (D-E13-8 amended,
// D-E13-12..16).
//
// NATIVE-ONLY (no web twin exists or is planned — the transient_pool.hpp precedent). Lives in
// cryo_core so cryo_app can author a PlateLoopSpec and hold a PlateLoopResult without linking
// the CoolProp-gated cryo_coupled; the ENTRY POINT is cryo/coupled/plate_loop.hpp. Property
// tables are the CALLER's (the simulatePlate table-argument contract). SI throughout.
// Layering: plate/ never learns about loops — the coupled lane rewrites the carried coolant
// state into concrete PlateSimInput fields per station.
//
// Field order in every struct is the serialization order (canonicalPlateLoop*Json); every
// optional is present-IFF authored/produced, with `{}` defaults declared last (the E5α arity
// rule). types.hpp itself is untouched (D-E13-10's "else a separate header" clause).
// ============================================================================================
#pragma once

#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"  // PlateSimInput, PlateSimResult, SimWarning, SatTable, LiquidPropTable

namespace cryo {

/// MOVEMENT-ledger constant (D-E13-16). Stamped on PlateLoopResult::engineVersion ONLY — never
/// into ResultProvenance (COUPLED_ENGINE_VERSION sits inside the web caseRunner provenance gate;
/// this does not). The first change that moves a committed plateLoop fixture takes
/// "plate-loop-0.2.0" and updates the fixture in the same reviewed change.
///
/// (NO BUMP) E15/M1 SECONDARY COOLANT LOOP (2026-10-30, e15/beta, D-E15-1/5/6/7/8/9/11/12/13/14/17
/// — the loop ledger's own entry, the D-E15-12 obligation). PlateLoopSpec gains ONE trailing
/// `std::optional<SecondaryLoopSpec> secondary{}` and PlateLoopResult ONE trailing
/// `std::optional<SecondaryLoopResult> secondary{}`; runPlateLoop / runPlateLoopWith dispatch to
/// the closure driver (libs/coupled/src/secondary_loop.cpp) ONLY when `secondary` is present —
/// absent, the shipped orchestration runs textually unchanged with the shipped arguments, which is
/// why both committed loop fixtures (`plate-e13-loop-2x1`, `plate-e13-loop-series-e0`) dump
/// SHA-identical before and after (43c38881…397f / 55ba4737…89e0, the M0 record's values, re-read
/// on the gating box). A degenerate secondary block (setpoint == the authored inlet T, fixed flow
/// == the authored ṁ, no lines) reproduces the plain loop's branches / mixedExit / totalDuty bytes
/// through the derived inlet (D-E13-20(e) carried: the setpoint is handed to station 1 verbatim).
/// `modules/plateLoop/` fixtures untouched; PLATE_LOOP_ENGINE_VERSION stays plate-loop-0.1.0.
///
/// (NO BUMP) E15/M2 EVAPORATOR-UA SINK AND THE LOOP FIXED POINT (2026-10-30, e15/gamma,
/// D-E15-7(b)/9). SecondaryLoopResult gains THREE trailing `std::optional<double>` fields
/// (`sinkCapacityRate`, `sinkEffectiveness`, `closureResidualK`), post-assigned ONLY on the
/// `evaporatorUA` path; the setpoint path is textually the same single evaluation (the shared
/// `evaluateLoopOnce` helper runs the M1 arithmetic in the M1 order), so the committed
/// `plate-e15-loop-secondary-setpoint` dump and both E13 loop fixtures stay SHA-identical
/// (`4626f253…7a43`, `43c38881…397f`, `55ba4737…89e0`, re-read on the gating box). The damped
/// Picard + secant closure (cap 20, 1 µK exit — the kickoff's mK figure tightened, recorded) runs ONLY for the UA sink; `LOOP_CLOSURE_NOT_CONVERGED`
/// {warn} and `LOOP_SINK_INCAPABLE`{crit} are registered. PLATE_LOOP_ENGINE_VERSION stays
/// plate-loop-0.1.0.
///
/// (NO BUMP) E15/M3 BUILDER COUPLING — THE EVAPORATOR PART IS THE SINK (2026-10-30, e15/delta,
/// D-E15-7(c)/10). SecondaryLoopResult gains ONE trailing `std::optional<SecondaryCycleSink>
/// cycle` (Te, Qevap, Qcond, Wcomp, COP, massFlow, cycleSolves), post-assigned ONLY on the
/// `fromCycle` path; the three M2 fields are post-assigned on BOTH the evaporatorUA and the
/// fromCycle paths (unchanged on UA). The setpoint and UA paths are textually the M1/M2
/// arithmetic in the M1/M2 order (the fromCycle arm replaces only the sink law inside the
/// iterate), so the committed `plate-e15-loop-secondary-setpoint` / `-ua` dumps and both E13 loop
/// fixtures stay SHA-identical (re-read on the gating box, M3 row (iii)). The fromCycle table
/// floor is the prep's anchor (the imposed-load evaporating temperature at the loop's authored
/// load minus 5 K; solver_thread.cpp), carried in `inlet.temperature`.
/// `SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR`{crit} is registered. PLATE_LOOP_ENGINE_VERSION stays
/// plate-loop-0.1.0.
///
/// (NO BUMP) E15/M4 PUMP CURVE, OPERATING POINT, PUMP HEAT, PRESSURE FLOOR (2026-10-31,
/// e15/epsilon, D-E15-8). SecondaryLoopResult gains FIVE trailing optionals: `pumpOutlet` /
/// `pumpHeatW` present IFF `pump.heatToFluid == true` (curve pump only), `pumpCurveDP` /
/// `pumpCurveResidual` / `pumpCurveIterations` present IFF `pump.kind == curve` (the residual is
/// absent when the reported probe refused before the manifold). The fixed-flow path is ONE call
/// of the extracted closure (`closeLoopAt`, the M1–M3 arithmetic in the M1–M3 order; the pump
/// discharge is the suction state verbatim without pump heat), so the three E15 demo dumps and
/// both E13 loop fixtures stay SHA-identical (bb192849…d415a8, 6b895503…564988, 5b66a929…b0f4ca,
/// 43c38881…397f, 55ba4737…89e0, re-read on the gating box). New codes
/// `PUMP_CURVE_NO_INTERSECTION`{crit} and `LOOP_PRESSURE_BELOW_FLOOR`{crit}; the floor fires only
/// on a state at or below 0 Pa absolute, which no committed fixture reaches (swarm review, 2026-10-31:
/// also on a station whose channel march clamped its pressure — no new field, the SHAs re-read).
/// PLATE_LOOP_ENGINE_VERSION stays plate-loop-0.1.0.
inline constexpr const char* PLATE_LOOP_ENGINE_VERSION = "plate-loop-0.1.0";

/// One fluid, one phase per loop. Supercritical is P2b (refused at the app boundary).
enum class LoopPhase : std::uint8_t { TwoPhase, SinglePhase };

// --------------------------------------------------------------------------------------------
// E15/M0 (D-E15-2): a coolant fluid is a SOURCE that resolves, once at prep, into the engine's
// existing LiquidPropTable. Four kinds feed one table; the closure (singlePhase/*) never learns
// the fluid's name. cryo_core, CoolProp-free: the builder lives in cryo_props
// (cryo/coolant_table.hpp). Field order is the design-file / canonical-dump key order.
// --------------------------------------------------------------------------------------------
enum class CoolantFluidKind : std::uint8_t {
  CoolProp,  ///< (a) HEOS pure liquid sampled by (T, P): "Water" (the shipped default), "Ethanol", "Methanol".
  Incomp,    ///< (b) CoolProp incompressible fluid/solution ("MEG" + massFraction ⇒ INCOMP::MEG-30%).
  Library,   ///< (c) native knot table from the cryo_props registry ("IPA", promoted from the E7 bath).
  Custom,    ///< (d) constants + slopes about T0 (owner decision Q2, 2026-10-30).
};

inline constexpr const char* toString(CoolantFluidKind k) {
  switch (k) {
    case CoolantFluidKind::CoolProp: return "coolprop";
    case CoolantFluidKind::Incomp: return "incomp";
    case CoolantFluidKind::Library: return "library";
    case CoolantFluidKind::Custom: return "custom";
  }
  return "coolprop";
}

/// The authored fluid. `name` is the CoolProp / registry name for kinds (a)–(c) and is unused by
/// (d) (the optional `label` names a custom fluid). Custom (d): `\rho(T) = \rho_0 + \rho'(T-T_0)`,
/// `c_p(T) = c_{p,0} + c_p'(T-T_0)`, `k(T) = k_0 + k'(T-T_0)`, `\mu(T) = \mu_0 e^{-b(T-T_0)}` with
/// `b = muLogSlope` (the Andrade form — never crosses zero); every slope defaults to 0 so a
/// constant-property fluid is the all-slopes-zero case; `h(T) = c_{p,0}(T-T_0) + \tfrac12 c_p'(T-T_0)^2`
/// in closed form with `h(T_0) = 0`. Every optional is present-IFF authored.
struct CoolantFluidSpec {
  CoolantFluidKind kind{CoolantFluidKind::CoolProp};
  std::string name{"Water"};
  std::optional<double> massFraction;  ///< (b) solutions only; absent for a pure INCOMP fluid.
  std::optional<double> T0;            ///< (d) reference temperature, K.
  std::optional<double> rho0;          ///< (d) kg/m³ at T0.
  std::optional<double> rhoSlope;      ///< (d) kg/(m³·K); absent ⇒ 0.
  std::optional<double> cp0;           ///< (d) J/(kg·K) at T0.
  std::optional<double> cpSlope;       ///< (d) J/(kg·K²); absent ⇒ 0.
  std::optional<double> k0;            ///< (d) W/(m·K) at T0.
  std::optional<double> kSlope;        ///< (d) W/(m·K²); absent ⇒ 0.
  std::optional<double> mu0;           ///< (d) Pa·s at T0.
  std::optional<double> muLogSlope;    ///< (d) 1/K on ln μ; absent ⇒ 0.
  std::optional<double> freezeT;       ///< (d) authored freezing point, K.
  std::optional<std::string> label;    ///< (d) display name.
  bool operator==(const CoolantFluidSpec&) const = default;
};

/// The fluid's display / `ChannelFlowSpec::refrigerant` name: the CoolProp name verbatim for (a)
/// (absent spec ⇒ "Water" byte for byte), CoolProp's own INCOMP syntax for (b)
/// ("INCOMP::MEG-30%" / "INCOMP::Water"), the registry name for (c), `label` or "custom" for (d).
inline std::string coolantFluidName(const CoolantFluidSpec& spec) {
  switch (spec.kind) {
    case CoolantFluidKind::CoolProp: return spec.name;
    case CoolantFluidKind::Incomp: {
      std::string s = "INCOMP::" + spec.name;
      if (spec.massFraction.has_value()) {
        // Percent with up to 6 significant decimals, trailing zeros trimmed ("30%", "32.5%").
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.6f", *spec.massFraction * 100.0);
        std::string pct(buf);
        while (!pct.empty() && pct.back() == '0') pct.pop_back();
        if (!pct.empty() && pct.back() == '.') pct.pop_back();
        s += "-" + pct + "%";
      }
      return s;
    }
    case CoolantFluidKind::Library: return spec.name;
    case CoolantFluidKind::Custom: return spec.label.value_or("custom");
  }
  return spec.name;
}

/// E0 (uniform-h) station coolant reference (D-E13-13). Inlet ⇒ Tcoolant = the station inlet T
/// (a 1×1 loop reproduces the plain plate byte-for-byte); Mean ⇒ (T_in + T(P, h_in + Q_est/ṁ))/2.
enum class E0Reference : std::uint8_t { Inlet, Mean };

/// Manifold inlet. `enthalpy` is ALWAYS resolved by the caller (preparePlateLoopRun — ONE
/// resolution site, the prepareChannelsRun rule); `quality` is prep-only (the lane never reads
/// it). `temperature` is the AUTHORED inlet temperature carried VERBATIM: station 1's inlet T is
/// this value, never T(h(T)) through an interpolator (the N = 1 identity argument, D-E13-20).
struct PlateLoopInlet {
  std::string fluid;                   ///< CoolProp name ("R134a", "Water", ...).
  LoopPhase phase{LoopPhase::TwoPhase};
  double mdotTotal{0};                 ///< kg/s into the manifold.
  double pressure{0};                  ///< Pa at the manifold.
  double enthalpy{0};                  ///< J/kg (resolved by the caller).
  std::optional<double> quality;       ///< Authored x (TwoPhase manual); prep-only.
  std::optional<double> temperature;   ///< K, authored; absent ⇒ T(P, h) from the table.
};

struct PlateLoopStationSpec {
  std::string id;           ///< Unique in the loop ("b1s2" when the app generates it).
  PlateSimInput input;      ///< Complete plate; coolant-inlet fields are REWRITTEN on a copy.
};
struct PlateLoopBranchSpec {
  std::string id;
  std::vector<PlateLoopStationSpec> stations;   ///< Series, upstream → downstream.
};
struct PlateLoopSplitOptions {
  std::optional<int> maxIterations;                 ///< Absent ⇒ 12 (fixed, never adaptive).
  std::optional<double> spreadTol;                  ///< Absent ⇒ 1e-2 (plate_loop_split.hpp).
  std::optional<std::vector<double>> initialMdot;   ///< Warm start; size == branches, finite > 0.
};
// --------------------------------------------------------------------------------------------
// E15/M1 (D-E15-1/5/6/7/8): the SECONDARY coolant loop — the E13/P2 loop of plates GROWN into
// pump → supply line → manifold (the shipped branch/station tree) → return line → sink → pump.
// Field order in every struct is the design-file / canonical-dump key order (D-E15-11/13).
// --------------------------------------------------------------------------------------------

/// One coolant line (D-E15-6): the shipped refrigerant LineSpec (length, innerDiameter, bendCount,
/// totalBendAngle?, heatGain? — the lumped scalars; `segments` is never read here) plus an optional
/// ambient conductance. `q_{gain} = heatGain + UA_{amb}(T_{amb} - \bar T)`, either term may be
/// absent (0). `uaAmbient` needs `tAmbient`. ΔP by `singlePhaseDP` with the coolant's own
/// `\rho(\bar T), \mu(\bar T)` at the line's arithmetic-mean temperature, fixed two passes.
struct SecondaryLineSpec {
  LineSpec line;
  std::optional<double> uaAmbient;  ///< W/K; absent ⇒ no ambient exchange.
  std::optional<double> tAmbient;   ///< K; required when uaAmbient is present.
};

/// Both lines, each present-IFF authored (an absent line is the identity: no ΔP, no gain, no
/// inventory, the outlet state is the inlet state byte for byte).
struct SecondaryLinesSpec {
  std::optional<SecondaryLineSpec> supply;  ///< pump discharge → manifold inlet.
  std::optional<SecondaryLineSpec> ret;     ///< manifold outlet → sink inlet (key "return").
};

enum class PumpKind : std::uint8_t { FixedFlow, Curve };

inline constexpr const char* toString(PumpKind k) {
  switch (k) {
    case PumpKind::FixedFlow: return "fixedFlow";
    case PumpKind::Curve: return "curve";
  }
  return "fixedFlow";
}

/// D-E15-8. `fixedFlow` (M1): `mdot` kg/s, OR `volumeFlow` m³/s converted ONCE at the table's
/// low-knot density (the prep's anchor: the setpoint for a setpoint sink, `T_{sat}` for
/// evaporatorUA, the estimated `T_e - 5` K floor for fromCycle — recorded); neither ⇒ the authored `inlet.mdotTotal`. `curve`
/// (M4): `\Delta P_{pump}(\dot m) = a_0 + a_1 \dot m + a_2 \dot m^2` (`a_0 > 0`, `a_1, a_2 \leq 0`,
/// absent ⇒ 0), intersected with the system curve by a fixed-40 bisection on `\ln \dot m`; its
/// `mdot` / `volumeFlow` (or `inlet.mdotTotal`) is the bracket SEED. `efficiency` scales the
/// shaft power (absent ⇒ 1). `heatToFluid = true` (M4) adds the shaft power to the fluid at the
/// pump — admitted on the curve pump only (a fixed-flow pump's head is the system's, known only
/// after the pass; refused there, recorded).
struct PumpSpec {
  PumpKind kind{PumpKind::FixedFlow};
  std::optional<double> mdot;
  std::optional<double> volumeFlow;
  std::optional<double> a0;
  std::optional<double> a1;
  std::optional<double> a2;
  std::optional<double> efficiency;
  std::optional<bool> heatToFluid;
};

enum class SinkKind : std::uint8_t { Setpoint, EvaporatorUA, FromCycle };

inline constexpr const char* toString(SinkKind k) {
  switch (k) {
    case SinkKind::Setpoint: return "setpoint";
    case SinkKind::EvaporatorUA: return "evaporatorUA";
    case SinkKind::FromCycle: return "fromCycle";
  }
  return "setpoint";
}

/// D-E15-7. `setpoint{supplyT}` (M1): the chiller holds its outlet at `T_{set}` whatever the duty
/// (capacity REPORTED as sinkDuty, never enforced). `evaporatorUA{UA, Tsat}` (M2): an ε-NTU
/// evaporator at a FIXED saturation temperature, `Q_{sink} = (1 - e^{-UA/C})\,C\,(T_{ret} - T_{sat})`
/// (the shipped `hxHeatFlow`), closed by the D-E15-9 fixed point on the return state; the prep
/// anchors the table floor at `T_{sat}`. `fromCycle` (M3, D-E15-7(c)): the Builder's thermal Evaporator is the sink — the cycle is re-solved per closure iterate with `mediumInletT = T_{ret}`, `mediumFlowCapacity = C`, and the cold loop's `Q_{evap}` is the sink duty (no fields of its own; the table floor is the prep's anchor estimate, carried in `inlet.temperature`).
struct SinkSpec {
  SinkKind kind{SinkKind::Setpoint};
  std::optional<double> supplyT;  ///< K (setpoint).
  std::optional<double> UA;       ///< W/K (evaporatorUA).
  std::optional<double> Tsat;     ///< K (evaporatorUA).
};

/// The secondary block (D-E15-5). Present on PlateLoopSpec IFF the design authored a `sink`
/// (the sink is what closes the loop); `fluid` absent ⇒ `{coolprop, inlet.fluid}` (the shipped
/// HEOS-by-name table), `pump` absent ⇒ fixed flow at the authored `inlet.mdotTotal`, `lines`
/// absent ⇒ no lines. The loop pressure DATUM is the authored `inlet.pressure`, read as the pump
/// discharge; the manifold inlet pressure is `P_{pump} - \Delta P_{sup}`.
struct SecondaryLoopSpec {
  std::optional<CoolantFluidSpec> fluid;
  std::optional<SecondaryLinesSpec> lines;
  std::optional<PumpSpec> pump;
  SinkSpec sink;
};

struct PlateLoopSpec {
  PlateLoopInlet inlet;
  std::vector<PlateLoopBranchSpec> branches;        ///< ≥ 1, parallel off one header.
  E0Reference e0Reference{E0Reference::Inlet};
  PlateLoopSplitOptions split{};                    ///< {} default (E5 arity rule).
  /// E15/M1 (D-E15-1): the secondary loop. Absent ⇒ the shipped path with the shipped arguments
  /// (plate-loop-0.1.0 bytes). When present, `inlet.{mdotTotal, enthalpy, temperature}` carry the
  /// SINK-side state resolved by the prep (enthalpy at the setpoint off the table's low knot,
  /// temperature = the setpoint verbatim) and `inlet.pressure` is the pump discharge datum; the
  /// driver derives the manifold inlet from them. Declared LAST, {} default.
  std::optional<SecondaryLoopSpec> secondary{};
};

/// Caller-built tables. TwoPhase ⇒ `sat` (Full columns, [0.4, 1.6]·P_in, 128 knots — the
/// prepareChannelsRun band); SinglePhase ⇒ `liquid` at P_in. Exactly one is present for a valid run.
struct PlateLoopTables {
  std::optional<SatTable> sat;
  std::optional<LiquidPropTable> liquid;
};

/// Coolant state between stations (D-E13-13). `quality` present IFF TwoPhase, UNCLAMPED (x ≥ 1
/// superheated, x < 0 subcooled — the march convention). `clamped` ⇒ a table clamp fired here.
struct CoolantState {
  double pressure{0};
  double enthalpy{0};
  double temperature{0};
  std::optional<double> quality;
  bool clamped{false};
};

struct PlateLoopStationResult {
  std::string id;
  CoolantState inlet;
  CoolantState outlet;
  double Tref{0};            ///< K: the Tcoolant handed to an E0 station; the inlet T for channels.
  double powerRequested{0};  ///< W: Σ rect + body power as authored (post powerScale).
  double duty{0};            ///< W into the coolant: channels->duty | totalPower (E0).
  double dP{0};              ///< Pa: channels->totalDP | 0 (E0).
  PlateSimResult plate;      ///< The station's own result; provenance untouched.
};
struct PlateLoopBranchResult {
  std::string id;
  double mdot{0};            ///< kg/s (the returned iterate's split).
  double dP{0};              ///< Pa, Σ station dP.
  double duty{0};            ///< W, Σ station duty.
  std::vector<PlateLoopStationResult> stations;
};
/// E15/M1 (D-E15-13): one value per line, supply then return (key "return").
struct SecondaryLinePair {
  double supply{0};
  double ret{0};
};
struct SecondaryLineRegime {
  bool supply{false};
  bool ret{false};
};
/// Coolant inventory (D-E15-6/13; the recorded E9 follow-on's input). `plateVolume` is Σ station
/// `channels->channels[i].volume` (the shipped field) — 0 for E0 stations, disclosed.
struct SecondaryInventory {
  double lineVolume{0};   ///< m³, supply + return.
  double plateVolume{0};  ///< m³.
  double totalMass{0};    ///< kg: `\rho_{sup} V_{sup} + \rho_{ret} V_{ret} + \rho_{plate} V_{plate}`.
};

/// E15/M3: the cold loop's realized numbers at the returned closure iterate (see
/// SecondaryLoopResult::cycle).
struct SecondaryCycleSink {
  double Te{0};        ///< K, evaporating (dew) temperature at Pe.
  double Qevap{0};     ///< W absorbed by the cycle (the sink duty the cycle booked).
  double Qcond{0};     ///< W rejected.
  double Wcomp{0};     ///< W shaft.
  double COP{0};       ///< Qevap / Wcomp.
  double massFlow{0};  ///< kg/s refrigerant.
  int cycleSolves{0};  ///< cycle evaluations run by the closure.
};

/// The secondary block of a loop result (D-E15-13). Present IFF the spec carried `secondary` AND
/// the run reached its evaluation (a validation refusal — no solve — leaves it absent; a
/// cancelled or failed manifold evaluation leaves it present with the supply side filled and
/// `closureConverged == false`; `freezeT` / `freezeMarginK` are filled only by a completed
/// evaluation). A post-solve freeze refusal leaves `closureConverged == true` with `ok == false`
/// ("converged, then refused"). Pressures: `pumpDischargeP` is the datum (the authored
/// `inlet.pressure`); `supply.pressure == pumpDischargeP - lineDrops.supply` exactly (station 1's
/// inlet); `chillerOut.pressure == ret.pressure` exactly (the sink's own ΔP is 0), the
/// left-associated chain `((P - ΔP_sup) - dPCommon) - ΔP_ret`; `pumpDP = lineDrops.supply +
/// dPCommon + lineDrops.ret` is the sum (equal to `P - ret.pressure` up to round-off).
struct SecondaryLoopResult {
  CoolantState supply;      ///< Manifold inlet: after the pump and the supply line.
  CoolantState ret;         ///< Sink inlet: after the return line (key "return").
  CoolantState chillerOut;  ///< Sink outlet = pump suction (T = the setpoint verbatim).
  double mdot{0};           ///< kg/s, the pump's realized mass flow (volumeFlow converted once).
  double sinkDuty{0};       ///< W: `\dot m (h_{ret} - h_{chillerOut})` = plate duty + line gains
                            ///< (+ pumpHeatW when a curve pump sets heatToFluid).
  SecondaryLinePair lineDrops;            ///< Pa.
  SecondaryLinePair lineHeatGain;         ///< W into the coolant (negative = loss to ambient).
  SecondaryLinePair lineMeanTemperature;  ///< K, the fixed-two-pass mean each line's ΔP used.
  SecondaryLinePair reynolds;             ///< `4 \dot m / (\pi \mu D)` at the mean state; 0 = no line.
  SecondaryLineRegime laminar;            ///< Re in (0, 2300) ⇒ true (LINE_LAMINAR).
  double pumpDischargeP{0};  ///< Pa, the loop datum.
  double pumpDP{0};          ///< Pa, the rise the fixed-flow pump must supply.
  double pumpHydraulicW{0};  ///< W: `\dot m \Delta P_{pump} / \rho(T_{chillerOut})`.
  double pumpShaftW{0};      ///< W: hydraulic / efficiency (absent ⇒ 1).
  SecondaryInventory inventory;
  std::optional<double> freezeT;        ///< K, present IFF the table knows one.
  std::optional<double> freezeMarginK;  ///< K, `\min T_{loop} - T_{freeze}`, present IFF freezeT.
  int closureIterations{0};             ///< Manifold evaluations run (setpoint sink: exactly 1).
  bool closureConverged{false};
  std::string tableHash;  ///< FNV-1a 64 of the liquid table's knot bytes (the M0 fingerprint).
  /// E15/M2 (D-E15-7(b)/9): the evaporatorUA sink's own numbers, present IFF the sink is
  /// `evaporatorUA` (post-assigned; a setpoint block keeps its M1 bytes). `sinkCapacityRate` is
  /// `C = \dot m\,\bar c_p` with `\bar c_p = (h_{ret} - h(T_{sat}))/(T_{ret} - T_{sat})` (the secant
  /// mean over the sink's maximal span, read off the ONE table; `c_p(T_{sat})` when the span is
  /// empty), `sinkEffectiveness` is `1 - e^{-UA/C}`, and `closureResidualK` is
  /// `\max(|T_{ret}' - T_{ret}|,\ |h_{ret}' - h_{ret}|/c_p(T_{sat}))` of the RETURNED iterate (the
  /// last on convergence, the best on a cap hit; the enthalpy term keeps a return state pinned at
  /// a table knot — where both temperatures read the knot — from counting as a fixed point).
  /// A cancelled / failed pass mid-closure carries the interrupted iterate's `C` and ε but NO
  /// residual (nothing downstream was evaluated).
  std::optional<double> sinkCapacityRate;   ///< W/K.
  std::optional<double> sinkEffectiveness;  ///< [0, 1].
  std::optional<double> closureResidualK;   ///< K.
  /// E15/M3 (D-E15-7(c)/10): the `fromCycle` sink's cycle readout, present IFF the sink is
  /// `fromCycle` and at least one cycle evaluation ran (post-assigned; the setpoint and
  /// evaporatorUA blocks keep their M1/M2 bytes). The numbers are the cold loop's REALIZED values
  /// at the returned iterate (the last on convergence, the best on a cap hit): the floating
  /// evaporating temperature the chiller outlet can never undercut, the duty the cycle absorbed
  /// (`== sinkDuty` to the closure residual — the ARCHITECTURE-v2 §1.2 energy invariant across
  /// the seam), the condenser duty, the shaft work and the COP. `cycleSolves` counts the cycle
  /// evaluator CALLS the closure made (one per manifold evaluation, plus the failed call when a
  /// later iterate's cycle does not solve; a memo hit inside the evaluator counts as a call).
  /// With a fromCycle sink the three M2 fields above are ALSO present: `sinkCapacityRate` is
  /// `C = \dot m\,\bar c_p` over `[T_e, T_{ret}]` (the secant mean with the previous iterate's
  /// `T_e` as the span floor; the table floor when `T_e` sits below it) and
  /// `sinkEffectiveness` is the REALIZED `Q_{evap}/(C\,(T_{ret} - T_e))` against the dew `T_e`
  /// (the engine never sees the Builder UA): equal to `1 - e^{-UA/C}` on a glide-free
  /// refrigerant, above it on a glide blend whose cycle residual uses the mid-glide saturation
  /// temperature (R404A: 0.271 vs 0.216 on the demo), and not bounded by 1 at a small approach.
  std::optional<SecondaryCycleSink> cycle;
  /// E15/M4 (D-E15-8): pump heat, present IFF the pump authors `heatToFluid = true` (a curve
  /// pump — the head is known from the curve BEFORE the pass). `pumpHeatW` is the shaft power
  /// added to the fluid, `\dot m\,\Delta P_{pump}(\dot m) / (\rho(T_{chillerOut})\,\eta)` with the
  /// CURVE head (equal to `pumpShaftW`, which reads the system sum, to the operating-point
  /// residual); `pumpOutlet` is the pump discharge state, `h = h_{chillerOut} + pumpHeatW/\dot m`
  /// exactly, at `pumpDischargeP` — the supply line's inlet.
  std::optional<CoolantState> pumpOutlet;
  std::optional<double> pumpHeatW;
  /// E15/M4 (D-E15-8): the curve pump's operating point, present IFF `pump.kind == curve`. The
  /// returned run IS the last of `pumpCurveIterations` bisection probes (== 40, fixed; fewer ONLY when a
  /// cancelled / failed probe ended the search — then the residual is absent) on
  /// `\ln \dot m`; `pumpCurveDP` is `\Delta P_{pump}(\dot m)` off the curve at that probe's
  /// `mdot`, `pumpCurveResidual` is `pumpCurveDP - pumpDP` (Pa, signed: the pump curve minus the
  /// system curve at the reported flow; ABSENT when the reported probe refused before the
  /// manifold — its supply line alone took the manifold inlet below the pressure floor).
  std::optional<double> pumpCurveDP;
  std::optional<double> pumpCurveResidual;
  std::optional<int> pumpCurveIterations;
};

struct PlateLoopResult {
  bool ok{false};
  std::optional<std::string> error;   ///< Set IFF !ok ("cancelled" on cooperative cancel).
  bool cancelled{false};
  std::vector<PlateLoopBranchResult> branches;
  double dPCommon{0};
  double spread{0};
  int splitIterations{0};
  bool splitConverged{false};
  bool ledinegg{false};
  double ratio{1};                    ///< max/min branch ṁ.
  int plateSolves{0};                 ///< Evaluator calls actually RUN (a realized-value pin).
  CoolantState mixedExit;             ///< ṁ-weighted h at P = inlet.pressure − dPCommon.
  double totalDuty{0};                ///< W, Σ branch duty (ascending order).
  std::vector<SimWarning> warnings;   ///< LOOP_* only; station warnings stay on each `plate`.
  std::string engineVersion{PLATE_LOOP_ENGINE_VERSION};
  /// E15/M1 (D-E15-13): present-IFF the spec opted in (see SecondaryLoopResult). Post-assigned,
  /// never in a result literal. Declared LAST, {} default.
  std::optional<SecondaryLoopResult> secondary{};
};

}  // namespace cryo
