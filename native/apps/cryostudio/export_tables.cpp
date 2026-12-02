// export_tables.cpp — see export_tables.hpp. Screen units (D-E17-4): C, bar, kPa, g/s, kJ/kg, mm;
// power always W; temperature differences K.
#include "export_tables.hpp"

#include <cmath>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/csv_format.hpp"
#include "cryo/app/plate_geometry.hpp"
#include "cryo/app/result_presentation.hpp"
#include "cryo/app/units.hpp"
#include "ui/platelab/results_panel_model.hpp"

namespace cryostudio {

namespace {

namespace ca = cryo::app;

/// One cell of a row (E17 1C.7): text, written through csvField (the RFC 4180 rule and the
/// leading-formula guard), or a number already formatted by csvNumber or csvInt, written as it
/// is. A number never holds a comma, a quote, CR or LF, and its leading '-' is a sign, which the
/// text guard must not touch.
struct Cell {
  std::string text;
  bool number{false};
  Cell() = default;
  Cell(std::string s) : text(std::move(s)) {}  // NOLINT: implicit, text cells read naturally
  Cell(const char* s) : text(s) {}             // NOLINT
};

Cell numberCell(std::string formatted) {
  Cell c(std::move(formatted));
  c.number = true;
  return c;
}

Cell intCell(long long v) { return numberCell(ca::csvInt(v)); }

/// One CSV line, LF-terminated.
std::string line(std::initializer_list<Cell> cells) {
  std::string out;
  bool first = true;
  for (const Cell& c : cells) {
    if (!first) out += ',';
    first = false;
    out += c.number ? c.text : ca::csvField(c.text);
  }
  out += '\n';
  return out;
}

/// The head of a file: BOM (optional), the stamp block for `tableId`, then the header row.
std::string head(const ExportStamp& stamp, const char* tableId, bool bom,
                 const std::string& headerRow) {
  return ca::writeStampLines(stampLines(stamp, tableId), bom) + headerRow;
}

const std::string kSummaryHeader = "scope,quantity,value,unit,note\n";

/// A long-format row (scope, quantity, value, unit, note). `value` is already formatted.
void summaryRow(std::string& out, const std::string& scope, const char* quantity,
                const Cell& value, const char* unit, const std::string& note = {}) {
  out += line({scope, quantity, value, unit, note});
}

Cell num(double v) { return numberCell(ca::csvNumber(v)); }
Cell num(const std::optional<double>& v) { return v.has_value() ? num(*v) : Cell(); }

void warningRow(std::string& out, const cryo::SimWarning& w, const std::string& note) {
  out += line({"warning", w.code, cryo::toString(w.severity), "", note});
}

}  // namespace

// ---------------------------------------------------------------------------------------------
std::string cycleStatePointsCsv(const cryo::SystemResult& result, const ExportStamp& stamp,
                                bool bom) {
  std::string out = head(stamp, kTableCycleStatePoints, bom,
                         "loop_index,loop_id,refrigerant,point_id,label,P_bar,T_C,h_kJ_per_kg,"
                         "s_kJ_per_kgK,rho_kg_per_m3,quality\n");
  for (std::size_t li = 0; li < result.loops.size(); ++li) {
    const cryo::LoopResult& loop = result.loops[li];
    for (const cryo::StatePoint& p : loop.statePoints) {
      out += line({intCell(static_cast<long long>(li)), loop.loopId, loop.refrigerant, p.id,
                   p.label, num(ca::toBar(p.P)), num(ca::toC(p.T)), num(ca::toKJkg(p.h)),
                   num(ca::toKJkg(p.s)), num(p.rho), num(p.quality)});
    }
  }
  return out;
}

// ---------------------------------------------------------------------------------------------
std::string cycleSummaryCsv(const cryo::SystemResult& result, const ExportStamp& stamp,
                            bool bom) {
  std::string out = head(stamp, kTableCycleSummary, bom, kSummaryHeader);

  summaryRow(out, "system", "net_capacity", num(result.netCapacity), "W");
  summaryRow(out, "system", "system_COP", num(result.systemCOP), "");
  summaryRow(out, "system", "compressor_power", num(ca::totalCompressorPower(result)), "W");
  if (result.cascadeQ.has_value()) summaryRow(out, "system", "cascade_Q", num(*result.cascadeQ), "W");
  summaryRow(out, "system", "iterations", intCell(result.iterations), "");
  summaryRow(out, "system", "residual", num(result.residual), "");

  for (std::size_t li = 0; li < result.loops.size(); ++li) {
    const cryo::LoopResult& l = result.loops[li];
    const std::string scope = "loop" + std::to_string(li) + ":" + l.loopId;
    summaryRow(out, scope, "Te", num(ca::toC(l.Te)), "C");
    summaryRow(out, scope, "Tc", num(ca::toC(l.Tc)), "C");
    summaryRow(out, scope, "Pe", num(ca::toBar(l.Pe)), "bar");
    summaryRow(out, scope, "Pc", num(ca::toBar(l.Pc)), "bar");
    summaryRow(out, scope, "mass_flow", num(ca::toGs(l.massFlow)), "g/s");
    summaryRow(out, scope, "pressure_ratio", num(l.pressureRatio), "");
    summaryRow(out, scope, "discharge_T", num(ca::toC(l.dischargeT)), "C");
    summaryRow(out, scope, "suction_superheat", num(l.suctionSuperheat), "K");
    summaryRow(out, scope, "subcooling", num(l.subcooling), "K");
    if (l.qSuctionHX.has_value()) summaryRow(out, scope, "Q_suction_HX", num(*l.qSuctionHX), "W");
    if (l.TevapOut.has_value())
      summaryRow(out, scope, "evap_outlet_superheat", num(*l.TevapOut - l.Te), "K");
    summaryRow(out, scope, "COP", num(l.COP), "");
    summaryRow(out, scope, "Q_evap", num(l.Qevap), "W");
    summaryRow(out, scope, "W_comp", num(l.Wcomp), "W");
    summaryRow(out, scope, "Q_cond", num(l.Qcond), "W");
  }

  for (const ca::TaggedWarning& tw : ca::collectDisplayWarnings(result))
    warningRow(out, tw.warning, tw.source + ": " + tw.warning.message);
  return out;
}

// ---------------------------------------------------------------------------------------------
std::string plateSummaryCsv(const cryo::PlateSimResult& result, const ExportStamp& stamp,
                            bool bom) {
  std::string out = head(stamp, kTablePlateSummary, bom, kSummaryHeader);

  summaryRow(out, "plate", "T_max", num(ca::toC(result.Tmax)), "C");
  summaryRow(out, "plate", "T_max_x", num(ca::toMm(result.TmaxLocation[0])), "mm");
  summaryRow(out, "plate", "T_max_y", num(ca::toMm(result.TmaxLocation[1])), "mm");
  summaryRow(out, "plate", "T_max_z", num(ca::toMm(result.TmaxLocation[2])), "mm");
  summaryRow(out, "plate", "T_base_avg", num(ca::toC(result.TbaseAvg)), "C");
  summaryRow(out, "plate", "R_jc", num(result.Rjc), "K/W");
  summaryRow(out, "plate", "dT_to_coolant", num(result.Rjc * result.totalPower), "K");
  summaryRow(out, "plate", "total_power", num(result.totalPower), "W");
  summaryRow(out, "plate", "wetted_area", num(result.wettedArea * 1e4), "cm2");
  summaryRow(out, "plate", "energy_balance", num(result.energyBalance.relError * 100.0), "%");
  summaryRow(out, "plate", "Q_in", num(result.energyBalance.Qin), "W");
  summaryRow(out, "plate", "Q_out", num(result.energyBalance.Qout), "W");
  summaryRow(out, "plate", "iterations", intCell(result.iterations), "");
  summaryRow(out, "plate", "residual", num(result.residual), "");

  if (result.channels.has_value()) {
    const cryo::PlateChannelsResult& ch = *result.channels;
    summaryRow(out, "channels", "converged", ca::csvBool(ch.converged), "");
    summaryRow(out, "channels", "total_dP", num(ca::toKPa(ch.totalDP)), "kPa");
    summaryRow(out, "channels", "duty", num(ch.duty), "W");
    // Result-level, as the panel's "Mixed exit" row: T when sensible (if the engine set it), else SH.
    if (ui::isSensiblePhase(ch.phase)) {
      if (ch.mixedExitTemperature.has_value())
        summaryRow(out, "channels", "mixed_exit_T", num(ca::toC(*ch.mixedExitTemperature)), "C");
    } else {
      summaryRow(out, "channels", "mixed_exit_superheat", num(ch.mixedExitSuperheat), "K");
    }
    summaryRow(out, "channels", "outer_iterations", intCell(ch.outerIterations), "");

    for (const cryo::ChannelResult& c : ch.channels) {
      const std::string scope = "channel" + std::to_string(c.id);
      summaryRow(out, scope, "mdot", num(ca::toGs(c.mdot)), "g/s");
      summaryRow(out, scope, "dP", num(ca::toKPa(c.dP)), "kPa");
      if (ui::isSensibleChannel(c, ch)) {
        // The sensible exit is a temperature: the last Tf value; no quality or superheat.
        summaryRow(out, scope, "exit_T", c.Tf.empty() ? "" : num(ca::toC(c.Tf.back())), "C");
      } else {
        if (c.exitQuality.has_value()) summaryRow(out, scope, "exit_quality", num(*c.exitQuality), "");
        summaryRow(out, scope, "exit_superheat", num(c.exitSuperheat), "K");
      }
      summaryRow(out, scope, "dryout", ca::csvBool(c.dryout), "");
      summaryRow(out, scope, "dryout_margin", num(c.dryoutMarginK), "K");
      summaryRow(out, scope, "h_mean", num(c.hMean), "W/m2K");
      summaryRow(out, scope, "charge", num(c.charge * 1e3), "g");
      summaryRow(out, scope, "length", num(ca::toMm(c.length)), "mm");
      // E18 2D.7: the pressure-drop split, directly after length, only where the channel carries
      // dPParts (the panel's helper, so screen and file agree; never computed here).
      if (const auto split = ui::channelDpSplit(c))
        for (const ui::ChannelDpSplitPart& part : *split)
          summaryRow(out, scope, part.quantity, num(ca::toKPa(part.pascals)), "kPa");
    }
  }

  if (result.tecStages) {
    for (std::size_t i = 0; i < result.tecStages->size(); ++i) {
      const auto& stage = (*result.tecStages)[i];
      const std::string scope = "tec" + std::to_string(i);
      const std::string label = stage.label.value_or("");
      summaryRow(out, scope, "cold_load", num(stage.Qc), "W", label);
      summaryRow(out, scope, "electrical_input", num(stage.powerElec), "W", label);
      summaryRow(out, scope, "heat_to_plate", num(stage.Qh), "W", label);
      summaryRow(out, scope, "cold_face_T", num(ca::toC(stage.Tc)), "C", label);
      summaryRow(out, scope, "hot_face_T", num(ca::toC(stage.Th)), "C", label);
    }
  }

  if (result.solveForResult.has_value()) {
    const cryo::SolveForResult& sf = *result.solveForResult;
    summaryRow(out, "solve_for", "allowable_power", num(sf.allowablePower), "W");
    summaryRow(out, "solve_for", "achieved_junction_T",
               sf.achievedJunctionTemp.has_value() ? num(ca::toC(*sf.achievedJunctionTemp)) : "",
               "C");
    summaryRow(out, "solve_for", "converged", ca::csvBool(sf.converged), "");
    summaryRow(out, "solve_for", "solves", intCell(sf.solves), "");
    if (sf.loop) {
      if (sf.bindingConstraint)
        summaryRow(out, "solve_for", "binding_constraint", *sf.bindingConstraint, "");
      if (sf.loop->capacity)
        summaryRow(out, "solve_for", "total_loop_capacity", num(sf.loop->capacity), "W");
      if (sf.loop->cycleConverged)
        summaryRow(out, "solve_for", "evaporating_T", num(ca::toC(sf.loop->poolTemp)), "C");
    }
  }

  for (const cryo::SimWarning& w : result.warnings) warningRow(out, w, w.message);
  return out;
}

// ---------------------------------------------------------------------------------------------
std::string plateChannelMarchCsv(const cryo::PlateSimResult& result, const ExportStamp& stamp,
                                 bool bom) {
  std::string out = head(stamp, kTablePlateChannelMarch, bom,
                         "channel_id,bin,s_mm,T_fluid_C,P_bar,quality,h_W_per_m2K,"
                         "q_wall_W_per_cm2\n");
  if (!result.channels.has_value()) return out;
  // A per-bin vector shorter than s gives an empty field.
  const auto at = [](const std::vector<double>& v, std::size_t i,
                     double (*convert)(double)) -> Cell {
    if (i >= v.size()) return Cell();
    return num(convert != nullptr ? convert(v[i]) : v[i]);
  };
  for (const cryo::ChannelResult& c : result.channels->channels) {
    // quality only on a channel that is not sensible (the panel's rule, per channel).
    const bool sensible = ui::isSensibleChannel(c, *result.channels);
    for (std::size_t i = 0; i < c.s.size(); ++i) {
      out += line({intCell(c.id), intCell(static_cast<long long>(i)), num(ca::toMm(c.s[i])),
                   at(c.Tf, i, ca::toC), at(c.P, i, ca::toBar), sensible ? "" : at(c.x, i, nullptr),
                   at(c.h, i, nullptr),
                   at(c.qpp, i, [](double w) { return w / 1e4; })});
    }
  }
  return out;
}

// ---------------------------------------------------------------------------------------------
std::string plateSourcesCsv(const cryo::PlateSimResult& result,
                            const cryo::app::PlateResultPresentationProvenance* provenance,
                            const ExportStamp& stamp, bool bom) {
  std::string out = head(stamp, kTablePlateSources, bom,
                         "kind,key,applied_power_W,cell_count,T_base_avg_C,T_junction_avg_C,"
                         "T_junction_peak_C,T_mean_C,T_mating_avg_C,R_contact_Kmm2_per_W,"
                         "interface_drop_K,landed_area_mm2,flux_W_per_cm2,depth_cells,note\n");
  // One row in the 15-column layout; unnamed columns stay empty.
  struct Cols {
    Cell key, power, cells, tBase, tJAvg, tJPeak, tMean, tMating, rContact, drop, area, flux,
        depth, note;
  };
  const auto emit = [&out](const char* kind, const Cols& c) {
    out += line({kind, c.key, c.power, c.cells, c.tBase, c.tJAvg, c.tJPeak, c.tMean, c.tMating,
                 c.rContact, c.drop, c.area, c.flux, c.depth, c.note});
  };

  // estimate — the junction rows the panel shows (presentPlateResults): uniform results only,
  // with the same guards and the same skip of a non -z face load. A mirror, not a shared helper.
  if (!result.adaptive && provenance != nullptr && !result.solid.empty() &&
      result.T.size() == result.solid.size()) {
    const std::vector<ca::JunctionEstimate> junctions = ca::junctionEstimates(
        result.grid, result.solid, result.T, result.grid.origin, provenance->loadSources);
    for (std::size_t si = 0; si < junctions.size(); ++si) {
      const cryo::HeatSourceRect& source = provenance->loadSources[si];
      if (source.tec || (source.face && *source.face != cryo::LoadFaceDir::NegZ)) continue;
      const ca::JunctionEstimate& j = junctions[si];
      Cols c;
      c.key = j.label;
      c.cells = intCell(j.columns);
      c.tJAvg = j.columns > 0 ? num(ca::toC(j.meanT)) : "";
      emit("estimate", c);
    }
  }

  if (result.contactSources.has_value()) {
    for (std::size_t i = 0; i < result.contactSources->size(); ++i) {
      const cryo::ContactSourceResult& s = (*result.contactSources)[i];
      Cols c;
      c.key = s.label.has_value() && !s.label->empty() ? *s.label
                                                        : "source " + std::to_string(i + 1);
      c.power = num(s.appliedPower);
      c.tBase = num(ca::toC(s.TbaseAvg));
      c.tJAvg = num(ca::toC(s.junctionTemp));
      c.tJPeak = num(ca::toC(s.junctionTempPeak));
      c.rContact = num(s.contactResistance);
      if (s.onIhs.has_value() && *s.onIhs) c.note = "on IHS";
      emit("contact", c);
    }
  }

  if (result.sourceBodies.has_value()) {
    for (const cryo::SourceBodyResult& b : *result.sourceBodies) {
      Cols c;
      c.key = b.id;
      c.power = num(b.appliedPower);
      c.cells = intCell(b.cellCount);
      if (b.cellCount == 0) {
        c.note = "not placed";  // no temperatures: the body has no cells to read them from
      } else {
        c.tJPeak = num(ca::toC(b.junctionTemp));
        c.tMean = num(ca::toC(b.TmeanBody));
        c.tMating = num(ca::toC(b.TmatingAvg));
        c.note = b.fidelity;
      }
      if (b.interfaceR.has_value()) {
        c.rContact = num(*b.interfaceR);
        c.drop = num(b.interfaceDrop);
      }
      emit("body", c);
    }
  }

  if (result.loadPlacements.has_value()) {
    for (const cryo::LoadPlacementResult& p : *result.loadPlacements) {
      Cols c;
      c.key = p.key + " (" + p.kind + ")";
      c.power = num(p.appliedPower);
      c.cells = intCell(p.cellCount);
      c.area = num(p.landedArea * 1e6);
      c.flux = num(p.fluxDensity / 1e4);
      // The panel names layers only for uniform results; adaptive placements count leaves.
      if (!result.adaptive) c.depth = intCell(p.depthSpanCells);
      emit("placement", c);
    }
  }
  return out;
}

}  // namespace cryostudio
