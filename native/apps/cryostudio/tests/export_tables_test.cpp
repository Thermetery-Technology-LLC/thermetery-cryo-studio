// ============================================================================================
// export_tables_test.cpp — E17 1C.2 acceptance test 5 (spec 1C): the CSV builders.
//
// Hand-built results: a two-loop SystemResult and a PlateSimResult carrying a NaN TbaseAvg, a
// contact source labelled 'die "A", left', a body, a placement and a warning. Pins the file head
// (BOM, '# format: cryostudio-export-1', the table line), each header row, row order and units,
// CSV quoting, empty non-finite fields, and the bom=false file.
//
// STATE (step 1C.2, stopped before brief step 5): covers cycle_state_points, cycle_summary,
// plate_summary (plate, solve_for and warning rows) and plate_sources. The sensible-phase helper,
// the channels and channel<id> rows of plate_summary and plate_channel_march (the 3-bin two-phase
// plus 5-bin supercritical case) are added with step 5 once decision 1 is ruled.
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

bool startsWithEnvelope(const std::string& csv, const std::string& table) {
  return csv.rfind(kBom + "# format: cryostudio-export-1\n# table: " + table + "\n", 0) == 0;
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
    check(rows[0] == "loop_index,loop_id,refrigerant,point_id,label,P_bar,T_C,h_kJ_per_kg,"
                     "s_kJ_per_kgK,rho_kg_per_m3,quality",
          "points: header equals the doc");
    check(rows[1] == "0,low,R23,1,suction,2,-13.149999999999977,400,2,9.5,",
          "points: row 1 in screen units, quality empty for single-phase: " + rows[1]);
    check(rows[2] == "0,low,R23,4,evap in,2,-23.149999999999977,200,1,40,0.25",
          "points: row 2 carries the quality: " + rows[2]);
    check(rows[3].rfind("1,\"high, stage \"\"2\"\"\",R290,1,suction,1,", 0) == 0,
          "points: the second loop has loop_index 1 and a quoted id: " + rows[3]);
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
    check(rows[0] == "scope,quantity,value,unit,note", "summary: header equals the doc");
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
    check(rows[0] == "scope,quantity,value,unit,note", "plate: header equals the doc");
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
    check(rows[0] == "kind,key,applied_power_W,cell_count,T_base_avg_C,T_junction_avg_C,"
                     "T_junction_peak_C,T_mean_C,T_mating_avg_C,R_contact_Kmm2_per_W,"
                     "interface_drop_K,landed_area_mm2,flux_W_per_cm2,depth_cells,note",
          "sources: header equals the doc");
    // estimate rows: the PosZ face load is skipped, as the panel skips it.
    check(rows[1] == "estimate,\"die \"\"A\"\", left\",,2,,31.850000000000023,,,,,,,,,",
          "sources: estimate row, label quoted: " + rows[1]);
    check(rows[2] == "estimate,source 3,,2,,31.850000000000023,,,,,,,,,",
          "sources: the unlabelled estimate keeps its source index: " + rows[2]);
    check(rows[3] == "contact,\"die \"\"A\"\", left\",100,,56.850000000000023,66.850000000000023,"
                     "71.850000000000023,,,20,,,,,on IHS",
          "sources: contact row with the quoted label: " + rows[3]);
    check(rows[4] == "contact,source 2,50,,,61.850000000000023,62.850000000000023,,,0,,,,,",
          "sources: unlabelled contact counts from 1, NaN base is empty: " + rows[4]);
    check(rows[5] == "body,die1,80,12,,,69.850000000000023,67.850000000000023,64.850000000000023,"
                     "15,1.5,,,,p0-geometry",
          "sources: body row: " + rows[5]);
    check(rows[6] == "body,die2,0,0,,,,,,,,,,,not placed", "sources: unplaced body: " + rows[6]);
    check(rows[7] == "placement,die1.top (region),80,12,,,,,,,,20,400,3,",
          "sources: placement row in mm2 and W/cm2: " + rows[7]);
    check(rows.size() == 8, "sources: header + 2 estimate + 2 contact + 2 body + 1 placement");

    // No provenance: no estimate rows. Adaptive results: none either, and no depth cells.
    const std::vector<std::string> noProv = body(cryostudio::plateSourcesCsv(plate, nullptr, stamp));
    check(noProv.size() == 6 && noProv[1].rfind("contact,", 0) == 0,
          "sources: no provenance, no estimate rows");

    const std::string noBom = cryostudio::plateSourcesCsv(plate, &prov, stamp, false);
    check(!noBom.empty() && noBom[0] == '#', "sources: bom=false starts with '#'");
  }

  if (failures != 0) {
    std::fprintf(stderr, "export_tables_test: %d failure(s)\n", failures);
    return 1;
  }
  std::puts("export_tables_test: ok");
  return 0;
}
