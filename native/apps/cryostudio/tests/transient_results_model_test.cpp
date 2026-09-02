// ============================================================================================
// tests/transient_results_model_test.cpp — ctest for the transient results presentation model
// (energy formatter + row assembly / conditional rows / tones).
// ============================================================================================
#include "ui/transient/transient_results_model.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>

namespace {
int failures = 0;
void check(bool cond, const std::string& msg) {
  if (!cond) {
    std::cerr << "FAIL: " << msg << '\n';
    ++failures;
  }
}
using cryostudio::ui::TransientResultRow;
const TransientResultRow* find(const std::vector<TransientResultRow>& rows, const std::string& l) {
  for (const TransientResultRow& r : rows)
    if (r.label == l) return &r;
  return nullptr;
}
bool endsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
}  // namespace

int main() {
  using namespace cryostudio::ui;

  // ---- energy formatter -------------------------------------------------------------------
  check(endsWith(formatTransientEnergy(500.0), " J"), "energy: J unit under 1 kJ");
  check(endsWith(formatTransientEnergy(5000.0), " kJ"), "energy: kJ unit");
  check(endsWith(formatTransientEnergy(5.0e6), " MJ"), "energy: MJ unit");
  check(formatTransientEnergy(std::numeric_limits<double>::quiet_NaN()) == "—",
        "energy: non-finite → em dash");

  // ---- baseline summary (no junction limit, no CHF, not cancelled) ------------------------
  {
    TransientResultsSummary s;
    s.peakTjK = 360.0;
    s.peakSourceLabel = "CPU die";
    s.peakTimeS = 12.0;
    s.energyInJ = 1200.0;
    s.energyOutJ = 900.0;
    s.energyStoredJ = 300.0;
    s.steps = 240;
    s.dtMinS = 0.05;
    s.dtMaxS = 1.0;
    s.keyframesKept = 30;

    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* peak = find(rows, "Peak T_j");
    check(peak != nullptr && peak->tone == TransientTone::Hot, "rows: peak T_j hot");
    const TransientResultRow* src = find(rows, "Peak source");
    check(src != nullptr && src->value == "CPU die", "rows: peak source label");
    check(find(rows, "Time of peak") != nullptr, "rows: time of peak");
    check(find(rows, "Energy in") && find(rows, "Energy out") && find(rows, "Energy stored"),
          "rows: energy ledger present");
    check(find(rows, "Steps") && find(rows, "dt range") && find(rows, "Keyframes kept"),
          "rows: march metadata present");
    // Conditional rows absent.
    check(find(rows, "Time to limit") == nullptr, "rows: no limit row without a junction limit");
    check(find(rows, "Time to CHF") == nullptr, "rows: no CHF row without CHF");
    check(find(rows, "Status") == nullptr, "rows: no status row when not cancelled");
  }

  // ---- empty peak source falls back to T_max ----------------------------------------------
  {
    TransientResultsSummary s;
    s.peakSourceLabel = "";
    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* src = find(rows, "Peak source");
    check(src != nullptr && src->value.find("T_max") != std::string::npos,
          "rows: empty source → T_max fallback");
  }

  // ---- cancellation before the t=0 seed ---------------------------------------------------
  {
    TransientResultsSummary s;
    s.cancelled = true;
    s.cancelledDuringSetup = true;
    s.runStampText = "2026-09-02 10:00:00";
    s.specEchoText = "dur 60.0 s · frozen t=0 boundary (unlimited)";
    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* status = find(rows, "Status");
    check(status != nullptr && status->value == "Cancelled during setup" &&
              status->tone == TransientTone::Warning,
          "rows: setup cancellation is a status, not a failed or zero-valued march");
    check(find(rows, "Run at") != nullptr && find(rows, "Spec") != nullptr,
          "rows: setup cancellation retains submit identity");
    check(find(rows, "Peak T_j") == nullptr && find(rows, "Energy in") == nullptr &&
              find(rows, "Steps") == nullptr,
          "rows: setup cancellation does not invent march measurements");
  }

  // ---- junction limit reached -------------------------------------------------------------
  {
    TransientResultsSummary s;
    s.hasJunctionLimit = true;
    s.junctionLimitK = 358.15;
    s.timeToLimitS = 8.0;
    s.timeAboveLimitS = 4.0;
    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* ttl = find(rows, "Time to limit");
    check(ttl != nullptr && ttl->tone == TransientTone::Critical, "rows: time-to-limit critical");
    const TransientResultRow* above = find(rows, "Time above limit");
    check(above != nullptr && above->tone == TransientTone::Warning, "rows: time-above warning");
    check(find(rows, "Junction limit") != nullptr, "rows: junction limit shown");
    // [QW-9] the cp-300K caveat is a VISIBLE caption on both limit rows (promoted, not moved:
    // the fuller tooltip stays), and captions do not leak onto unrelated rows.
    check(ttl != nullptr && ttl->caption.has_value() &&
              ttl->caption->find("300 K") != std::string::npos &&
              ttl->caption->find("LATE") != std::string::npos,
          "rows: time-to-limit carries the visible cp-300K caption");
    check(ttl != nullptr && ttl->tooltip.has_value(),
          "rows: the promotion keeps the fuller tooltip");
    check(above != nullptr && above->caption.has_value() &&
              above->caption->find("300 K") != std::string::npos,
          "rows: time-above-limit carries the visible cp-300K caption");
    const TransientResultRow* peak = find(rows, "Peak T_j");
    check(peak != nullptr && !peak->caption.has_value(),
          "rows: captions do not leak onto unrelated rows");
  }

  // ---- E9/β pool rows (present-IFF hasPool) -------------------------------------------------
  {
    TransientResultsSummary s;
    const std::vector<TransientResultRow> none = presentTransientResults(s);
    check(find(none, "Pool pressure") == nullptr && find(none, "Boil-off") == nullptr,
          "rows: no pool rows without a dynamic pool");
    s.hasPool = true;
    s.poolPressure0Pa = 350000.0;
    s.poolPressureEndPa = 512300.0;
    s.poolPeakPressurePa = 530100.0;
    s.poolTsat0K = 247.0;
    s.poolTsatEndK = 254.2;
    s.poolLevel0 = 0.5;
    s.poolLevelEnd = 0.43;
    s.poolBoilOffKg = 0.0123;
    s.loopCapacityW = 329.0;
    s.capacityExceededEnterS = 15.0;
    s.capacityExceededDurationS = 30.0;
    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* pp = find(rows, "Pool pressure");
    check(pp != nullptr && pp->tone == TransientTone::Warning,
          "rows: pool pressure row present, warning tone on a real climb");
    check(find(rows, "Pool T_sat") != nullptr, "rows: pool T_sat row present");
    const TransientResultRow* bo = find(rows, "Boil-off");
    check(bo != nullptr && bo->tone == TransientTone::Warning &&
              bo->value.rfind("12.3", 0) == 0 && bo->value.find(" g") != std::string::npos,
          "rows: boil-off row present + formatted in grams");
    check(find(rows, "Liquid level") != nullptr, "rows: level row present");
    check(find(rows, "Loop capacity") != nullptr, "rows: capacity row present");
    const TransientResultRow* ce = find(rows, "Capacity exceeded");
    check(ce != nullptr && ce->tone == TransientTone::Warning,
          "rows: capacity-exceeded window row present, warning tone");
    // No capacity known (sealed vessel): the capacity rows self-hide, pool rows stay.
    s.loopCapacityW.reset();
    s.capacityExceededDurationS.reset();
    const std::vector<TransientResultRow> sealed = presentTransientResults(s);
    check(find(sealed, "Loop capacity") == nullptr && find(sealed, "Capacity exceeded") == nullptr,
          "rows: no capacity rows on a sealed-vessel march");
    check(find(sealed, "Pool pressure") != nullptr, "rows: pool rows survive without a cycle");
    // F-1: the pool energy-defect row — absent without the books (pre-F-1 result), present
    // with them; Warning tone past the 25% threshold; Boil-off tooltip says MASS BOOKKEEPING.
    check(find(sealed, "Pool energy defect") == nullptr,
          "rows: defect row self-hides without the books");
    const TransientResultRow* boTip = find(sealed, "Boil-off");
    check(boTip != nullptr && boTip->tooltip.has_value() &&
              boTip->tooltip->find("MASS BOOKKEEPING") != std::string::npos &&
              boTip->tooltip->find("Pool energy defect") != std::string::npos,
          "rows: boil-off tooltip scopes exact closure to mass bookkeeping (F-1)");
    s.poolEnergyDefectJ = -100.0;
    s.poolAbsNetJ = 1000.0;  // 10% — under the badge threshold
    const std::vector<TransientResultRow> mild = presentTransientResults(s);
    const TransientResultRow* pd = find(mild, "Pool energy defect");
    check(pd != nullptr && pd->tone == TransientTone::Default &&
              pd->value.find("10") != std::string::npos &&
              pd->value.find('%') != std::string::npos,
          "rows: defect row present with fraction, default tone under 25%");
    s.poolEnergyDefectJ = -9000.0;  // 90% of ∫|Q_net| — the flagship-rig class
    const std::vector<TransientResultRow> open = presentTransientResults(s);
    const TransientResultRow* pd2 = find(open, "Pool energy defect");
    check(pd2 != nullptr && pd2->tone == TransientTone::Warning,
          "rows: defect row warning tone past the 25% threshold");
    s.poolEnergyDefectJ.reset();
    s.poolAbsNetJ = 0.0;
  }

  // ---- E9/γ EXPERIMENTAL rows (present-IFF hasGamma; every tooltip badged) ------------------
  {
    TransientResultsSummary s;
    const std::vector<TransientResultRow> none = presentTransientResults(s);
    check(find(none, "\xCE\xB3 regime switch") == nullptr &&
              find(none, "Film-boiling onset") == nullptr,
          "gamma rows: absent without the gamma flag");
    s.hasGamma = true;
    s.gammaFilmOnsetS = 17.9;
    s.gammaRewetS = 52.0;
    s.gammaPeakFilmAreaFrac = 0.484;
    s.gammaDefectJ = -12.0;
    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* badge = find(rows, "\xCE\xB3 regime switch");
    check(badge != nullptr && badge->value == "EXPERIMENTAL" &&
              badge->tone == TransientTone::Warning,
          "gamma rows: EXPERIMENTAL badge row present, warning tone");
    const TransientResultRow* onset = find(rows, "Film-boiling onset");
    check(onset != nullptr && onset->tone == TransientTone::Critical &&
              onset->tooltip.has_value() &&
              onset->tooltip->find("EXPERIMENTAL") != std::string::npos,
          "gamma rows: onset row critical + badged tooltip");
    const TransientResultRow* area = find(rows, "Peak film area");
    check(area != nullptr && area->value.find("48.4") != std::string::npos &&
              area->value.find('%') != std::string::npos,
          "gamma rows: peak film area formatted as a percentage");
    const TransientResultRow* rewet = find(rows, "Re-wet");
    check(rewet != nullptr && rewet->tone == TransientTone::Ok, "gamma rows: re-wet Ok");
    check(rewet != nullptr && rewet->tooltip.has_value() &&
              rewet->tooltip->find("LAST film episode") != std::string::npos,
          "gamma rows: re-wet tooltip states the LAST-episode semantics (F-2)");
    check(find(rows, "\xCE\xB3 ledger defect") != nullptr, "gamma rows: ledger defect row");
    // F-1: the gamma defect row carries the fraction + warning tone past 25%, and the pool
    // defect row self-hides on gamma marches (no duplicate).
    s.hasPool = true;
    s.poolEnergyDefectJ = -900.0;
    s.poolAbsNetJ = 1000.0;
    s.gammaDefectJ = -900.0;
    const std::vector<TransientResultRow> openBooks = presentTransientResults(s);
    check(find(openBooks, "Pool energy defect") == nullptr,
          "gamma rows: pool defect row self-hides under gamma (the gamma row carries it)");
    const TransientResultRow* gd = find(openBooks, "\xCE\xB3 ledger defect");
    check(gd != nullptr && gd->tone == TransientTone::Warning &&
              gd->value.find("90") != std::string::npos &&
              gd->value.find('%') != std::string::npos,
          "gamma rows: gamma defect row fraction + warning tone past 25% (F-1)");
    s.hasPool = false;
    s.poolEnergyDefectJ.reset();
    s.poolAbsNetJ = 0.0;
    s.gammaDefectJ = -12.0;
    // Sticky film: no re-wet before the horizon ⇒ warning, honest copy.
    s.gammaRewetS.reset();
    const std::vector<TransientResultRow> sticky = presentTransientResults(s);
    const TransientResultRow* rw = find(sticky, "Re-wet");
    check(rw != nullptr && rw->value == "not reached" && rw->tone == TransientTone::Warning,
          "gamma rows: sticky film → not reached, warning");
    // γ on but never crossed: the onset row says never, Ok.
    s.gammaFilmOnsetS.reset();
    const std::vector<TransientResultRow> quiet = presentTransientResults(s);
    const TransientResultRow* never = find(quiet, "Film-boiling onset");
    check(never != nullptr && never->value == "never" && never->tone == TransientTone::Ok,
          "gamma rows: no crossing → never/Ok");
    check(find(quiet, "Peak film area") == nullptr && find(quiet, "Re-wet") == nullptr,
          "gamma rows: area/re-wet rows self-hide without an onset");
  }

  // ---- junction limit not reached ---------------------------------------------------------
  {
    TransientResultsSummary s;
    s.hasJunctionLimit = true;
    s.junctionLimitK = 358.15;  // timeToLimitS absent
    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* ttl = find(rows, "Time to limit");
    check(ttl != nullptr && ttl->value == "not reached" && ttl->tone == TransientTone::Ok,
          "rows: limit not reached → Ok");
    check(ttl != nullptr && ttl->caption.has_value() &&
              ttl->caption->find("300 K") != std::string::npos,
          "rows: [QW-9] not-reached branch also carries the visible cp-300K caption");
  }

  // ---- [QW-4] run identity rows + previous-march line --------------------------------------
  {
    TransientResultsSummary s;
    const std::vector<TransientResultRow> bare = presentTransientResults(s);
    check(find(bare, "Run at") == nullptr && find(bare, "Spec") == nullptr,
          "qw4: identity rows hidden when the shell stamped nothing");
    s.runStampText = "2026-07-23 14:02:11";
    s.specEchoText =
        "dur 60.0 s  \xC2\xB7  dt \xE2\x89\xA4 1.000 s  \xC2\xB7  frozen t=0 boundary (unlimited)";
    const std::vector<TransientResultRow> stamped = presentTransientResults(s);
    const TransientResultRow* at = find(stamped, "Run at");
    check(at != nullptr && at->value == "2026-07-23 14:02:11", "qw4: Run-at row echoes the stamp");
    const TransientResultRow* spec = find(stamped, "Spec");
    check(spec != nullptr && spec->value.find("frozen t=0 boundary (unlimited)") != std::string::npos,
          "qw4: Spec row echoes the submitted spec");

    // previousMarchLine: peak + time always; limit clause tracks the limit fields; the stamp
    // rides; cancelled marks the partial.
    TransientResultsSummary prev;
    prev.peakTjK = 365.0;
    prev.peakTimeS = 41.0;
    const std::string plain = previousMarchLine(prev);
    check(plain.find("peak") != std::string::npos && plain.find('@') != std::string::npos,
          "qw4: previous line carries peak @ time");
    check(plain.find("limit") == std::string::npos,
          "qw4: no limit clause without a junction limit");
    prev.hasJunctionLimit = true;
    prev.timeToLimitS = 12.5;
    prev.runStampText = "2026-07-23 13:59:01";
    const std::string limited = previousMarchLine(prev);
    check(limited.find("limit at") != std::string::npos,
          "qw4: limit-at clause when the limit was reached");
    check(limited.find("13:59:01") != std::string::npos, "qw4: the run stamp rides the line");
    prev.timeToLimitS.reset();
    check(previousMarchLine(prev).find("limit not reached") != std::string::npos,
          "qw4: not-reached clause when the limit held");
    prev.cancelled = true;
    check(previousMarchLine(prev).find("cancelled") != std::string::npos,
          "qw4: a cancelled partial is marked");
  }

  // ---- CHF + cancelled --------------------------------------------------------------------
  {
    TransientResultsSummary s;
    s.timeToCHFS = 15.0;
    s.cancelled = true;
    const std::vector<TransientResultRow> rows = presentTransientResults(s);
    const TransientResultRow* chf = find(rows, "Time to CHF");
    check(chf != nullptr && chf->tone == TransientTone::Critical, "rows: CHF row critical");
    const TransientResultRow* status = find(rows, "Status");
    check(status != nullptr && status->tone == TransientTone::Warning, "rows: cancelled status");
    check(rows.front().label == "Status", "rows: status banner first");
  }

  // ---- [QW-5] march-series CSV builder ------------------------------------------------------
  {
    const std::vector<double> t = {0.0, 0.5, 1.0};
    const std::vector<double> tmax = {300.0, 310.25, 320.5};
    const std::vector<double> shortCol = {1.0};  // shorter than the axis → blank cells
    const std::vector<TransientCsvColumn> cols = {{"T_max_K", &tmax},
                                                  {"pool, kPa \"raw\"", &shortCol}};
    const std::string csv = transientMarchCsv(t, cols);
    check(csv.rfind("t_s,T_max_K,\"pool, kPa \"\"raw\"\"\"\n", 0) == 0,
          "csv: header row with RFC-4180 quoting for comma/quote headers");
    check(csv.find("\n0.5,310.25,\n") != std::string::npos,
          "csv: data row carries the value and blanks the short column");
    check(csv.find("\n1,320.5,\n") != std::string::npos, "csv: %.17g trims cleanly");
    // Row count: header + one row per step, trailing newline.
    std::size_t lines = 0;
    for (char c : csv)
      if (c == '\n') ++lines;
    check(lines == 4, "csv: header + 3 steps");
    check(transientMarchCsv({}, cols) == "t_s,T_max_K,\"pool, kPa \"\"raw\"\"\"\n",
          "csv: empty axis emits the header only");
  }

  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  std::cout << "transient_results_model_test: ok\n";
  return 0;
}
