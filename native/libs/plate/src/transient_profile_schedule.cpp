// ============================================================================================
// transient_profile_schedule.cpp — deterministic transient profile ownership and time-grid build.
// ============================================================================================
#include "transient_profile_schedule.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace cryo::plate {

using cryo::WarningSeverity;

namespace {

cryo::SimWarning W(const char* code, WarningSeverity severity, std::string message) {
  return {code, severity, std::move(message)};
}

}  // namespace

namespace transient_detail {

/// Per-source binding: bound[i] is the profile driving input.plate.load.sources[i], or null.
ProfileBindings resolveProfileBindings(const TransientInput& input) {
  ProfileBindings bindings;
  bindings.bySource.assign(input.plate.load.sources.size(), nullptr);
  for (const SourceProfile& sourceProfile : input.profiles) {
    std::vector<std::size_t> matches;
    for (std::size_t i = 0; i < input.plate.load.sources.size(); ++i) {
      const auto& label = input.plate.load.sources[i].label;
      if (label.has_value() && *label == sourceProfile.label) matches.push_back(i);
    }
    if (matches.size() != 1) {
      bindings.warnings.push_back(
          W("TRANSIENT_PROFILE_UNMATCHED", WarningSeverity::Warning,
            "transient: profile label \"" + sourceProfile.label +
                "\" must match exactly one heat source — binding ignored (the "
                "source holds its static power)."));
      continue;
    }
    if (bindings.bySource[matches[0]] != nullptr) {
      bindings.warnings.push_back(
          W("TRANSIENT_PROFILE_UNMATCHED", WarningSeverity::Warning,
            "transient: heat source \"" + sourceProfile.label +
                "\" is bound to more than one profile — the first binding "
                "wins; this one is ignored."));
      continue;
    }
    bindings.bySource[matches[0]] = &sourceProfile.profile;
  }
  return bindings;
}

/// Validate one bound profile (fail-closed: a malformed profile refuses the whole transient).
bool profileValid(const PowerProfile& profile, std::string& why) {
  if (profile.breakpoints.empty()) {
    why = "a bound profile has no breakpoints";
    return false;
  }
  double previousTime = -std::numeric_limits<double>::infinity();
  for (const ProfileBreakpoint& breakpoint : profile.breakpoints) {
    if (!std::isfinite(breakpoint.tS) || breakpoint.tS < 0) {
      why = "a bound profile has a non-finite or negative breakpoint time";
      return false;
    }
    if (breakpoint.tS < previousTime) {
      why = "a bound profile's breakpoint times decrease";
      return false;
    }
    previousTime = breakpoint.tS;
    if (!std::isfinite(breakpoint.powerW) || breakpoint.powerW < 0) {
      why = "a bound profile has a non-finite or negative breakpoint power";
      return false;
    }
  }
  return true;
}

}  // namespace transient_detail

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
    const double t0 = static_cast<double>(k) * periodS;  // period start (never summed)
    const double t1 = t0 + duty * periodS;               // falling edge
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
// CSV → PWL compile (locale-independent: std::from_chars, '.' decimal point by construction)
// --------------------------------------------------------------------------------------------

namespace {

bool parseDouble(const std::string& tok, double& out) {
  const char* first = tok.data();
  const char* last = tok.data() + tok.size();
  const auto res = std::from_chars(first, last, out);
  return res.ec == std::errc() && res.ptr == last && std::isfinite(out);
}

}  // namespace

CsvProfileOutcome compileCsvProfile(const std::string& csvText, double durationS,
                                    double dtResampleS) {
  CsvProfileOutcome out;
  const auto refuse = [&](const std::string& msg) {
    out.warnings.push_back(W("TRANSIENT_CSV_MALFORMED", WarningSeverity::Critical, msg));
    out.error = msg;
    out.ok = false;
    return out;
  };
  if (!(durationS > 0) || !std::isfinite(durationS) || !(dtResampleS > 0) ||
      !std::isfinite(dtResampleS))
    return refuse("transient CSV: durationS and dtResampleS must be finite and > 0");

  // Parse rows "t,power" (comma / semicolon-free grammar: comma or whitespace delimiters).
  PowerProfile raw;
  bool clampedWarned = false;
  bool sawDataRow = false;
  std::size_t lineNo = 0;
  std::size_t pos = 0;
  bool headerCandidate = true;  // only the FIRST non-empty, non-comment line may be a header
  while (pos <= csvText.size()) {
    std::size_t eol = csvText.find('\n', pos);
    if (eol == std::string::npos) eol = csvText.size();
    std::string line = csvText.substr(pos, eol - pos);
    pos = eol + 1;
    lineNo++;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
      line.pop_back();
    std::size_t begin = 0;
    while (begin < line.size() && (line[begin] == ' ' || line[begin] == '\t')) begin++;
    line = line.substr(begin);
    if (line.empty() || line[0] == '#') {
      if (pos > csvText.size()) break;
      continue;
    }
    // Tokenize on commas/whitespace.
    std::vector<std::string> toks;
    std::string cur;
    for (char ch : line) {
      if (ch == ',' || ch == ' ' || ch == '\t') {
        if (!cur.empty()) toks.push_back(std::move(cur));
        cur.clear();
      } else {
        cur.push_back(ch);
      }
    }
    if (!cur.empty()) toks.push_back(std::move(cur));
    double t = 0, p = 0;
    const bool numeric = toks.size() >= 2 && parseDouble(toks[0], t) && parseDouble(toks[1], p);
    if (!numeric) {
      if (headerCandidate) {
        headerCandidate = false;  // one header row tolerated
        if (pos > csvText.size()) break;
        continue;
      }
      return refuse("transient CSV: line " + std::to_string(lineNo) +
                    " is not a numeric \"t,power\" row");
    }
    headerCandidate = false;
    if (t < 0) return refuse("transient CSV: line " + std::to_string(lineNo) + " has t < 0");
    if (!raw.breakpoints.empty() && t < raw.breakpoints.back().tS)
      return refuse("transient CSV: line " + std::to_string(lineNo) +
                    " decreases in time (rows must be non-decreasing in t)");
    if (p < 0) {
      p = 0;
      if (!clampedWarned) {
        out.warnings.push_back(W("TRANSIENT_CSV_CLAMPED", WarningSeverity::Warning,
                                 "transient CSV: negative power value(s) clamped to 0 W."));
        clampedWarned = true;
      }
    }
    raw.breakpoints.push_back({t, p});
    sawDataRow = true;
    if (pos > csvText.size()) break;
  }
  if (!sawDataRow) return refuse("transient CSV: no numeric data rows found");

  // Deterministic canonical resample onto t_k = k·dtResampleS (+ the exact durationS end).
  // Node times are PRODUCTS, never accumulated; values use the one left-continuous evaluator.
  // Same unguarded-cast class as buildTransientSchedule: durationS and dtResampleS are each
  // validated finite and > 0 above, but their RATIO is not. durationS = 1e300 with
  // dtResampleS = 1e-300 gives +inf, and narrowing that to int64_t is UB — which then feeds
  // `reserve`, so the failure is a throw from deep inside the compiler rather than a refusal.
  const double resampleCount = std::ceil(durationS / dtResampleS);
  if (!std::isfinite(resampleCount) || !(resampleCount >= 1.0) ||
      resampleCount > static_cast<double>(kTransientDefaultMaxSteps))
    return refuse("transient CSV: durationS / dtResampleS resamples to " +
                  std::to_string(resampleCount) + " rows (limit " +
                  std::to_string(kTransientDefaultMaxSteps) + ") — coarsen dtResampleS.");
  const int64_t K = static_cast<int64_t>(resampleCount);
  PowerProfile res;
  res.breakpoints.reserve(static_cast<std::size_t>(K) + 1);
  for (int64_t k = 0; k < K; ++k) {
    const double t = static_cast<double>(k) * dtResampleS;
    if (t >= durationS) break;
    res.breakpoints.push_back({t, evalProfileLeft(raw, t)});
  }
  res.breakpoints.push_back({durationS, evalProfileLeft(raw, durationS)});
  out.profile = std::move(res);
  out.ok = true;
  return out;
}

// --------------------------------------------------------------------------------------------
// Schedule (D-E9-5)
// --------------------------------------------------------------------------------------------

TransientSchedule buildTransientSchedule(const TransientInput& input, const TransientSpec& spec) {
  TransientSchedule s;
  const auto refuse = [&](const char* code, const std::string& msg) {
    s.warnings.push_back(W(code, WarningSeverity::Critical, msg));
    s.error = msg;
    s.ok = false;
    return s;
  };
  if (!(spec.durationS > 0) || !std::isfinite(spec.durationS))
    return refuse("TRANSIENT_BAD_SPEC", "transient: durationS must be finite and > 0");
  if (!(spec.step.dtMaxS > 0) || !std::isfinite(spec.step.dtMaxS))
    return refuse("TRANSIENT_BAD_SPEC", "transient: step.dtMaxS must be finite and > 0");
  const int refine = spec.step.refineAfterBreakpoint.value_or(0);
  if (refine < 0 || refine > 32)
    return refuse("TRANSIENT_BAD_SPEC",
                  "transient: step.refineAfterBreakpoint must be in [0, 32]");
  const int64_t maxSteps = spec.step.maxSteps.value_or(kTransientDefaultMaxSteps);
  if (maxSteps <= 0)
    return refuse("TRANSIENT_BAD_SPEC", "transient: step.maxSteps must be > 0");
  if (spec.maxStepCellProduct.has_value() && *spec.maxStepCellProduct <= 0)
    return refuse("TRANSIENT_BAD_SPEC", "transient: maxStepCellProduct must be > 0");
  // E9/β (D-E9β-3): the cycle-refresh cadence is part of the schedule contract.
  const bool poolDynamic = spec.pool.posture == PoolPosture::Dynamic;
  const int64_t macroK = spec.pool.macroStepK.value_or(kTransientDefaultMacroStepK);
  if (poolDynamic && macroK < 1)
    return refuse("TRANSIENT_BAD_SPEC", "transient: pool.macroStepK must be >= 1");
  // E9/γ (D-E9γ-1): the EXPERIMENTAL flag is a spec choice with hard validation — refuse,
  // never guess or silently fall back.
  if (spec.gamma.enabled) {
    if (!poolDynamic)
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: gamma (film-boiling regime switch + reduced-order loop "
                    "dynamics) requires pool.posture 'dynamic' — the gamma physics is "
                    "meaningless against a frozen pool (D-E9gamma-1).");
    const auto knobOk = [](double v) { return std::isfinite(v) && v >= 0; };
    if (!knobOk(spec.gamma.tauPulldownS) || !knobOk(spec.gamma.tauCondenserS) ||
        !knobOk(spec.gamma.evapWallJK) || !knobOk(spec.gamma.loopVaporVolM3))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: gamma knobs (tauPulldownS / tauCondenserS / evapWallJK / "
                    "loopVaporVolM3) must be finite and >= 0");
    if (!(spec.gamma.rewetFraction > 0) || !(spec.gamma.rewetFraction < 1))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: gamma.rewetFraction must lie strictly inside (0, 1)");
  }

  // Bound profiles only force nodes; binding warnings surface here (the schedule is the
  // validator both entry points share).
  const transient_detail::ProfileBindings b = transient_detail::resolveProfileBindings(input);
  for (const auto& w : b.warnings) s.warnings.push_back(w);
  std::vector<double> nodes;
  for (const PowerProfile* prof : b.bySource) {
    if (prof == nullptr) continue;
    std::string why;
    if (!transient_detail::profileValid(*prof, why))
      return refuse("TRANSIENT_BAD_PROFILE", "transient: " + why);
    for (const ProfileBreakpoint& bp : prof->breakpoints)
      if (bp.tS > 0 && bp.tS < spec.durationS) nodes.push_back(bp.tS);
  }
  nodes.push_back(spec.durationS);
  std::sort(nodes.begin(), nodes.end());
  nodes.erase(std::unique(nodes.begin(), nodes.end()), nodes.end());

  // Segments: [0, n0], [n0, n1], … each subdivided into ceil(len/dtMax) EQUAL substeps at
  // t = a + i·segDt (i < n; the segment end is written EXACTLY as b — no accumulation drift),
  // with optional geometric refinement (ldexp — exact powers of two) after each forced node.
  double a = 0.0;
  for (double bEnd : nodes) {
    const double len = bEnd - a;
    if (!(len > 0)) continue;  // exact-duplicate guard (unique() above should prevent this)
    // The substep count must be checked BEFORE the cast, not after: len/dtMaxS can exceed
    // INT64_MAX (narrowing that to int64_t is UB — x86-64 lowers it to cvttsd2si, yielding
    // INT64_MIN) or underflow to +0.0 (n == 0, fully defined IEEE-754). In BOTH cases the emit
    // loop below runs zero times, so this segment contributes no node at all; with the default
    // refineAfterBreakpoint = 0 the refinement loop is skipped too, and both maxSteps refusals
    // live INSIDE those loops. The old code therefore returned ok = true with totalSteps = 0 (or,
    // with interior breakpoints, a schedule that silently stops at the last breakpoint instead of
    // durationS) — contradicting transient.hpp's "Exceeding REFUSES … never a silent truncation",
    // and non-monotonic: just under 2^63 refused loudly while just over reported success.
    const double substeps = std::ceil(len / spec.step.dtMaxS);
    if (!std::isfinite(substeps) || !(substeps >= 1.0))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: durationS / step.dtMaxS is degenerate (the segment would emit no "
                    "step) — check both values.");
    if (substeps > static_cast<double>(maxSteps))
      return refuse("TRANSIENT_STEP_LIMIT",
                    "transient: the schedule exceeds step.maxSteps (" +
                        std::to_string(maxSteps) +
                        ") — raise maxSteps explicitly or coarsen dtMaxS.");
    const int64_t n = static_cast<int64_t>(substeps);
    const double segDt = len / static_cast<double>(n);
    for (int e = refine; e >= 1; --e) {
      const double t = a + std::ldexp(segDt, -e);
      s.timeS.push_back(t);
      s.forcedNode.push_back(0);
      if (static_cast<int64_t>(s.timeS.size()) > maxSteps)
        return refuse("TRANSIENT_STEP_LIMIT",
                      "transient: the schedule exceeds step.maxSteps (" +
                          std::to_string(maxSteps) +
                          ") — raise maxSteps explicitly or coarsen dtMaxS.");
    }
    for (int64_t i = 1; i <= n; ++i) {
      const double t = i < n ? a + static_cast<double>(i) * segDt : bEnd;
      s.timeS.push_back(t);
      s.forcedNode.push_back(i == n ? 1 : 0);
      if (static_cast<int64_t>(s.timeS.size()) > maxSteps)
        return refuse("TRANSIENT_STEP_LIMIT",
                      "transient: the schedule exceeds step.maxSteps (" +
                          std::to_string(maxSteps) +
                          ") — raise maxSteps explicitly or coarsen dtMaxS.");
    }
    a = bEnd;
  }

  // Belt-and-braces: an empty schedule must never be reported ok. The pre-cast guard above makes
  // this unreachable (durationS > 0 always yields one segment of positive length), but a silent
  // zero-step "success" is the exact failure mode this gate exists to prevent, so assert it here
  // rather than trusting the loop above to stay correct.
  if (s.timeS.empty())
    return refuse("TRANSIENT_BAD_SPEC", "transient: the schedule emitted no steps.");

  // Strict-ascent invariant (review F-2): every emitted node must strictly advance the clock
  // (t[0] > 0, t[i] > t[i-1]). Refinement inserts t = a + ldexp(segDt, -e); when
  // ldexp(segDt, -e) < ulp(a)/2 the sum rounds back to EXACTLY a (reachable at fully default
  // caps: two nearby breakpoints late in a long horizon, e.g. CSV rows at t = 1000 and
  // t = 1000.0001 with refineAfterBreakpoint near 32) — a byte-duplicate node whose step would
  // march with dt = 0 and SILENTLY degrade to a steady solve mid-transient (assemble's mass
  // guard skips the term unless dtStep > 0). Refuse loudly instead of marching wrong physics;
  // this loop also future-proofs every other node-generation edge.
  double prevT = 0.0;
  for (double t : s.timeS) {
    if (!(t > prevT))
      return refuse("TRANSIENT_BAD_SPEC",
                    "transient: schedule refinement collapses below time resolution near t = " +
                        std::to_string(prevT) +
                        " s (a node repeats the previous step time exactly, so the step would "
                        "march with dt = 0) — lower step.refineAfterBreakpoint or coarsen "
                        "dtMaxS.");
    prevT = t;
  }

  s.totalSteps = static_cast<int64_t>(s.timeS.size());
  // E9/β (D-E9β-3): cycle-refresh boundaries — every K-th schedule step ∪ forced nodes ∪
  // the final step. Pool state and Robin updates still run every step; the terminal flag is
  // retained for schedule/keyframe semantics but does not trigger a useless hook call.
  if (poolDynamic) {
    s.macroBoundary.assign(s.timeS.size(), 0);
    for (std::size_t i = 0; i < s.timeS.size(); ++i) {
      const int64_t stepIndex = static_cast<int64_t>(i) + 1;  // 1-based schedule step
      if (stepIndex % macroK == 0 || s.forcedNode[i] == 1 ||
          stepIndex == s.totalSteps)
        s.macroBoundary[i] = 1;
    }
  }
  s.ok = true;
  return s;
}

// --------------------------------------------------------------------------------------------
// E9/γ boiling curve (D-E9γ-2) — pure, deterministic. g = 9.81 (the house constant, the
// zuberCHF spelling). Citations (research-grade, EXPERIMENTAL-badged end to end):
//   - Zuber 1959: flat-plate CHF (the existing β anchor, re-derived per window).
//   - Berenson, J. Heat Transfer 83:351 (1961): minimum film-boiling flux q_min and the
//     minimum-film-boiling (Leidenfrost) superheat ΔT_MFB; the film branch is the
//     Bromley/Berenson h ∝ ΔT^(−1/4) scaling ANCHORED at the MFB point (a documented simpler
//     bound: C⁰ at the junction, no vapor-film length scale needed).
//   - Incropera & DeWitt, Fundamentals of Heat and Mass Transfer §10.4: the classical
//     boiling-curve construction (nucleate → CHF → transition → MFB → film).
//   - Witte & Lienhard, Int. J. Heat Mass Transfer 25:771 (1982): transition-boiling
//     hysteresis — the rationale for the re-wet deadband below the CHF-point superheat.
// --------------------------------------------------------------------------------------------

}  // namespace cryo::plate
