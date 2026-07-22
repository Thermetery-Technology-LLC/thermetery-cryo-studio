// ============================================================================================
// transient.cpp — E9/α native-only transient orchestrator (see cryo/plate/transient.hpp).
//
// COMMIT 1 (lane-e9b): the profile primitive (evalProfileLeft + presets) is real; the march /
// schedule / CSV / re-march are honest not-implemented stubs so Lanes C/D can build against the
// public header immediately. The march lands next on this branch.
// ============================================================================================
#include "cryo/plate/transient.hpp"

#include <cmath>
#include <limits>

namespace cryo::plate {

namespace {

double qnan() { return std::numeric_limits<double>::quiet_NaN(); }

}  // namespace

// --------------------------------------------------------------------------------------------
// PWL primitive
// --------------------------------------------------------------------------------------------

double evalProfileLeft(const PowerProfile& p, double tS) {
  const auto& bp = p.breakpoints;
  if (bp.empty()) return 0.0;
  // Largest i with bp[i].tS < t. None ⇒ hold the first value (also covers t == bp[0].tS: the
  // left limit at the profile start is its initial value).
  std::size_t i = bp.size();
  while (i > 0 && !(bp[i - 1].tS < tS)) --i;
  if (i == 0) return bp.front().powerW;
  if (i == bp.size()) return bp.back().powerW;  // beyond the last breakpoint: hold.
  const ProfileBreakpoint& a = bp[i - 1];
  const ProfileBreakpoint& b = bp[i];
  // a.tS < t <= b.tS and (b.tS − a.tS) > 0 by construction. At t == b.tS this yields w = 1 ⇒
  // the FIRST breakpoint at that abscissa — exactly the left limit across a duplicated-t jump.
  const double w = (tS - a.tS) / (b.tS - a.tS);
  return a.powerW + w * (b.powerW - a.powerW);
}

// --------------------------------------------------------------------------------------------
// Presets (compile down to plain PWL)
// --------------------------------------------------------------------------------------------

PowerProfile constantProfile(double powerW) { return PowerProfile{{{0.0, powerW}}}; }

PowerProfile stepProfile(double beforeW, double afterW, double tStepS) {
  return PowerProfile{{{0.0, beforeW}, {tStepS, beforeW}, {tStepS, afterW}}};
}

PowerProfile pl1Pl2Profile(double pl2W, double pl1W, double tauS) {
  // The turbo burst holds PL2 for the τ budget window, then steps down to the sustained PL1.
  return PowerProfile{{{0.0, pl2W}, {tauS, pl2W}, {tauS, pl1W}}};
}

PowerProfile pulseTrainProfile(double lowW, double highW, double periodS, double dutyFraction,
                               double durationS) {
  PowerProfile out;
  if (!(periodS > 0) || !std::isfinite(periodS) || !(durationS > 0) || !std::isfinite(durationS))
    return out;
  const double duty = dutyFraction < 0 ? 0.0 : (dutyFraction > 1 ? 1.0 : dutyFraction);
  // Breakpoint-count guard: an over-long train truncates here; the schedule caps refuse
  // downstream (4 breakpoints per period).
  constexpr int64_t kMaxPeriods = 65536;
  for (int64_t k = 0; k < kMaxPeriods; ++k) {
    const double t0 = static_cast<double>(k) * periodS;          // period start (never summed)
    const double t1 = t0 + duty * periodS;                       // falling edge
    if (t0 > durationS) break;
    if (k == 0) {
      out.breakpoints.push_back({0.0, highW});
    } else {
      out.breakpoints.push_back({t0, lowW});   // left value at the rising edge
      out.breakpoints.push_back({t0, highW});  // jump up
    }
    if (t1 >= durationS) break;
    out.breakpoints.push_back({t1, highW});  // left value at the falling edge
    out.breakpoints.push_back({t1, lowW});   // jump down
  }
  return out;
}

// --------------------------------------------------------------------------------------------
// Stubs (land next on this branch) — honest not-implemented results, never silent successes.
// --------------------------------------------------------------------------------------------

CsvProfileOutcome compileCsvProfile(const std::string& /*csvText*/, double /*durationS*/,
                                    double /*dtResampleS*/) {
  CsvProfileOutcome out;
  out.ok = false;
  out.error = "E9 transient CSV compile not implemented yet (lane-e9b commit 1 stub)";
  return out;
}

TransientSchedule buildTransientSchedule(const TransientInput& /*input*/,
                                         const TransientSpec& /*spec*/) {
  TransientSchedule s;
  s.ok = false;
  s.error = "E9 transient schedule not implemented yet (lane-e9b commit 1 stub)";
  return s;
}

TransientResult runTransient(const TransientInput& /*input*/, const TransientSpec& /*spec*/,
                             const TransientStepCallback& /*perStep*/,
                             const std::optional<cryo::SatTable>& /*table*/,
                             cryo::conduction::ConductionBackend* /*backend*/,
                             int /*threadCount*/) {
  TransientResult r;
  r.ok = false;
  r.peakTjK = qnan();
  r.error = "E9 transient march not implemented yet (lane-e9b commit 1 stub)";
  r.lastStep.ok = false;
  r.lastStep.Tmax = qnan();
  r.lastStep.TbaseAvg = qnan();
  r.lastStep.Rjc = qnan();
  r.lastStep.residual = qnan();
  r.lastStep.error = *r.error;
  return r;
}

std::vector<double> remarchFieldAtStep(const TransientInput& /*input*/,
                                       const TransientSpec& /*spec*/,
                                       const TransientResult& /*result*/, int64_t /*k*/,
                                       cryo::conduction::ConductionBackend* /*backend*/,
                                       int /*threadCount*/) {
  return {};  // not implemented yet (lane-e9b commit 1 stub)
}

}  // namespace cryo::plate
