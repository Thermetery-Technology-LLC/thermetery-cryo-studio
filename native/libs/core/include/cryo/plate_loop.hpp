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
struct PlateLoopSpec {
  PlateLoopInlet inlet;
  std::vector<PlateLoopBranchSpec> branches;        ///< ≥ 1, parallel off one header.
  E0Reference e0Reference{E0Reference::Inlet};
  PlateLoopSplitOptions split{};                    ///< Declared LAST, {} default (E5 arity rule).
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
};

}  // namespace cryo
