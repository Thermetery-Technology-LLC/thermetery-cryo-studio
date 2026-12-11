// ============================================================================================
// ui/transient/transient_view_model.cpp — pure transitions for the native-only transient UI.
// See transient_view_model.hpp for the contract. ImGui-free; ctest-pinned by
// tests/transient_view_model_test.cpp.
// ============================================================================================
#include "ui/transient/transient_view_model.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

#include "cryo/app/units.hpp"  // [QW-4] spec-echo formatting (fmt/fmtT — presentation boundary)
#include "cryo/app/app_state.hpp"  // E18 2A.7: transientSubmitInput
#include "cryo/plate/simulate.hpp"  // hostMemoryStageARefusal (E19 no-cap)

namespace cryostudio::ui {

namespace {
bool isFin(double v) { return std::isfinite(v); }
}  // namespace

// --------------------------------------------------------------------------------------------
// PWL profile
// --------------------------------------------------------------------------------------------
TransientProfile normalizeProfile(TransientProfile profile) {
  TransientProfile out;
  out.reserve(profile.size());
  for (const TransientBreakpoint& bp : profile) {
    if (!isFin(bp.t) || !isFin(bp.powerW)) continue;  // defensive — the field never commits these
    out.push_back({bp.t, std::max(0.0, bp.powerW)});
  }
  // Stable: equal-t entries keep the user's row order (a duplicate t is a legitimate jump).
  std::stable_sort(out.begin(), out.end(),
                   [](const TransientBreakpoint& a, const TransientBreakpoint& b) {
                     return a.t < b.t;
                   });
  return out;
}

bool profileSortedNonNegative(const TransientProfile& profile) {
  for (std::size_t i = 0; i < profile.size(); ++i) {
    if (!isFin(profile[i].t) || !isFin(profile[i].powerW)) return false;
    if (profile[i].powerW < 0.0) return false;
    if (i > 0 && profile[i].t < profile[i - 1].t) return false;
  }
  return true;
}

TransientProfile addProfileBreakpoint(TransientProfile profile, double t, double powerW) {
  profile.push_back({t, powerW});
  return normalizeProfile(std::move(profile));
}

TransientProfile removeProfileBreakpoint(TransientProfile profile, std::size_t index) {
  if (index >= profile.size()) return profile;
  profile.erase(profile.begin() + static_cast<std::ptrdiff_t>(index));
  return normalizeProfile(std::move(profile));
}

TransientProfile setBreakpointTime(TransientProfile profile, std::size_t index, double t) {
  if (index >= profile.size()) return profile;
  profile[index].t = t;
  return normalizeProfile(std::move(profile));
}

TransientProfile setBreakpointPower(TransientProfile profile, std::size_t index, double powerW) {
  if (index >= profile.size()) return profile;
  profile[index].powerW = powerW;
  return normalizeProfile(std::move(profile));
}

// --------------------------------------------------------------------------------------------
// Presets
// --------------------------------------------------------------------------------------------
const char* transientPresetLabel(TransientPresetKind kind) {
  switch (kind) {
    case TransientPresetKind::Constant: return "Constant";
    case TransientPresetKind::Step: return "Step";
    case TransientPresetKind::Pl1Pl2: return "PL1 / PL2 (boost)";
    case TransientPresetKind::PulseTrain: return "Pulse train";
    case TransientPresetKind::SinglePulse: return "Single pulse";  // [QW-2]
  }
  return "Constant";
}

TransientPresetFieldMask transientPresetFieldMask(TransientPresetKind kind) {
  TransientPresetFieldMask m;
  switch (kind) {
    case TransientPresetKind::Constant:
      m.constantW = true;
      break;
    case TransientPresetKind::Step:
      m.step0W = m.step1W = m.stepTimeS = true;
      break;
    case TransientPresetKind::Pl1Pl2:
      m.pl2W = m.pl1W = m.tauS = true;
      break;
    case TransientPresetKind::PulseTrain:
      m.pulseHighW = m.pulseLowW = m.pulsePeriodS = m.pulseDuty = true;
      break;
    case TransientPresetKind::SinglePulse:
      m.singleW = m.singleWidthS = true;  // [QW-2]
      break;
  }
  return m;
}

TransientPresetValidation validatePresetParams(TransientPresetKind kind,
                                                const TransientPresetParams& p, double durationS) {
  TransientPresetValidation v;
  const auto negPower = [&](double w, const char* name) {
    if (!isFin(w) || w < 0.0) v.problems.push_back(std::string(name) + " must be >= 0 W");
  };
  switch (kind) {
    case TransientPresetKind::Constant:
      negPower(p.constantW, "Power");
      break;
    case TransientPresetKind::Step:
      negPower(p.step0W, "Power before step");
      negPower(p.step1W, "Power after step");
      if (!isFin(p.stepTimeS) || p.stepTimeS <= 0.0 || p.stepTimeS >= durationS)
        v.problems.push_back("Step time must be within (0, duration)");
      break;
    case TransientPresetKind::Pl1Pl2:
      negPower(p.pl2W, "PL2");
      negPower(p.pl1W, "PL1");
      if (!isFin(p.tauS) || p.tauS <= 0.0 || p.tauS >= durationS)
        v.problems.push_back("Tau must be within (0, duration)");
      break;
    case TransientPresetKind::PulseTrain:
      negPower(p.pulseHighW, "Pulse high");
      negPower(p.pulseLowW, "Pulse low");
      if (!isFin(p.pulsePeriodS) || p.pulsePeriodS <= 0.0)
        v.problems.push_back("Period must be > 0 s");
      if (!isFin(p.pulseDuty) || p.pulseDuty < 0.0 || p.pulseDuty > 1.0)
        v.problems.push_back("Duty must be within [0, 1]");
      break;
    case TransientPresetKind::SinglePulse:  // [QW-2]
      negPower(p.singleW, "Pulse power");
      if (!isFin(p.singleWidthS) || p.singleWidthS <= 0.0 || p.singleWidthS >= durationS)
        v.problems.push_back("Pulse width must be within (0, duration)");
      break;
  }
  v.ok = v.problems.empty();
  return v;
}

TransientPresetParams normalizePresetParams(TransientPresetKind kind,
                                            const TransientPresetParams& in, double durationS) {
  TransientPresetParams p = in;
  const double dur = (isFin(durationS) && durationS > 0.0) ? durationS : 1.0;
  const auto clampPower = [](double w) { return (isFin(w) && w > 0.0) ? w : 0.0; };
  // Clamp a time strictly inside (0, dur) — a tenth of the duration is the fallback interior node.
  const auto clampInterior = [&](double t) {
    if (!isFin(t)) return dur * 0.1;
    return std::min(std::max(t, dur * 1e-3), dur * (1.0 - 1e-3));
  };
  switch (kind) {
    case TransientPresetKind::Constant:
      p.constantW = clampPower(p.constantW);
      break;
    case TransientPresetKind::Step:
      p.step0W = clampPower(p.step0W);
      p.step1W = clampPower(p.step1W);
      p.stepTimeS = clampInterior(p.stepTimeS);
      break;
    case TransientPresetKind::Pl1Pl2:
      p.pl2W = clampPower(p.pl2W);
      p.pl1W = clampPower(p.pl1W);
      p.tauS = clampInterior(p.tauS);
      break;
    case TransientPresetKind::PulseTrain:
      p.pulseHighW = clampPower(p.pulseHighW);
      p.pulseLowW = clampPower(p.pulseLowW);
      p.pulsePeriodS = (isFin(p.pulsePeriodS) && p.pulsePeriodS > 0.0) ? p.pulsePeriodS : dur * 0.1;
      p.pulseDuty = std::min(std::max(isFin(p.pulseDuty) ? p.pulseDuty : 0.5, 0.0), 1.0);
      break;
    case TransientPresetKind::SinglePulse:  // [QW-2]
      p.singleW = clampPower(p.singleW);
      p.singleWidthS = clampInterior(p.singleWidthS);
      break;
  }
  return p;
}

TransientProfile compilePresetProfileFallback(TransientPresetKind kind,
                                              const TransientPresetParams& p, double durationS) {
  const double dur = (isFin(durationS) && durationS > 0.0) ? durationS : 1.0;
  TransientProfile out;
  switch (kind) {
    case TransientPresetKind::Constant:
      out = {{0.0, p.constantW}, {dur, p.constantW}};
      break;
    case TransientPresetKind::Step: {
      const double ts = std::min(std::max(p.stepTimeS, 0.0), dur);
      out = {{0.0, p.step0W}, {ts, p.step0W}, {ts, p.step1W}, {dur, p.step1W}};
      break;
    }
    case TransientPresetKind::Pl1Pl2: {
      const double tau = std::min(std::max(p.tauS, 0.0), dur);
      out = {{0.0, p.pl2W}, {tau, p.pl2W}, {tau, p.pl1W}, {dur, p.pl1W}};
      break;
    }
    case TransientPresetKind::PulseTrain: {
      const double period = (isFin(p.pulsePeriodS) && p.pulsePeriodS > 0.0) ? p.pulsePeriodS : dur;
      const double high = period * std::min(std::max(p.pulseDuty, 0.0), 1.0);
      double t = 0.0;
      int guard = 0;
      // Hold-then-jump segments (a linear PWL segment between equal-value points is a hold; a
      // duplicate-t pair is the vertical edge). Guarded so a tiny period cannot explode the list.
      while (t < dur && guard < 2048) {
        const double hEnd = std::min(t + high, dur);
        if (hEnd > t) {
          out.push_back({t, p.pulseHighW});
          out.push_back({hEnd, p.pulseHighW});
        }
        const double lEnd = std::min(t + period, dur);
        if (lEnd > hEnd) {
          out.push_back({hEnd, p.pulseLowW});
          out.push_back({lEnd, p.pulseLowW});
        }
        t += period;
        ++guard;
      }
      if (out.empty()) out = {{0.0, p.pulseHighW}, {dur, p.pulseHighW}};
      break;
    }
    case TransientPresetKind::SinglePulse: {  // [QW-2]: W for widthS, then 0 to the end
      const double w = std::min(std::max(p.singleWidthS, 0.0), dur);
      out = {{0.0, p.singleW}, {w, p.singleW}, {w, 0.0}, {dur, 0.0}};
      break;
    }
  }
  return normalizeProfile(std::move(out));
}

// --------------------------------------------------------------------------------------------
// Spec draft
// --------------------------------------------------------------------------------------------
TransientSpecDraft normalizeSpecDraft(TransientSpecDraft d) {
  if (!isFin(d.durationS) || d.durationS <= 0.0) d.durationS = 1.0;
  if (!isFin(d.dtMaxS) || d.dtMaxS <= 0.0) d.dtMaxS = 0.1;
  if (d.maxSteps < 1) d.maxSteps = 1;
  if (d.keyframeStride < 0) d.keyframeStride = 0;  // 0 = auto (budget-derived; F-5 elide)
  // refineCount is deliberately NOT clamped (delta-review NEW-3): a persisted count outside the
  // engine's [0, 32] schedule bound must reach the engine and refuse LOUDLY (TRANSIENT_BAD_SPEC)
  // exactly as CLI --run-transient does on the same file — the F-5 philosophy ("a nonsensical
  // persisted value is the engine's to refuse loudly") applied to this field. A silent clamp
  // here made UI-Run march a different schedule than the CLI on an invalid design.
  // A field of view a few frames wide is the floor. A kept frame is 8 B per grid cell
  // (planKeyframes), so 8 MiB holds one frame of about a million cells; clamp there. A larger grid
  // keeps fewer frames and the ring degrades to breakpoints + peak. (The floor was sized for one
  // frame at the old 600,000-cell default, which E19 no-cap removed.)
  const double budgetFloor = 8.0 * 1024.0 * 1024.0;
  if (!isFin(d.frameBudgetBytes) || d.frameBudgetBytes < budgetFloor)
    d.frameBudgetBytes = budgetFloor;
  if (!isFin(d.junctionLimitK) || d.junctionLimitK <= 0.0) {
    d.hasJunctionLimit = false;
    d.junctionLimitK = 358.15;
  }
  return d;
}

// Persisted-config ⇄ draft mapping (review F-5) — see the header contract.
cryo::app::PlateTransientConfig transientConfigFromDraft(const TransientSpecDraft& d) {
  cryo::app::PlateTransientConfig cfg;
  cfg.durationS = d.durationS;
  cfg.dtMaxS = d.dtMaxS;
  // The COUNT rides the toggle (F-5): a design opened with refineAfterBreakpoint: 2 emits 2,
  // never a silently rewritten constant.
  if (d.refineAfterBreakpoint) cfg.refineAfterBreakpoint = d.refineCount;
  cfg.maxSteps = static_cast<std::int64_t>(d.maxSteps);
  cfg.frameBudgetBytes = static_cast<std::int64_t>(d.frameBudgetBytes);
  // Stride 0 = auto ⇒ ELIDED (absent ⇔ the engine's budget-derived default — F-5).
  if (d.keyframeStride > 0) cfg.keyframeStride = static_cast<std::int64_t>(d.keyframeStride);
  cfg.keepPeak = d.keepPeak;
  if (d.hasJunctionLimit) cfg.junctionLimitK = d.junctionLimitK;
  cfg.maxStepCellProduct = d.maxStepCellProduct;  // carried untouched (F-5: never dropped)
  // E9/β (D-E9β-1): the pool block rides present-IFF dynamic; the K value is emitted with it
  // (value-exact round-trip; a foreign absent-K dynamic block pins the default on re-save —
  // the recorded N-1 posture class).
  cfg.poolDynamic = d.poolDynamic;
  if (d.poolDynamic) cfg.poolMacroStepK = static_cast<std::int64_t>(d.poolMacroStepK);
  // E9/γ (D-E9γ-7): the flag rides the toggle; the knobs are carried FAITHFULLY (design-file-
  // only, no UI fields — Run must never drop or rewrite them; the F-5 discipline).
  cfg.gammaEnabled = d.gammaEnabled;
  if (d.gammaEnabled) {
    cfg.gammaTauPulldownS = d.gammaTauPulldownS;
    cfg.gammaTauCondenserS = d.gammaTauCondenserS;
    cfg.gammaEvapWallJK = d.gammaEvapWallJK;
    cfg.gammaLoopVaporVolM3 = d.gammaLoopVaporVolM3;
    cfg.gammaRewetFraction = d.gammaRewetFraction;
  }
  return cfg;
}

void seedDraftFromConfig(TransientSpecDraft& d, const cryo::app::PlateTransientConfig& cfg) {
  d.durationS = cfg.durationS;
  d.dtMaxS = cfg.dtMaxS;
  d.refineAfterBreakpoint = cfg.refineAfterBreakpoint.has_value();
  if (cfg.refineAfterBreakpoint.has_value()) d.refineCount = *cfg.refineAfterBreakpoint;
  if (cfg.maxSteps.has_value()) d.maxSteps = static_cast<int>(*cfg.maxSteps);
  if (cfg.frameBudgetBytes.has_value())
    d.frameBudgetBytes = static_cast<double>(*cfg.frameBudgetBytes);
  // Optionals whose ABSENCE is meaningful assign both ways (load-authoritative — a previous
  // design's stride/cap must not leak into a design that does not carry one).
  d.keyframeStride =
      cfg.keyframeStride.has_value() ? static_cast<int>(*cfg.keyframeStride) : 0;
  d.keepPeak = cfg.keepPeak;
  d.hasJunctionLimit = cfg.junctionLimitK.has_value();
  if (cfg.junctionLimitK.has_value()) d.junctionLimitK = *cfg.junctionLimitK;
  d.maxStepCellProduct = cfg.maxStepCellProduct;
  // E9/β: posture assigns BOTH ways (load-authoritative — a frozen design must not inherit a
  // previous design's dynamic posture); K seeds the engine default when absent.
  d.poolDynamic = cfg.poolDynamic;
  d.poolMacroStepK =
      cfg.poolMacroStepK.has_value() ? static_cast<int>(*cfg.poolMacroStepK) : 8;
  // E9/γ: flag + knobs assign BOTH ways (load-authoritative; absent knobs stay absent so a
  // knob-less design never inherits a previous design's values).
  d.gammaEnabled = cfg.gammaEnabled;
  d.gammaTauPulldownS = cfg.gammaTauPulldownS;
  d.gammaTauCondenserS = cfg.gammaTauCondenserS;
  d.gammaEvapWallJK = cfg.gammaEvapWallJK;
  d.gammaLoopVaporVolM3 = cfg.gammaLoopVaporVolM3;
  d.gammaRewetFraction = cfg.gammaRewetFraction;
  d = normalizeSpecDraft(d);
}

// [QW-4] — see the header contract.
std::string transientSpecEcho(const TransientSpecDraft& d) {
  namespace ca = cryo::app;
  std::string out = "dur " + ca::fmt(d.durationS, 1) + " s";
  out += "  \xC2\xB7  dt \xE2\x89\xA4 " + ca::fmt(d.dtMaxS, 3) + " s";
  if (d.hasJunctionLimit) out += "  \xC2\xB7  limit " + ca::fmtT(d.junctionLimitK);
  if (d.poolDynamic) {
    out += "  \xC2\xB7  dynamic pool (K=" + std::to_string(d.poolMacroStepK) + ")";
  } else {
    out += "  \xC2\xB7  frozen t=0 boundary (unlimited)";
  }
  // The EXPERIMENTAL badge rides the echo — a retained γ line must not shed its badge.
  if (d.gammaEnabled) out += "  \xC2\xB7  \xCE\xB3 (EXPERIMENTAL)";
  return out;
}

const char* transientScopeNote() {
  return "Transient scope: backward-Euler plate thermal mass uses the material density \xC3\x97 "
         "cp. Pool/coolant boundary behavior follows the selected posture below.";
}

const char* transientPoolPostureNote(bool dynamic) {
  if (dynamic) {
    return "Dynamic pool (\xCE\xB2): inventory and saturation physics advance every dt with the "
           "plate. When a cycle is attached, only its operating point is refreshed every K steps "
           "and at profile breakpoints; stage-1 capacity and turndown bounds are enforced.";
  }
  return "Frozen boundary (\xCE\xB1): pool/coolant temperature and pressure stay at their t = 0 "
         "values and act as an unlimited thermal reservoir for the whole march; boundary warm-up, "
         "depletion, boil-off, and loop-capacity limits are not modeled.";
}

const char* transientPwlInterpolationNote() {
  return "Power is linearly interpolated between adjacent breakpoints. Equal-time breakpoint "
         "pairs create an instantaneous step; outside the table, the nearest endpoint power is "
         "held.";
}

bool seedJunctionLimitFromSolveFor(TransientSpecDraft& d, bool solveForEnabled,
                                   double maxJunctionTempK) {
  if (d.hasJunctionLimit) return false;  // never overwrite a limit the draft already holds
  if (!solveForEnabled) return false;
  if (!isFin(maxJunctionTempK) || maxJunctionTempK <= 0.0) return false;
  d.hasJunctionLimit = true;
  d.junctionLimitK = maxJunctionTempK;
  return true;
}

int estimateTransientSteps(const TransientSpecDraft& draft,
                           const std::vector<double>& breakpointTimes) {
  const double dur = (isFin(draft.durationS) && draft.durationS > 0.0) ? draft.durationS : 1.0;
  const double dtMax = (isFin(draft.dtMaxS) && draft.dtMaxS > 0.0) ? draft.dtMaxS : dur;
  std::set<double> nodes;
  nodes.insert(0.0);
  nodes.insert(dur);
  for (double t : breakpointTimes) {
    if (isFin(t) && t > 0.0 && t < dur) nodes.insert(t);
  }
  long long sum = 0;
  double prev = 0.0;
  bool first = true;
  for (double n : nodes) {
    if (!first) {
      const double segLen = n - prev;
      if (segLen > 0.0) sum += static_cast<long long>(std::ceil(segLen / dtMax));
    }
    prev = n;
    first = false;
  }
  if (sum < 1) sum = 1;
  if (sum > draft.maxSteps) sum = draft.maxSteps;
  return static_cast<int>(sum);
}

TransientRunGate transientRunGate(const TransientSpecDraft& draft, bool hasMesh, bool hasLoad,
                                  bool materialTransientCapable, bool running,
                                  const std::optional<std::string>& expectedMeshName,
                                  const std::string& emptyImportReason) {
  TransientRunGate gate;
  if (running) gate.reasons.push_back("A transient march is already running");
  // [QW-6] deep-linked reasons: name the surface that fixes the gate, and name the design's
  // saved mesh when the store holds it (geometry_panel's expectedMeshName hint, reused here).
  if (!hasMesh) {
    if (!emptyImportReason.empty()) {
      gate.reasons.push_back(emptyImportReason +
                             " (Plate Lab \xE2\x96\xB8 Geometry or Heat load map)");
    } else if (expectedMeshName.has_value() && !expectedMeshName->empty()) {
      gate.reasons.push_back("No mesh loaded \xE2\x80\x94 import \xE2\x80\x9C" +
                             *expectedMeshName +
                             "\xE2\x80\x9D in Plate Lab \xE2\x96\xB8 Geometry (the design was "
                             "saved with it)");
    } else {
      gate.reasons.push_back(
          "No mesh loaded \xE2\x80\x94 import an STL in Plate Lab \xE2\x96\xB8 Geometry");
    }
  }
  if (!hasLoad)
    gate.reasons.push_back(
        "No heat sources \xE2\x80\x94 add sources in Plate Lab \xE2\x96\xB8 Heat load map");
  if (!materialTransientCapable)
    gate.reasons.push_back(
        "Material has no density/cp \xE2\x80\x94 set both to make it transient-capable "
        "(Plate Lab \xE2\x96\xB8 Plate sim \xE2\x96\xB8 Material)");
  if (!isFin(draft.durationS) || draft.durationS <= 0.0)
    gate.reasons.push_back("Duration must be greater than 0");
  gate.canRun = gate.reasons.empty();
  return gate;
}

// --------------------------------------------------------------------------------------------
// Scrubber
// --------------------------------------------------------------------------------------------
ScrubResolution resolveScrubStep(int step, const std::vector<int>& keyframeSteps, int totalSteps) {
  ScrubResolution r;
  if (totalSteps <= 0 || step < 0 || step >= totalSteps) {
    r.kind = ScrubResolutionKind::OutOfRange;
    r.keyframeStep = -1;
    return r;
  }
  // Largest keyframe <= step (keyframeSteps is sorted ascending).
  int nearestEarlier = -1;
  bool exact = false;
  for (int k : keyframeSteps) {
    if (k > step) break;
    nearestEarlier = k;
    if (k == step) exact = true;
  }
  if (exact) {
    r.kind = ScrubResolutionKind::Keyframe;
    r.keyframeStep = step;
  } else {
    r.kind = ScrubResolutionKind::NeedsRemarch;
    r.keyframeStep = nearestEarlier;  // -1 ⇒ march from the t=0 initial state
  }
  return r;
}

std::vector<double> scrubberTickFractions(const std::vector<int>& steps, int totalSteps) {
  std::vector<double> out;
  if (totalSteps <= 1) return out;
  const double denom = static_cast<double>(totalSteps - 1);
  for (int s : steps) {
    if (s < 0 || s >= totalSteps) continue;
    out.push_back(static_cast<double>(s) / denom);
  }
  return out;
}

void requestScrubStep(TransientScrubberState& state, int step) {
  state.selectedStep = step;
  state.pendingScrubStep = step;  // coalescing: newest wins
}

std::optional<int> takeScrubRequest(TransientScrubberState& state) {
  std::optional<int> req = state.pendingScrubStep;
  state.pendingScrubStep.reset();
  return req;
}

// --------------------------------------------------------------------------------------------
// Run-generation tokens (review F-3) — see the header for the disjoint-space rationale.
// --------------------------------------------------------------------------------------------

cryo::app::EngineJobToken transientJobToken(std::uint64_t generation) {
  return cryo::app::EngineJobToken{cryo::app::EngineJobKind::Plate,
                                   kTransientTokenGenerationBit | generation};
}

bool transientTokenCurrent(const std::optional<cryo::app::EngineJobToken>& token,
                           std::uint64_t generation) {
  return generation != 0 && token.has_value() && *token == transientJobToken(generation);
}

// --------------------------------------------------------------------------------------------
// Profile store accessors (LABEL-keyed — repointed onto the persisted store at E9α integration)
// --------------------------------------------------------------------------------------------
namespace {
const cryo::app::PlateSourcePowerProfile* findProfileEntry(const TransientProfileStore& store,
                                                           const std::string& label) {
  if (label.empty()) return nullptr;  // unlabeled sources cannot bind (Lane B's label binding)
  for (const cryo::app::PlateSourcePowerProfile& entry : store) {
    if (entry.label == label) return &entry;
  }
  return nullptr;
}
}  // namespace

bool hasTransientProfile(const TransientProfileStore& store, const std::string& label) {
  const cryo::app::PlateSourcePowerProfile* entry = findProfileEntry(store, label);
  return entry != nullptr && !entry->breakpoints.empty();
}

std::optional<TransientProfile> transientProfileFor(const TransientProfileStore& store,
                                                    const std::string& label) {
  const cryo::app::PlateSourcePowerProfile* entry = findProfileEntry(store, label);
  if (entry == nullptr || entry->breakpoints.empty()) return std::nullopt;
  TransientProfile out;
  out.reserve(entry->breakpoints.size());
  for (const std::array<double, 2>& bp : entry->breakpoints) out.push_back({bp[0], bp[1]});
  return out;
}

void setTransientProfile(TransientProfileStore& store, const std::string& label,
                         TransientProfile profile) {
  if (label.empty()) return;  // nowhere to bind — the editor disables the UI for unlabeled sources
  profile = normalizeProfile(std::move(profile));
  if (profile.empty()) {
    clearTransientProfile(store, label);
    return;
  }
  std::vector<std::array<double, 2>> rows;
  rows.reserve(profile.size());
  for (const TransientBreakpoint& bp : profile) rows.push_back({bp.t, bp.powerW});
  for (cryo::app::PlateSourcePowerProfile& entry : store) {
    if (entry.label == label) {
      entry.breakpoints = std::move(rows);
      return;
    }
  }
  cryo::app::PlateSourcePowerProfile entry;
  entry.label = label;
  entry.breakpoints = std::move(rows);
  store.push_back(std::move(entry));
}

bool renameTransientProfileLabel(TransientProfileStore& store, const std::string& oldLabel,
                                 const std::string& newLabel, bool otherSourceStillHasOldLabel) {
  if (oldLabel.empty() || newLabel.empty() || newLabel == oldLabel) return false;
  if (otherSourceStillHasOldLabel) return false;  // shared label: never steal the entry
  for (const cryo::app::PlateSourcePowerProfile& sp : store) {
    if (sp.label == newLabel) return false;  // never clobber an existing entry
  }
  for (cryo::app::PlateSourcePowerProfile& sp : store) {
    if (sp.label == oldLabel) {
      sp.label = newLabel;  // in place — vector position (and file emission order) preserved
      return true;
    }
  }
  return false;
}

void clearTransientProfile(TransientProfileStore& store, const std::string& label) {
  for (auto it = store.begin(); it != store.end(); ++it) {
    if (it->label == label) {
      store.erase(it);
      return;
    }
  }
}

// [QW-3] value equivalence over the submit payload — see the header contract.
bool transientConfigsEquivalent(const cryo::app::PlateTransientConfig& a,
                                const cryo::app::PlateTransientConfig& b) {
  return a.durationS == b.durationS && a.dtMaxS == b.dtMaxS &&
         a.refineAfterBreakpoint == b.refineAfterBreakpoint && a.maxSteps == b.maxSteps &&
         a.frameBudgetBytes == b.frameBudgetBytes && a.keyframeStride == b.keyframeStride &&
         a.keepPeak == b.keepPeak && a.junctionLimitK == b.junctionLimitK &&
         a.maxStepCellProduct == b.maxStepCellProduct && a.poolDynamic == b.poolDynamic &&
         a.poolMacroStepK == b.poolMacroStepK && a.gammaEnabled == b.gammaEnabled &&
         a.gammaTauPulldownS == b.gammaTauPulldownS &&
         a.gammaTauCondenserS == b.gammaTauCondenserS && a.gammaEvapWallJK == b.gammaEvapWallJK &&
         a.gammaLoopVaporVolM3 == b.gammaLoopVaporVolM3 &&
         a.gammaRewetFraction == b.gammaRewetFraction;
}

bool transientProfileStoresEquivalent(const TransientProfileStore& a,
                                      const TransientProfileStore& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].label != b[i].label) return false;
    if (a[i].breakpoints != b[i].breakpoints) return false;
  }
  return true;
}

std::vector<double> transientBreakpointTimes(const TransientProfileStore& store,
                                             double durationS) {
  std::set<double> nodes;
  for (const cryo::app::PlateSourcePowerProfile& entry : store) {
    for (const std::array<double, 2>& bp : entry.breakpoints) {
      if (isFin(bp[0]) && bp[0] > 0.0 && bp[0] < durationS) nodes.insert(bp[0]);
    }
  }
  return std::vector<double>(nodes.begin(), nodes.end());
}

TransientSubmitInput transientSubmitInput(const cryo::app::AppState& app) {
  TransientSubmitInput out;
  if ((out.refusal = app.singlePhaseChannelSetupBlocker(true))) return out;
  if (app.plate.generator.has_value()) {
    // E19 no-cap: Run's stage A before the Run-time cavity check voxelizes on this thread.
    const std::optional<cryo::PlateSimInput> in = app.plateInput();
    if (in && (!in->discretization || in->discretization->mode == cryo::DiscretizationMode::Uniform)) {
      if (std::optional<cryo::PlateSimResult> memory = cryo::plate::hostMemoryStageARefusal(*in)) {
        out.refusal = memory->error.value_or(std::string());
        return out;
      }
    }
    if (std::optional<std::string> refusal = app.coldPlateGeneratorStatus(true).voidRefusal) {
      out.refusal = std::move(refusal);
      return out;
    }
  }
  out.input = app.plateInput();
  return out;
}

}  // namespace cryostudio::ui
