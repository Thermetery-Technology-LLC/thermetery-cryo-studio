// ============================================================================================
// cycle.cpp — 1:1 transliteration of src/engine/cycle/index.ts.
//
// Line-locked against index.ts. solveSystem's try/catch → ok=false conversion, the makeCachedProps
// wrap, the single/cascade dispatch, the ambient decoration, and validateSpec/validateLoop are
// transliterated verbatim; `double` everywhere. The TS spec-validation string messages are kept
// byte-for-byte (they surface via errorResult; only (code, severity) is gated, but the strings
// carry over for faithful diagnostics).
//
// v0.7: the optional warm-start `seed` is threaded straight through to the dispatch (cryo/cycle/
// seed.hpp owns the contract). It is WIRED here and UNWIRED at every production call site by
// measurement — see cycle.hpp's header.
// ============================================================================================
#include "cryo/cycle/cycle.hpp"

#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <variant>

#include "cryo/cycle/cascade.hpp"    // solveCascade
#include "cryo/cycle/env.hpp"        // decorateAmbient
#include "cryo/cycle/report.hpp"     // errorResult
#include "cryo/cycle/singleStage.hpp"  // solveSingleStage
#include "props_cache.hpp"           // makeCachedProps (libs/props/src — internal header)

namespace cryo::cycle {

namespace {

// index.ts:85-132 — per-loop validation. Returns an empty optional (TS null) when valid.
std::optional<std::string> validateLoop(const cryo::LoopSpec& loop) {
  const std::string& id = loop.id;
  if (loop.refrigerant.empty()) return "loop '" + id + "': refrigerant is required";
  const cryo::CompressorParams& c = loop.compressor;
  if (!(c.displacement > 0)) return "loop '" + id + "': compressor displacement must be > 0";
  if (!(c.speed > 0)) return "loop '" + id + "': compressor speed must be > 0";
  if (!(c.etaVolumetric > 0 && c.etaVolumetric <= 1))
    return "loop '" + id + "': etaVolumetric must be in (0, 1]";
  if (!(c.etaIsentropic > 0 && c.etaIsentropic <= 1))
    return "loop '" + id + "': etaIsentropic must be in (0, 1]";
  if (!(c.heatLossFraction >= 0 && c.heatLossFraction < 1))
    return "loop '" + id + "': heatLossFraction must be in [0, 1)";
  if (loop.condenser.has_value()) {
    const cryo::CondenserParams& k = *loop.condenser;
    if (!(k.UA > 0)) return "loop '" + id + "': condenser UA must be > 0";
    if (!(k.mediumFlowCapacity > 0))
      return "loop '" + id + "': condenser mediumFlowCapacity must be > 0";
    if (!(k.subcooling >= 0)) return "loop '" + id + "': condenser subcooling must be >= 0";
    if (!(k.mediumInletT > 0)) return "loop '" + id + "': condenser mediumInletT must be > 0 K";
  }
  if (loop.evaporator.has_value()) {
    const cryo::EvaporatorSpec& e = *loop.evaporator;
    if (std::holds_alternative<cryo::EvaporatorThermal>(e)) {
      const cryo::EvaporatorThermal& t = std::get<cryo::EvaporatorThermal>(e);
      if (!(t.UA > 0)) return "loop '" + id + "': evaporator UA must be > 0";
      if (!(t.mediumFlowCapacity > 0))
        return "loop '" + id + "': evaporator mediumFlowCapacity must be > 0";
      if (!(t.mediumInletT > 0)) return "loop '" + id + "': evaporator mediumInletT must be > 0 K";
    } else if (!(std::get<cryo::EvaporatorImposedLoad>(e).Q > 0)) {
      return "loop '" + id + "': imposed load Q must be > 0 W";
    }
  }
  if (std::holds_alternative<cryo::ExpansionTxv>(loop.expansion)) {
    if (!(std::get<cryo::ExpansionTxv>(loop.expansion).superheat >= 0))
      return "loop '" + id + "': TXV superheat must be >= 0 K";
  } else {
    const cryo::ExpansionCapTube& ct = std::get<cryo::ExpansionCapTube>(loop.expansion);
    if (!(ct.diameter > 0)) return "loop '" + id + "': cap tube diameter must be > 0";
    if (!(ct.length > 0)) return "loop '" + id + "': cap tube length must be > 0";
    // Native-only suction-line HX length. Absent = adiabatic; when present it must be a
    // positive length that fits inside the tube. Rejecting rather than silently clamping —
    // capTubeMassFlow's clamp is a numerical guard, not an input policy.
    if (ct.lengthHX.has_value()) {
      if (!(*ct.lengthHX > 0))
        return "loop '" + id + "': cap tube heat-exchange length must be > 0 when set";
      if (*ct.lengthHX > ct.length)
        return "loop '" + id + "': cap tube heat-exchange length must not exceed the tube length";
    }
  }
  if (loop.cascadeSubcooling.has_value() && !(*loop.cascadeSubcooling >= 0))
    return "loop '" + id + "': cascadeSubcooling must be >= 0 K";
  if (loop.evapDP.has_value() && !(std::isfinite(*loop.evapDP) && *loop.evapDP >= 0))
    return "loop '" + id + "': evapDP must be a finite pressure drop >= 0 Pa";
  return std::nullopt;
}

// index.ts:47-83 — full-spec validation.
std::optional<std::string> validateSpec(const cryo::SystemSpec& spec) {
  if (spec.ambient.has_value()) {
    if (!(std::isfinite(spec.ambient->T) && spec.ambient->T > 0))
      return "ambient.T must be a finite absolute temperature in K";
    const std::optional<double>& rh = spec.ambient->relHumidity;
    if (rh.has_value() && !(*rh >= 0 && *rh <= 1))
      return "ambient.relHumidity must be within [0, 1]";
  }
  if (spec.kind == cryo::SystemKind::Single) {
    if (spec.loops.size() != 1)
      return "single system must have exactly 1 loop (got " + std::to_string(spec.loops.size()) +
             ")";
    const cryo::LoopSpec& loop = spec.loops[0];
    if (!loop.condenser.has_value())
      return "loop '" + loop.id + "': single-stage loop needs a condenser";
    if (!loop.evaporator.has_value())
      return "loop '" + loop.id + "': single-stage loop needs an evaporator";
    return validateLoop(loop);
  }
  if (spec.kind == cryo::SystemKind::Cascade) {
    if (spec.loops.size() != 2) return "cascade system must have exactly 2 loops [low, high]";
    if (!spec.cascadeHX.has_value() || !(spec.cascadeHX->UA > 0))
      return "cascade system needs a cascadeHX with UA > 0";
    const cryo::LoopSpec& lowLoop = spec.loops[0];
    const cryo::LoopSpec& highLoop = spec.loops[1];
    if (!lowLoop.evaporator.has_value())
      return "low stage '" + lowLoop.id + "' needs an evaporator";
    if (lowLoop.condenser.has_value())
      return "low stage '" + lowLoop.id +
             "' must not have a condenser (it rejects into the cascade HX)";
    if (!highLoop.condenser.has_value())
      return "high stage '" + highLoop.id + "' needs a condenser";
    if (highLoop.evaporator.has_value())
      return "high stage '" + highLoop.id +
             "' must not have an evaporator (it absorbs from the cascade HX)";
    const std::optional<std::string> lowErr = validateLoop(lowLoop);
    return lowErr.has_value() ? lowErr : validateLoop(highLoop);
  }
  return "unknown system kind";
}

}  // namespace

// index.ts:24-41
cryo::SystemResult solveSystem(const cryo::SystemSpec& spec, cryo::PropsAPI& props,
                               const std::optional<cryo::SystemSeed>& seed) {
  try {
    const std::optional<std::string> specError = validateSpec(spec);
    if (specError.has_value()) return errorResult(*specError, "INVALID_SPEC");
    std::unique_ptr<cryo::PropsAPI> cached = cryo::makeCachedProps(props);
    cryo::SystemResult result = spec.kind == cryo::SystemKind::Single
                                    ? solveSingleStage(spec, *cached, seed)
                                    : solveCascade(spec, *cached, seed);
    // Advisory only — attaches result.ambient + condensation/frost warnings.
    if (spec.ambient.has_value()) return decorateAmbient(*spec.ambient, result);
    return result;
  } catch (const cryo::PropsError& err) {
    return errorResult(std::string("Fluid property error: ") + err.what(), "PROPS_ERROR");
  } catch (const std::exception& err) {
    return errorResult(err.what(), "INTERNAL_ERROR");
  }
}

}  // namespace cryo::cycle
