// ============================================================================================
// export_tables_test.cpp — E17 1C.2 acceptance test 5 (spec 1C): the CSV builders.
//
// Hand-built results: a two-loop SystemResult and a PlateSimResult carrying a NaN TbaseAvg, a
// contact source labelled 'die "A", left', a body, a placement and a warning. Pins the file head
// (BOM, '# format: cryostudio-export-1', the table line), each header row, row order and units,
// CSV quoting, empty non-finite fields, and the bom=false file.
//
// plate_summary also carries the channels and channel<id> rows, and plate_channel_march is
// pinned on one result holding a two-phase channel of 3 bins and a supercritical channel of 5
// bins: 8 data rows, quality on the 3 two-phase rows only (the sensible-phase rule is per channel,
// [F] ruling 18, shared with the Plate results panel through ui::isSensibleChannel).
//
// E18 2D.7 (spec 2D acceptance test 6): plate_summary's dP_friction, dP_ports and dP_accel rows,
// in kPa, directly after the length row of each channel that carries dPParts, read through
// ui::channelDpSplit; none on a two-phase, supercritical or floored channel; every other row
// unchanged and the format line still cryostudio-export-1.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/types.hpp"
#include "export_stamp.hpp"
#include "export_tables.hpp"
#include "ui/platelab/results_panel_model.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

const std::string kBom = "\xEF\xBB\xBF";

std::vector<std::string> lines(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  std::string l;
  while (std::getline(in, l)) out.push_back(l);
  return out;
}

/// The lines after the stamp block (the first line that does not start with '#', BOM skipped).
std::vector<std::string> body(const std::string& csv) {
  std::vector<std::string> all = lines(csv);
  if (!all.empty() && all[0].rfind(kBom, 0) == 0) all[0] = all[0].substr(3);
  std::size_t i = 0;
  while (i < all.size() && !all[i].empty() && all[i][0] == '#') ++i;
  return std::vector<std::string>(all.begin() + static_cast<std::ptrdiff_t>(i), all.end());
}

/// Bounds-checked line read: a builder that returned too few lines makes the check print FAIL
/// instead of crashing the test.
std::string at(const std::vector<std::string>& v, std::size_t i) {
  return i < v.size() ? v[i] : std::string("<missing line ") + std::to_string(i) + ">";
}

bool startsWithEnvelope(const std::string& csv, const std::string& table) {
  return csv.rfind(kBom + "# format: cryostudio-export-1\n# table: " + table + "\n", 0) == 0;
}

bool hasRow(const std::vector<std::string>& rows, const std::string& prefix) {
  for (const std::string& r : rows)
    if (r.rfind(prefix, 0) == 0) return true;
  return false;
}

/// Find the data row whose first two cells are scope,quantity.
std::string findRow(const std::vector<std::string>& rows, const std::string& prefix) {
  for (const std::string& r : rows)
    if (r.rfind(prefix, 0) == 0) return r;
  return "<missing " + prefix + ">";
}

cryostudio::ExportStamp testStamp() {
  cryostudio::ExportStamp s;
  s.appVersion = "9.9.9";
  s.commit = "unknown";
  s.engineVersion = "engine-x";
  s.inputHash = "fnv1a64:0123456789abcdef";
  s.inputsCurrent = false;
  s.mesh = "none";
  s.exportedUtc = "2026-11-17T12:00:00Z";
  return s;
}

cryo::StatePoint sp(const char* id, const char* label, double P, double T, double h, double s,
                    double rho, std::optional<double> q) {
  cryo::StatePoint p;
  p.id = id;
  p.label = label;
  p.P = P;
  p.T = T;
  p.h = h;
  p.s = s;
  p.rho = rho;
  p.quality = q;
  return p;
}

cryo::SystemResult twoLoopResult() {
  cryo::SystemResult r;
  r.ok = true;
  r.netCapacity = 1500.0;
  r.systemCOP = 1.25;
  r.cascadeQ = 2000.0;
  r.iterations = 7;
  r.residual = 1e-9;
  cryo::LoopResult low;
  low.loopId = "low";
  low.refrigerant = "R23";
  low.Pe = 2.0e5;
  low.Pc = 6.0e5;
  low.Te = 250.0;
  low.Tc = 300.0;
  low.massFlow = 0.0125;
  low.Qevap = 1500.0;
  low.Qcond = 2300.0;
  low.Wcomp = 800.0;
  low.COP = 1.875;
  low.pressureRatio = 3.0;
  low.dischargeT = 350.0;
  low.suctionSuperheat = 10.0;
  low.subcooling = 5.0;
  low.statePoints = {sp("1", "suction", 2.0e5, 260.0, 4.0e5, 2.0e3, 9.5, std::nullopt),
                     sp("4", "evap in", 2.0e5, 250.0, 2.0e5, 1.0e3, 40.0, 0.25)};
  low.qSuctionHX = 12.5;
  low.TevapOut = 255.0;
  cryo::LoopResult high;
  high.loopId = "high, stage \"2\"";  // a loop id that needs quoting
  high.refrigerant = "R290";
  high.Wcomp = 400.0;
  high.COP = kNaN;
  high.statePoints = {sp("1", "suction", 1.0e5, 280.0, 5.0e5, 2.5e3, 2.0, std::nullopt)};
  r.loops = {low, high};
  r.warnings = {{"HIGH_DISCHARGE_TEMP", cryo::WarningSeverity::Warning, "hot, very hot"}};
  return r;
}

}  // namespace

int main() {
  const cryostudio::ExportStamp stamp = testStamp();

  // ---- cycle_state_points -----------------------------------------------------------------
  {
    const cryo::SystemResult r = twoLoopResult();
    const std::string csv = cryostudio::cycleStatePointsCsv(r, stamp);
    check(startsWithEnvelope(csv, "cycle_state_points"), "points: BOM, format line, table line");
    check(csv.find("# input_hash: fnv1a64:0123456789abcdef\n") != std::string::npos,
          "points: the stamp block carries the caller's stamp");
    check(csv.find("# inputs_current: false\n") != std::string::npos, "points: inputs_current");
    const std::vector<std::string> rows = body(csv);
    check(rows.size() == 1 + 3, "points: header + 3 state point rows over both loops");
    check(at(rows, 0) == "loop_index,loop_id,refrigerant,point_id,label,P_bar,T_C,h_kJ_per_kg,"
                     "s_kJ_per_kgK,rho_kg_per_m3,quality",
          "points: header equals the doc");
    check(at(rows, 1) == "0,low,R23,1,suction,2,-13.149999999999977,400,2,9.5,",
          "points: row 1 in screen units, quality empty for single-phase: " + at(rows, 1));
    check(at(rows, 2) == "0,low,R23,4,evap in,2,-23.149999999999977,200,1,40,0.25",
          "points: row 2 carries the quality: " + at(rows, 2));
    check(at(rows, 3).rfind("1,\"high, stage \"\"2\"\"\",R290,1,suction,1,", 0) == 0,
          "points: the second loop has loop_index 1 and a quoted id: " + at(rows, 3));
    check(cryostudio::cycleStatePointsCsv(r, stamp) == csv, "points: deterministic");
    const std::string noBom = cryostudio::cycleStatePointsCsv(r, stamp, false);
    check(!noBom.empty() && noBom[0] == '#', "points: bom=false starts with '#'");
    check(kBom + noBom == csv, "points: bom=false differs only by the BOM");
  }

  // ---- cycle_summary ----------------------------------------------------------------------
  {
    const cryo::SystemResult r = twoLoopResult();
    const std::string csv = cryostudio::cycleSummaryCsv(r, stamp);
    check(startsWithEnvelope(csv, "cycle_summary"), "summary: envelope");
    const std::vector<std::string> rows = body(csv);
    check(at(rows, 0) == "scope,quantity,value,unit,note", "summary: header equals the doc");
    check(findRow(rows, "system,net_capacity,") == "system,net_capacity,1500,W,",
          "summary: net_capacity in W");
    check(findRow(rows, "system,compressor_power,") == "system,compressor_power,1200,W,",
          "summary: compressor_power is the sum of Wcomp");
    check(findRow(rows, "system,cascade_Q,") == "system,cascade_Q,2000,W,", "summary: cascade_Q");
    check(findRow(rows, "system,iterations,") == "system,iterations,7,,", "summary: iterations");
    check(findRow(rows, "loop0:low,Te,") == "loop0:low,Te,-23.149999999999977,C,",
          "summary: Te in C");
    check(findRow(rows, "loop0:low,Pe,") == "loop0:low,Pe,2,bar,", "summary: Pe in bar");
    check(findRow(rows, "loop0:low,mass_flow,") == "loop0:low,mass_flow,12.5,g/s,",
          "summary: mass_flow in g/s");
    check(findRow(rows, "loop0:low,suction_superheat,") == "loop0:low,suction_superheat,10,K,",
          "summary: superheat stays in K");
    check(findRow(rows, "loop0:low,Q_suction_HX,") == "loop0:low,Q_suction_HX,12.5,W,",
          "summary: Q_suction_HX when present");
    check(findRow(rows, "loop0:low,evap_outlet_superheat,") ==
              "loop0:low,evap_outlet_superheat,5,K,",
          "summary: evap_outlet_superheat is TevapOut minus Te");
    check(findRow(rows, "\"loop1:high, stage \"\"2\"\"\",COP,") ==
              "\"loop1:high, stage \"\"2\"\"\",COP,,,",
          "summary: a NaN COP is an empty field, the scope is quoted");
    bool hasHxOnLoop1 = false;
    for (const std::string& row : rows)
      if (row.find("Q_suction_HX") != std::string::npos && row.find("loop1") != std::string::npos)
        hasHxOnLoop1 = true;
    check(!hasHxOnLoop1, "summary: no Q_suction_HX row when absent");
    check(findRow(rows, "warning,HIGH_DISCHARGE_TEMP,") ==
              "warning,HIGH_DISCHARGE_TEMP,warning,,\"System: hot, very hot\"",
          "summary: warning row: " + findRow(rows, "warning,HIGH_DISCHARGE_TEMP,"));
    check(rows.back().rfind("warning,", 0) == 0, "summary: warning rows come last");
    for (const std::string& row : rows)
      if (row.rfind("loop", 0) == 0 || row.rfind("system", 0) == 0)
        check(row.find("nan") == std::string::npos, "summary: no 'nan' text: " + row);
  }

  // ---- plate_summary (no channels) --------------------------------------------------------
  cryo::PlateSimResult plate;
  plate.ok = true;
  plate.Tmax = 350.0;
  plate.TmaxLocation = {0.001, 0.002, 0.0005};
  plate.TbaseAvg = kNaN;
  plate.Rjc = 0.05;
  plate.totalPower = 200.0;
  plate.wettedArea = 0.0012;
  plate.energyBalance = {200.0, 199.5, 0.0025};
  plate.iterations = 42;
  plate.residual = 1e-6;
  plate.warnings = {{"LOAD_FOOTPRINT_QUANTIZED", cryo::WarningSeverity::Info, "landed, \"approx\""}};
  {
    cryo::SolveForResult sf;
    sf.converged = true;
    sf.solves = 5;
    sf.allowablePower = 250.0;
    sf.achievedJunctionTemp = 358.15;
    plate.solveForResult = sf;
    const std::string csv = cryostudio::plateSummaryCsv(plate, stamp);
    check(startsWithEnvelope(csv, "plate_summary"), "plate: envelope");
    const std::vector<std::string> rows = body(csv);
    check(at(rows, 0) == "scope,quantity,value,unit,note", "plate: header equals the doc");
    check(findRow(rows, "plate,T_max,") == "plate,T_max,76.850000000000023,C,", "plate: T_max in C");
    check(findRow(rows, "plate,T_max_x,") == "plate,T_max_x,1,mm,", "plate: T_max_x in mm");
    check(findRow(rows, "plate,T_max_y,") == "plate,T_max_y,2,mm,", "plate: T_max_y in mm");
    check(findRow(rows, "plate,T_base_avg,") == "plate,T_base_avg,,C,",
          "plate: the NaN TbaseAvg is an empty field");
    check(findRow(rows, "plate,R_jc,") == "plate,R_jc,0.050000000000000003,K/W,", "plate: R_jc");
    check(findRow(rows, "plate,dT_to_coolant,") == "plate,dT_to_coolant,10,K,",
          "plate: dT_to_coolant is Rjc times totalPower");
    const std::string wetted = findRow(rows, "plate,wetted_area,");
    check(std::abs(std::strtod(wetted.c_str() + 18, nullptr) - 12.0) < 1e-12 &&
              wetted.size() > 5 && wetted.substr(wetted.size() - 5) == ",cm2,",
          "plate: wetted_area in cm2: " + wetted);
    check(findRow(rows, "plate,energy_balance,").find(",%,") != std::string::npos,
          "plate: energy_balance in %");
    check(findRow(rows, "plate,iterations,") == "plate,iterations,42,,", "plate: iterations");
    check(findRow(rows, "solve_for,allowable_power,") == "solve_for,allowable_power,250,W,",
          "plate: solve_for allowable_power");
    check(findRow(rows, "solve_for,achieved_junction_T,") ==
              "solve_for,achieved_junction_T,85,C,",
          "plate: solve_for achieved_junction_T in C: " +
              findRow(rows, "solve_for,achieved_junction_T,"));
    check(findRow(rows, "solve_for,converged,") == "solve_for,converged,true,,",
          "plate: converged is true or false");
    check(findRow(rows, "solve_for,solves,") == "solve_for,solves,5,,", "plate: solves");
    check(rows.back() == "warning,LOAD_FOOTPRINT_QUANTIZED,info,,\"landed, \"\"approx\"\"\"",
          "plate: warning row, quoted note: " + rows.back());
    plate.solveForResult.reset();
    check(body(cryostudio::plateSummaryCsv(plate, stamp)).size() == 1 + 14 + 1,
          "plate: header + 14 plate rows + 1 warning without solve_for or channels");
  }

  // ---- plate_sources ----------------------------------------------------------------------
  {
    plate.grid.nx = 2;
    plate.grid.ny = 1;
    plate.grid.nz = 1;
    plate.grid.dx = 1e-3;
    plate.solid = {1, 1};
    plate.T = {300.0f, 310.0f};
    cryo::app::PlateResultPresentationProvenance prov;
    cryo::HeatSourceRect a;
    a.x = 0;
    a.y = 0;
    a.w = 2e-3;
    a.d = 1e-3;
    a.label = "die \"A\", left";
    cryo::HeatSourceRect side = a;
    side.label = "side load";
    side.face = cryo::LoadFaceDir::PosZ;
    cryo::HeatSourceRect unlabeled = a;
    unlabeled.label.reset();
    prov.loadSources = {a, side, unlabeled};

    cryo::ContactSourceResult c1;
    c1.label = "die \"A\", left";
    c1.TbaseAvg = 330.0;
    c1.appliedPower = 100.0;
    c1.contactResistance = 20.0;
    c1.junctionTemp = 340.0;
    c1.junctionTempPeak = 345.0;
    c1.onIhs = true;
    cryo::ContactSourceResult c2;
    c2.TbaseAvg = kNaN;
    c2.appliedPower = 50.0;
    c2.junctionTemp = 335.0;
    c2.junctionTempPeak = 336.0;
    plate.contactSources = std::vector<cryo::ContactSourceResult>{c1, c2};

    cryo::SourceBodyResult placed;
    placed.id = "die1";
    placed.appliedPower = 80.0;
    placed.cellCount = 12;
    placed.TmeanBody = 341.0;
    placed.TpeakBody = 343.0;
    placed.TmatingAvg = 338.0;
    placed.interfaceR = 15.0;
    placed.interfaceDrop = 1.5;
    placed.junctionTemp = 343.0;
    cryo::SourceBodyResult missing;
    missing.id = "die2";
    missing.cellCount = 0;
    missing.TmeanBody = kNaN;
    plate.sourceBodies = std::vector<cryo::SourceBodyResult>{placed, missing};

    cryo::LoadPlacementResult lp;
    lp.key = "die1.top";
    lp.kind = "region";
    lp.appliedPower = 80.0;
    lp.cellCount = 12;
    lp.landedArea = 2.0e-5;
    lp.fluxDensity = 4.0e6;
    lp.depthSpanCells = 3;
    plate.loadPlacements = std::vector<cryo::LoadPlacementResult>{lp};

    const std::string csv = cryostudio::plateSourcesCsv(plate, &prov, stamp);
    check(startsWithEnvelope(csv, "plate_sources"), "sources: envelope");
    const std::vector<std::string> rows = body(csv);
    check(at(rows, 0) == "kind,key,applied_power_W,cell_count,T_base_avg_C,T_junction_avg_C,"
                     "T_junction_peak_C,T_mean_C,T_mating_avg_C,R_contact_Kmm2_per_W,"
                     "interface_drop_K,landed_area_mm2,flux_W_per_cm2,depth_cells,note",
          "sources: header equals the doc");
    // estimate rows: the PosZ face load is skipped, as the panel skips it.
    check(at(rows, 1) == "estimate,\"die \"\"A\"\", left\",,2,,31.850000000000023,,,,,,,,,",
          "sources: estimate row, label quoted: " + at(rows, 1));
    check(at(rows, 2) == "estimate,source 3,,2,,31.850000000000023,,,,,,,,,",
          "sources: the unlabelled estimate keeps its source index: " + at(rows, 2));
    check(at(rows, 3) == "contact,\"die \"\"A\"\", left\",100,,56.850000000000023,66.850000000000023,"
                     "71.850000000000023,,,20,,,,,on IHS",
          "sources: contact row with the quoted label: " + at(rows, 3));
    check(at(rows, 4) == "contact,source 2,50,,,61.850000000000023,62.850000000000023,,,0,,,,,",
          "sources: unlabelled contact counts from 1, NaN base is empty: " + at(rows, 4));
    check(at(rows, 5) == "body,die1,80,12,,,69.850000000000023,67.850000000000023,64.850000000000023,"
                     "15,1.5,,,,p0-geometry",
          "sources: body row: " + at(rows, 5));
    check(at(rows, 6) == "body,die2,0,0,,,,,,,,,,,not placed", "sources: unplaced body: " + at(rows, 6));
    check(at(rows, 7) == "placement,die1.top (region),80,12,,,,,,,,20,400,3,",
          "sources: placement row in mm2 and W/cm2: " + at(rows, 7));
    check(rows.size() == 8, "sources: header + 2 estimate + 2 contact + 2 body + 1 placement");

    // No provenance: no estimate rows. Adaptive results: none either, and no depth cells.
    const std::vector<std::string> noProv = body(cryostudio::plateSourcesCsv(plate, nullptr, stamp));
    check(noProv.size() == 6 && noProv[1].rfind("contact,", 0) == 0,
          "sources: no provenance, no estimate rows");

    const std::string noBom = cryostudio::plateSourcesCsv(plate, &prov, stamp, false);
    check(!noBom.empty() && noBom[0] == '#', "sources: bom=false starts with '#'");
  }

  // ---- channels: plate_summary rows and plate_channel_march --------------------------------
  {
    cryo::PlateChannelsResult ch;
    ch.converged = true;
    ch.totalDP = 12000.0;
    ch.duty = 180.0;
    ch.mixedExitSuperheat = 3.5;
    ch.outerIterations = 7;
    // No result-level phase: the supercritical channel carries its own.
    cryo::ChannelResult two;
    two.id = 0;
    two.length = 0.05;
    two.mdot = 0.002;
    two.dP = 12000.0;
    two.exitQuality = 0.6;
    two.exitSuperheat = 0.0;
    two.dryout = true;
    two.dryoutMarginK = -1.5;
    two.hMean = 8000.0;
    two.charge = 0.0004;
    two.s = {0.0, 0.01, 0.02};
    two.h = {1000.0, 2000.0, 3000.0};
    two.x = {0.1, 0.2, 0.3};
    two.P = {3.0e5, 2.9e5, 2.8e5};
    two.Tf = {273.15, 274.15, 275.15};
    two.qpp = {1.0e4, 2.0e4, 3.0e4};
    cryo::ChannelResult sc;
    sc.id = 1;
    sc.length = 0.04;
    sc.mdot = 0.001;
    sc.dP = 9000.0;
    sc.hMean = 5000.0;
    sc.charge = 0.0002;
    sc.phase = cryo::ChannelPhase::Supercritical;
    sc.s = {0.0, 0.01, 0.02, 0.03, 0.04};
    sc.h = {1, 2, 3, 4, 5};
    sc.x = {0.0, 0.0, 0.0, 0.0, 0.0};  // never written: the channel is sensible
    sc.P = {8.0e5, 8.0e5, 8.0e5, 8.0e5, 8.0e5};
    sc.Tf = {300.0, 301.0, 302.0, 303.0, 313.15};
    sc.qpp = {1.0e4, 1.0e4, 1.0e4, 1.0e4};  // one bin short: the last cell is empty
    ch.channels = {two, sc};
    plate.channels = ch;
    plate.solveForResult.reset();

    // The helper: per channel, falling back to the result level.
    check(!cryostudio::ui::isSensibleChannel(two, ch), "helper: a channel with no phase is not sensible");
    check(cryostudio::ui::isSensibleChannel(sc, ch), "helper: a supercritical channel is sensible");
    cryo::PlateChannelsResult sp = ch;
    sp.phase = cryo::ChannelPhase::SinglePhase;
    check(cryostudio::ui::isSensibleChannel(sp.channels[0], sp),
          "helper: a channel with no phase falls back to the result's phase");
    check(!cryostudio::ui::isSensiblePhase(cryo::ChannelPhase::TwoPhase) &&
              !cryostudio::ui::isSensiblePhase(std::nullopt) &&
              cryostudio::ui::isSensiblePhase(cryo::ChannelPhase::SinglePhase),
          "helper: TwoPhase and absent are not sensible");

    const std::string summary = cryostudio::plateSummaryCsv(plate, stamp);
    const std::vector<std::string> rows = body(summary);
    check(findRow(rows, "channels,converged,") == "channels,converged,true,,", "channels: converged");
    check(findRow(rows, "channels,total_dP,") == "channels,total_dP,12,kPa,", "channels: total_dP kPa");
    check(findRow(rows, "channels,duty,") == "channels,duty,180,W,", "channels: duty");
    check(findRow(rows, "channels,mixed_exit_superheat,") == "channels,mixed_exit_superheat,3.5,K,",
          "channels: two-phase result-level mixed exit is a superheat");
    check(!hasRow(rows, "channels,mixed_exit_T,"), "channels: no mixed_exit_T when not sensible");
    check(findRow(rows, "channels,outer_iterations,") == "channels,outer_iterations,7,,", "channels: iterations");
    check(findRow(rows, "channel0,exit_quality,") == "channel0,exit_quality,0.59999999999999998,,",
          "channel0: exit_quality: " + findRow(rows, "channel0,exit_quality,"));
    check(findRow(rows, "channel0,exit_superheat,") == "channel0,exit_superheat,0,K,", "channel0: exit_superheat");
    check(!hasRow(rows, "channel0,exit_T,"), "channel0: no exit_T on a two-phase channel");
    check(findRow(rows, "channel0,mdot,") == "channel0,mdot,2,g/s,", "channel0: mdot in g/s");
    check(findRow(rows, "channel0,dP,") == "channel0,dP,12,kPa,", "channel0: dP in kPa");
    check(findRow(rows, "channel0,dryout,") == "channel0,dryout,true,,", "channel0: dryout");
    check(findRow(rows, "channel0,dryout_margin,") == "channel0,dryout_margin,-1.5,K,", "channel0: margin");
    check(findRow(rows, "channel0,length,") == "channel0,length,50,mm,", "channel0: length in mm");
    check(findRow(rows, "channel1,exit_T,") == "channel1,exit_T,40,C,",
          "channel1: sensible exit is the last Tf in C: " + findRow(rows, "channel1,exit_T,"));
    check(!hasRow(rows, "channel1,exit_quality,") && !hasRow(rows, "channel1,exit_superheat,"),
          "channel1: no quality or superheat on a sensible channel");
    // Order: plate, channels, channel<id>, (solve_for), warning.
    std::size_t iPlate = 0, iCh = 0, iC0 = 0, iC1 = 0, iWarn = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
      if (rows[i].rfind("plate,iterations,", 0) == 0) iPlate = i;
      if (rows[i].rfind("channels,converged,", 0) == 0) iCh = i;
      if (rows[i].rfind("channel0,mdot,", 0) == 0) iC0 = i;
      if (rows[i].rfind("channel1,mdot,", 0) == 0) iC1 = i;
      if (rows[i].rfind("warning,", 0) == 0) iWarn = i;
    }
    check(iPlate < iCh && iCh < iC0 && iC0 < iC1 && iC1 < iWarn, "channels: row order");

    // A sensible result-level mixed exit T, in C.
    cryo::PlateSimResult sens = plate;
    sens.channels->phase = cryo::ChannelPhase::SinglePhase;
    sens.channels->mixedExitTemperature = 310.15;
    const std::vector<std::string> sRows = body(cryostudio::plateSummaryCsv(sens, stamp));
    check(findRow(sRows, "channels,mixed_exit_T,") == "channels,mixed_exit_T,37,C,",
          "channels: sensible mixed_exit_T in C: " + findRow(sRows, "channels,mixed_exit_T,"));
    check(!hasRow(sRows, "channels,mixed_exit_superheat,"), "channels: no superheat row when sensible");
    check(findRow(sRows, "channel0,exit_T,") == "channel0,exit_T,2,C,",
          "channels: the result's phase reaches a channel with none");

    // ---- E18 2D.7, spec 2D acceptance test 6: the dP split rows of plate_summary -------------
    // The two-phase and supercritical result above carries no dPParts, so no split row.
    for (const std::string& r : rows)
      check(r.find(",dP_friction,") == std::string::npos && r.find(",dP_ports,") == std::string::npos &&
                r.find(",dP_accel,") == std::string::npos,
            "2D split: a two-phase / supercritical summary has no split row: " + r);
    {
      // A single-phase result: channels 0 and 7 carry their split (the self-golden's channel 0 and
      // 4 values, Pa); channel 3 was floored, so it carries none ([F] rulings 30(c), 37).
      cryo::PlateChannelsResult spc;
      spc.phase = cryo::ChannelPhase::SinglePhase;
      spc.converged = true;
      spc.totalDP = 63.45687802216643;
      spc.duty = 200.0;
      spc.mixedExitTemperature = 302.39233509649534;
      spc.outerIterations = 4;
      cryo::ChannelResult a;
      a.id = 0;
      a.length = 0.054;
      a.mdot = 0.0039994147973697325;
      a.dP = 63.463736448204145;
      a.phase = cryo::ChannelPhase::SinglePhase;
      a.hMean = 2277.558000694113;
      a.Tf = {300.0, 302.4};
      a.dPParts = cryo::ChannelDpParts{30.50462684442503, 29.04082300102113, 3.9182866028439145};
      cryo::ChannelResult floored = a;
      floored.id = 3;
      floored.dP = 100000.0;
      floored.dPParts.reset();
      cryo::ChannelResult b = a;
      b.id = 7;
      b.dP = 63.467735007579904;
      b.dPParts = cryo::ChannelDpParts{30.51508196873442, 29.03551656293947, 3.9171364757711333};
      spc.channels = {a, floored, b};
      cryo::PlateSimResult spr = plate;
      spr.channels = spc;
      const std::string spCsv = cryostudio::plateSummaryCsv(spr, stamp);
      check(startsWithEnvelope(spCsv, "plate_summary"),
            "2D split: the format line stays cryostudio-export-1");
      const std::vector<std::string> sp = body(spCsv);
      const auto indexOf = [&sp](const std::string& prefix) -> std::size_t {
        for (std::size_t i = 0; i < sp.size(); ++i)
          if (sp[i].rfind(prefix, 0) == 0) return i;
        return sp.size();
      };
      const auto cell = [](const std::string& row, int index) {
        std::istringstream in(row);
        std::string c;
        for (int i = 0; i <= index && std::getline(in, c, ','); ++i) {
        }
        return c;
      };
      for (const cryo::ChannelResult* c : {&a, &b}) {
        const std::string scope = "channel" + std::to_string(c->id);
        const std::size_t len = indexOf(scope + ",length,");
        check(len + 3 < sp.size(), "2D split: " + scope + " has its length row and three after it");
        if (len + 3 >= sp.size()) continue;
        const char* quantities[3] = {"dP_friction", "dP_ports", "dP_accel"};
        const double parts[3] = {c->dPParts->friction, c->dPParts->ports, c->dPParts->acceleration};
        double sumKpa = 0.0;
        for (int k = 0; k < 3; ++k) {
          const std::string& r = sp[len + 1 + static_cast<std::size_t>(k)];
          const std::string prefix = scope + "," + quantities[k] + ",";
          check(r.rfind(prefix, 0) == 0 && r.size() > 5 && r.substr(r.size() - 5) == ",kPa,",
                "2D split: " + prefix + " directly after length, in kPa: " + r);
          const double v = std::strtod(cell(r, 2).c_str(), nullptr);
          check(v == parts[k] / 1e3, "2D split: " + prefix + " is the stored part in kPa: " + r);
          sumKpa += v;
        }
        const double dpKpa = std::strtod(cell(findRow(sp, scope + ",dP,"), 2).c_str(), nullptr);
        check(std::abs(sumKpa - dpKpa) <= 1e-4,
              "2D split: " + scope + " parts sum to its dP row within 0.1 Pa");
      }
      // The floored channel: no split, its length row followed by the next channel's first row.
      check(!hasRow(sp, "channel3,dP_friction,") && !hasRow(sp, "channel3,dP_ports,") &&
                !hasRow(sp, "channel3,dP_accel,"),
            "2D split: a channel without dPParts has no split rows");
      check(indexOf("channel3,length,") + 1 == indexOf("channel7,mdot,"),
            "2D split: the floored channel's length row is followed by the next channel");
      // Earlier rows unchanged: dropping the split rows gives the summary of the same result with
      // no dPParts anywhere, byte for byte.
      cryo::PlateSimResult noSplit = spr;
      for (cryo::ChannelResult& c : noSplit.channels->channels) c.dPParts.reset();
      std::string withoutRows;
      for (const std::string& l : lines(spCsv))
        if (l.find(",dP_friction,") == std::string::npos && l.find(",dP_ports,") == std::string::npos &&
            l.find(",dP_accel,") == std::string::npos)
          withoutRows += l + "\n";
      check(withoutRows == cryostudio::plateSummaryCsv(noSplit, stamp),
            "2D split: the rows are additive; every other row is unchanged");
      check(body(spCsv).size() == body(cryostudio::plateSummaryCsv(noSplit, stamp)).size() + 6,
            "2D split: exactly 3 rows for each of the 2 channels that carry dPParts");
    }

    // plate_channel_march
    const std::string march = cryostudio::plateChannelMarchCsv(plate, stamp);
    check(startsWithEnvelope(march, "plate_channel_march"), "march: envelope");
    const std::vector<std::string> m = body(march);
    check(at(m, 0) == "channel_id,bin,s_mm,T_fluid_C,P_bar,quality,h_W_per_m2K,q_wall_W_per_cm2",
          "march: header equals the doc");
    check(m.size() == 1 + 8, "march: 8 data rows (3 + 5 bins)");
    int filled = 0;
    for (std::size_t i = 1; i < m.size(); ++i) {
      std::vector<std::string> cells;
      std::istringstream in(m[i]);
      std::string cell;
      while (std::getline(in, cell, ',')) cells.push_back(cell);
      if (!m[i].empty() && m[i].back() == ',') cells.push_back("");
      check(cells.size() == 8, "march: 8 cells in " + m[i]);
      if (cells.size() != 8) continue;
      const bool twoPhaseRow = cells[0] == "0";
      check(cells[5].empty() == !twoPhaseRow, "march: quality filled on two-phase rows only: " + m[i]);
      if (!cells[5].empty()) ++filled;
    }
    check(filled == 3, "march: quality on exactly the 3 two-phase rows");
    check(at(m, 1) == "0,0,0,0,3,0.10000000000000001,1000,1", "march: first row: " + at(m, 1));
    check(at(m, 3) == "0,2,20,2,2.7999999999999998,0.29999999999999999,3000,3", "march: third row: " + at(m, 3));
    check(at(m, 4) == "1,0,0,26.850000000000023,8,,1,1", "march: sensible row, empty quality: " + at(m, 4));
    check(at(m, 8) == "1,4,40,40,8,,5,", "march: a short vector gives an empty field: " + at(m, 8));
    const std::string noBom = cryostudio::plateChannelMarchCsv(plate, stamp, false);
    check(!noBom.empty() && noBom[0] == '#', "march: bom=false starts with '#'");
    cryo::PlateSimResult none = plate;
    none.channels.reset();
    check(body(cryostudio::plateChannelMarchCsv(none, stamp)).size() == 1, "march: no channels, header only");
  }

  if (failures != 0) {
    std::fprintf(stderr, "export_tables_test: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("export_tables_test: ok");
  return 0;
}
