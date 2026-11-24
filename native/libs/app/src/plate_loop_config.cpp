// ============================================================================================
// plate_loop_config.cpp — E13/P2 (D-E13-17): the persisted `plate.loop` block's pure helpers +
// the N × M station instantiation off the SINGLE plate document. Native-only (no web twin).
//
// Every helper is a pure function of its arguments: no AppState, no document, no engine. The
// station ids are the ASCII `b{i}s{j}` (1-based) the dumps and the LOOP_* warnings name
// (D-E13-12). A power scale of EXACTLY 1 leaves the copied input's bytes untouched (the
// canonical form of "no scale"), so a 1 × 1 loop with no scales carries the plain plate input.
// ============================================================================================
#include "cryo/app/plate_loop_config.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace cryo::app {

std::string loopBranchId(int branch1) { return "b" + std::to_string(branch1); }

std::string loopStationId(int branch1, int station1) {
  return "b" + std::to_string(branch1) + "s" + std::to_string(station1);
}

int loopStationCount(const PlateLoopUI& ui) { return ui.branches * ui.stationsPerBranch; }

double powerScaleAt(const PlateLoopUI& ui, int branch1, int station1) {
  if (ui.powerScales.empty()) return 1.0;  // the canonical form: every scale is 1
  if (branch1 < 1 || station1 < 1 || branch1 > ui.branches || station1 > ui.stationsPerBranch) {
    return 1.0;
  }
  const std::size_t index = static_cast<std::size_t>(branch1 - 1) *
                                static_cast<std::size_t>(ui.stationsPerBranch) +
                            static_cast<std::size_t>(station1 - 1);
  if (index >= ui.powerScales.size()) return 1.0;
  return ui.powerScales[index];
}

std::vector<double> resizedPowerScales(const std::vector<double>& old, int oldB, int oldS, int B,
                                       int S) {
  if (B < 1 || S < 1) return {};
  std::vector<double> out(static_cast<std::size_t>(B) * static_cast<std::size_t>(S), 1.0);
  for (int b = 0; b < B; ++b) {
    for (int s = 0; s < S; ++s) {
      if (b >= oldB || s >= oldS) continue;  // a NEW slot pads 1.0
      const std::size_t from =
          static_cast<std::size_t>(b) * static_cast<std::size_t>(oldS) + static_cast<std::size_t>(s);
      if (from >= old.size()) continue;
      out[static_cast<std::size_t>(b) * static_cast<std::size_t>(S) + static_cast<std::size_t>(s)] =
          old[from];
    }
  }
  return out;
}

std::vector<double> canonicalPowerScales(std::vector<double> scales) {
  const bool allOnes =
      std::all_of(scales.begin(), scales.end(), [](double v) { return v == 1.0; });
  if (allOnes) return {};
  return scales;
}

std::vector<cryo::PlateLoopBranchSpec> instantiateLoopStations(const cryo::PlateSimInput& base,
                                                               const PlateLoopUI& ui) {
  const int B = std::clamp(ui.branches, 1, kLoopMaxBranches);
  const int S = std::clamp(ui.stationsPerBranch, 1, kLoopMaxStationsPerBranch);
  std::vector<cryo::PlateLoopBranchSpec> branches;
  branches.reserve(static_cast<std::size_t>(B));
  for (int b = 1; b <= B; ++b) {
    cryo::PlateLoopBranchSpec branch;
    branch.id = loopBranchId(b);
    branch.stations.reserve(static_cast<std::size_t>(S));
    for (int s = 1; s <= S; ++s) {
      cryo::PlateLoopStationSpec station;
      station.id = loopStationId(b, s);
      station.input = base;
      // Multiply ONLY when the scale differs from 1: `x * 1.0` is bit-exact for every finite x,
      // but the rule is stated on the bytes, so it is honored on the bytes (no arithmetic at all).
      const double scale = powerScaleAt(ui, b, s);
      if (scale != 1.0) {
        for (cryo::HeatSourceRect& rect : station.input.load.sources) rect.power *= scale;
        for (cryo::SourceBodySpec& body : station.input.sourceBodies) {
          body.power *= scale;
          // E14/M1 (D-E14-4): region watts are ABSOLUTE, so they must ride the SAME guarded
          // branch. Without this a scaled station either under-applies (Σ regions unscaled
          // against a scaled body) or trips SOURCE_BODY_REGION_OVERSUBSCRIBED on scale < 1.
          for (cryo::HeatRegionSpec& region : body.regions) region.power *= scale;
        }
      }
      branch.stations.push_back(std::move(station));
    }
    branches.push_back(std::move(branch));
  }
  return branches;
}

const cryo::PlateLoopStationResult* loopStationAt(const cryo::PlateLoopResult& r, int flatIndex) {
  if (flatIndex < 0) return nullptr;
  int remaining = flatIndex;
  for (const cryo::PlateLoopBranchResult& branch : r.branches) {
    const int count = static_cast<int>(branch.stations.size());
    if (remaining < count) return &branch.stations[static_cast<std::size_t>(remaining)];
    remaining -= count;
  }
  return nullptr;
}

int hottestLoopStation(const cryo::PlateLoopResult& r) {
  int best = 0;
  bool haveBest = false;
  double bestTmax = 0;
  int flat = 0;
  for (const cryo::PlateLoopBranchResult& branch : r.branches) {
    for (const cryo::PlateLoopStationResult& station : branch.stations) {
      // Strict `>` keeps the LOWEST flat index on a tie; a NaN Tmax never wins a comparison.
      if (station.plate.ok && (!haveBest || station.plate.Tmax > bestTmax)) {
        haveBest = true;
        bestTmax = station.plate.Tmax;
        best = flat;
      }
      ++flat;
    }
  }
  return haveBest ? best : 0;
}

// E18 2F.1: the secondary-loop admissions, moved VERBATIM out of AppState::loopRunBlocker (each
// string byte for byte; each check in the order the gate made it), then the parser invariants.
// The gate returned at the first failing check; this lists every independent failing check in
// the same order, so issues.front() is the gate's string whenever the gate fired.
std::vector<LoopIssue> secondaryLoopIssues(const PlateLoopUI& ui, const SecondaryLoopContext& ctx) {
  std::vector<LoopIssue> issues;
  if (!loopHasSecondary(ui)) return issues;
  const auto add = [&issues](LoopSection section, std::string text) {
    issues.push_back(LoopIssue{section, std::move(text)});
  };

  // ---- Chiller: inlet source ⇒ phase ⇒ sink kind (D-E15-7/8/11/18).
  if (ui.source == LoopInletSource::FromCycle) {
    add(LoopSection::Chiller,
        "secondary loop needs a manual inlet — the chiller sink feeds the plate, not the "
        "cycle's cold leg (pick manual, or remove the sink)");
  }
  if (ui.phaseManual != cryo::LoopPhase::SinglePhase) {
    add(LoopSection::Chiller,
        "secondary loop is single-phase only (SECONDARY_LOOP_SINGLE_PHASE_ONLY) — pick "
        "singlePhase, or remove the sink");
  }
  switch (ui.sink->kind) {
    case cryo::SinkKind::Setpoint:
      if (!ui.sink->supplyT.has_value()) {
        add(LoopSection::Chiller, "setpoint sink needs a supply temperature (supplyT)");
      }
      break;
    case cryo::SinkKind::EvaporatorUA:
      // E15/M2 (D-E15-7(b)): the engine anchors the table at Tsat and refuses a sink that cannot
      // hold the loop (LOOP_SINK_INCAPABLE); the card only asks for the two numbers.
      if (!ui.sink->UA.has_value() || !ui.sink->Tsat.has_value()) {
        add(LoopSection::Chiller,
            "evaporator-UA sink needs a conductance (UA, W/K) and a saturation temperature "
            "(Tsat, K)");
        break;
      }
      if (!(std::isfinite(*ui.sink->UA) && *ui.sink->UA > 0)) {
        add(LoopSection::Chiller, "evaporator-UA sink UA must be positive (W/K)");
      }
      if (!(std::isfinite(*ui.sink->Tsat) && *ui.sink->Tsat > 0)) {
        add(LoopSection::Chiller, "evaporator-UA sink Tsat must be positive (K)");
      }
      break;
    case cryo::SinkKind::FromCycle:
      // E15/M3 (D-E15-10): the Builder's thermal Evaporator is the sink. A solved cycle, a graph
      // that compiles, and a thermal Evaporator as the cold loop's absorber — each presupposes
      // the one before, so only the first missing one is named.
      if (!ctx.cycleSolved) {
        add(LoopSection::Chiller,
            "from-cycle sink needs a solved cycle — solve the Builder cycle first (or pick the "
            "setpoint or evaporator-UA sink)");
      } else if (!ctx.graphCompiles) {
        add(LoopSection::Chiller,
            "from-cycle sink: the Builder graph does not compile — fix the graph first");
      } else if (!ctx.thermalEvaporator) {
        add(LoopSection::Chiller,
            "from-cycle sink needs a thermal Evaporator part as the cold loop's heat absorber "
            "(SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR) — the absorber is a DX cold plate; swap "
            "it for an Evaporator, or pick the setpoint or evaporator-UA sink");
      }
      break;
  }

  // ---- Pump (E15/M4, D-E15-8): the curve pump runs; its mdot / volumeFlow is the bisection
  // seed (optional — absent, the authored inlet ṁ seeds it). Pump heat needs the curve.
  if (ui.pump.has_value()) {
    const cryo::PumpSpec& p = *ui.pump;
    const bool curve = p.kind == cryo::PumpKind::Curve;
    if (curve && !(p.a0.has_value() && std::isfinite(*p.a0) && *p.a0 > 0)) {
      add(LoopSection::Pump, "pump curve needs a positive shutoff head a0");
    }
    if (curve && !(p.a1.value_or(0.0) <= 0 && p.a2.value_or(0.0) <= 0 &&
                   std::isfinite(p.a1.value_or(0.0)) && std::isfinite(p.a2.value_or(0.0)))) {
      add(LoopSection::Pump, "pump curve must be non-increasing (a1 <= 0, a2 <= 0)");
    }
    if (!curve && p.heatToFluid.value_or(false)) {
      add(LoopSection::Pump, "pump heat to the fluid needs the pump curve — clear heatToFluid");
    }
    if (!curve && !p.mdot.has_value() && !p.volumeFlow.has_value()) {
      add(LoopSection::Pump, "fixed-flow pump needs mdot or volumeFlow");
    }
    if (p.mdot.has_value() && p.volumeFlow.has_value()) {
      add(LoopSection::Pump, "a pump takes mdot or volumeFlow, not both");
    }
    if ((p.mdot.has_value() && !(*p.mdot > 0)) ||
        (p.volumeFlow.has_value() && !(*p.volumeFlow > 0))) {
      add(LoopSection::Pump, "pump flow must be positive");
    }
    if (p.efficiency.has_value() && !(*p.efficiency > 0 && *p.efficiency <= 1)) {
      add(LoopSection::Pump, "pump efficiency must lie in (0, 1]");
    }
  }

  // ---- Lines: the shipped ambient-UA check — the gate's last check.
  if (ui.lines.has_value()) {
    const auto badUa = [](const std::optional<cryo::SecondaryLineSpec>& l) {
      return l.has_value() && l->uaAmbient.has_value() && *l->uaAmbient < 0;
    };
    if (badUa(ui.lines->supply) || badUa(ui.lines->ret)) {
      add(LoopSection::Lines, "line ambient UA must be non-negative");
    }
  }

  // ---- The parser invariants (E18 2F.1), all AFTER the gate's checks, so an input the shipped
  // gate refused keeps its first issue, and an input it let through gains only these. Each one
  // mirrors a drop rule of secondary_loop_json.hpp: the writer emits a non-finite number as null,
  // which optNum refuses, so the parser drops the whole pump / sink / lines object on reload.
  const auto nonFinite = [](const std::optional<double>& v) {
    return v.has_value() && !std::isfinite(*v);
  };
  // Chiller (parseSinkSpec): every set sink number must be finite. An evaporator-UA sink with
  // both UA and Tsat already had them checked positive-and-finite above, so it is not re-flagged.
  {
    const cryo::SinkSpec& sink = *ui.sink;
    const bool uaPairChecked = sink.kind == cryo::SinkKind::EvaporatorUA &&
                               sink.UA.has_value() && sink.Tsat.has_value();
    if (nonFinite(sink.supplyT) ||
        (!uaPairChecked && (nonFinite(sink.UA) || nonFinite(sink.Tsat)))) {
      add(LoopSection::Chiller, "chiller sink values must be finite numbers");
    }
  }
  // Pump (parsePumpSpec): every set pump number must be finite. Already flagged above, and not
  // re-flagged here: a curve pump's a0/a1/a2 (the curve checks require finiteness), efficiency
  // (NaN and ±inf fall outside (0, 1]) and a NaN or -inf flow (not > 0). Left: +inf flow, and
  // a0/a1/a2 left over on a fixed-flow pump.
  if (ui.pump.has_value()) {
    const cryo::PumpSpec& p = *ui.pump;
    const auto plusInf = [](const std::optional<double>& v) {
      return v.has_value() && std::isinf(*v) && *v > 0;
    };
    const bool curve = p.kind == cryo::PumpKind::Curve;
    if (plusInf(p.mdot) || plusInf(p.volumeFlow) ||
        (!curve && (nonFinite(p.a0) || nonFinite(p.a1) || nonFinite(p.a2)))) {
      add(LoopSection::Pump, "pump values must be finite numbers");
    }
  }
  // Lines (parseSecondaryLineSpec): finiteness is part of each rule.
  if (ui.lines.has_value()) {
    const auto invariants = [&add](const std::optional<cryo::SecondaryLineSpec>& l,
                                   const std::string& name) {
      if (!l.has_value()) return;
      const cryo::LineSpec& line = l->line;
      if (!(std::isfinite(line.length) && line.length >= 0)) {
        add(LoopSection::Lines, name + " line length must be zero or more (m)");
      }
      if (!(std::isfinite(line.innerDiameter) && line.innerDiameter > 0)) {
        add(LoopSection::Lines, name + " line inner diameter must be positive (m)");
      }
      if (!(std::isfinite(line.bendCount) && line.bendCount >= 0)) {
        add(LoopSection::Lines, name + " line bend count must be zero or more");
      }
      const auto finiteIfSet = [](const std::optional<double>& v) {
        return !v.has_value() || std::isfinite(*v);
      };
      if (!(finiteIfSet(line.totalBendAngle) && finiteIfSet(line.heatGain) &&
            finiteIfSet(l->uaAmbient) && finiteIfSet(l->tAmbient))) {
        add(LoopSection::Lines, name + " line values must be finite numbers");
      }
      if (l->uaAmbient.has_value() && !l->tAmbient.has_value()) {
        add(LoopSection::Lines,
            name + " line ambient UA needs an ambient temperature (tAmbient, K)");
      }
    };
    invariants(ui.lines->supply, "supply");
    invariants(ui.lines->ret, "return");
  }
  return issues;
}

int loopStationCount(const cryo::PlateLoopResult& r) {
  int count = 0;
  for (const cryo::PlateLoopBranchResult& branch : r.branches) {
    count += static_cast<int>(branch.stations.size());
  }
  return count;
}

}  // namespace cryo::app
