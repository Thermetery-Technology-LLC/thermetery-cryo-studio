// ============================================================================================
// transient_pool_dynamics.cpp — deterministic E9 beta/gamma pool state and boiling helpers.
// ============================================================================================
#include "transient_pool_dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#include "cryo/plate/channels/correlations.hpp"
#include "flooded.hpp"

namespace cryo::plate {

namespace {

namespace cc = cryo::conduction;

cryo::SimWarning W(const char* code, cryo::WarningSeverity severity, std::string message) {
  return {code, severity, std::move(message)};
}

}  // namespace

namespace transient_detail {

using cryo::WarningSeverity;

PoolGeometry buildPoolGeometry(const cryo::PlateSimInput& pin, const VoxelGrid& grid,
                               int64_t addedLayers, const cryo::SatTable& table) {
  PoolGeometry g;
  const int64_t nxny = grid.nx * grid.ny;
  const auto layerHasSolid = [&](int64_t k) -> bool {
    for (int64_t c = k * nxny; c < (k + 1) * nxny; ++c)
      if (grid.solid[static_cast<std::size_t>(c)] == 1) return true;
    return false;
  };
  const int64_t baseLayers = addedLayers;  // D-E8γ-2: the level datum is the PLATE's
  g.kminSolid = baseLayers;
  for (int64_t k = baseLayers; k < grid.nz; ++k) {
    if (layerHasSolid(k)) {
      g.kminSolid = k;
      break;
    }
  }
  g.kmaxSolid = grid.nz - 1;
  for (int64_t k = grid.nz - 1; k >= 0; --k) {
    if (layerHasSolid(k)) {
      g.kmaxSolid = k;
      break;
    }
  }
  FreeVolumeGrid fv;
  fv.nx = grid.nx;
  fv.ny = grid.ny;
  fv.dx = grid.dx;
  fv.solid = &grid.solid;
  g.profile = buildFreeVolumeProfile(fv, g.kminSolid, g.kmaxSolid);
  g.molarG = table.molarMass * 1000.0;
  g.floodVaporH =
      (pin.floodVaporH.has_value() && *pin.floodVaporH > 0) ? *pin.floodVaporH : 0.0;
  return g;
}

/// Invert freeVolumeBelow(profile, L)·rhoMix = m for L on [0, 1] — monotone bisection to
/// LEVEL_BISECT_TOL (D-E9β-5). m ≤ 0 ⇒ 0; a full column ⇒ 1.
double levelFromMass(const FreeVolumeProfile& profile, double rhoMix, double m) {
  if (!(m > 0)) return 0.0;
  if (m >= profile.totalFreeVolume * rhoMix) return 1.0;
  double lo = 0.0, hi = 1.0;
  while (hi - lo > LEVEL_BISECT_TOL) {
    const double mid = 0.5 * (lo + hi);
    if (freeVolumeBelow(profile, mid) * rhoMix < m) lo = mid;
    else hi = mid;
  }
  return 0.5 * (lo + hi);
}

/// D-E9β-5: rebuild the flooded Robin set at a schedule-step boundary — the EXACT α Cooper
/// closure evaluated ONCE at the marched wall field (no inner Picard; the next BE step relaxes
/// the coupling), at the given pool state. Pure function of (P-derived cooperK, level, Tsat,
/// wall field) — the scrub re-march replays it byte-identically from the stored pool series.
std::vector<cc::RobinFace> rebuildPoolRobin(const VoxelGrid& grid,
                                            const std::vector<int64_t>& wetted,
                                            const PoolGeometry& geom, double level,
                                            double TsatNow, double cooperK,
                                            const std::vector<double>& T) {
  std::vector<double> h(wetted.size(), 0.0);
  const double zLevel = floodedZLevel(geom.kminSolid, geom.kmaxSolid, grid.dx, level);
  const std::vector<uint8_t> sub = classifySubmerged(grid.nx, grid.ny, grid.dx, wetted, zLevel);
  for (std::size_t i = 0; i < wetted.size(); ++i) {
    if (sub[i] != 1) continue;  // dried faces fall to the vapor-space BC below (or adiabatic)
    const double v = T[static_cast<std::size_t>(wetted[i])];
    if (!std::isfinite(v)) continue;
    const double dT = v - TsatNow;
    if (dT > 0) {
      // Exact Cooper closure (flooded.cpp verbatim): q = (K·dT)^(1/0.33); h = q/dT.
      const double q = std::pow(cooperK * dT, 1 / 0.33);
      h[i] = q / dT;
    }
    // dT <= 0 ⇒ h stays 0: subcooled face, no Robin entry (the pinned flooded rule).
  }
  FloodedRobinArgs ra;
  ra.nx = grid.nx;
  ra.ny = grid.ny;
  ra.dx = grid.dx;
  ra.wetted = &wetted;
  ra.kminSolid = geom.kminSolid;
  ra.kmaxSolid = geom.kmaxSolid;
  ra.floodLevel = level;
  ra.floodVaporH = geom.floodVaporH;
  ra.Tsat = TsatNow;
  ra.hFace = &h;
  return buildFloodedRobin(ra);
}

/// E9/γ (D-E9γ-2): the γ Robin rebuild — evaluate the per-face regime transitions at this
/// boundary (deadband hysteresis; a non-submerged face resets to NUCLEATE), then build h per
/// branch: NUCLEATE faces byte-VERBATIM the β Cooper expression (a γ march whose faces never
/// leave nucleate is bitwise the β march — gate D-E9γ-8a); POST_CHF faces ride the post-CHF
/// curve. `regime` is IN-OUT and owned by the caller; the scrub re-march passes the STORED
/// record with evalFlips = false (transitions are never re-evaluated on a scrub — D-E9γ-5).
std::vector<cc::RobinFace> rebuildPoolRobinGamma(
    const VoxelGrid& grid, const std::vector<int64_t>& wetted, const PoolGeometry& geom,
    double level, double TsatNow, const GammaBoilingCurve& curve, const std::vector<double>& T,
    std::vector<uint8_t>& regime, bool evalFlips, double rewetFraction, double& filmFracOut) {
  std::vector<double> h(wetted.size(), 0.0);
  const double zLevel = floodedZLevel(geom.kminSolid, geom.kmaxSolid, grid.dx, level);
  const std::vector<uint8_t> sub = classifySubmerged(grid.nx, grid.ny, grid.dx, wetted, zLevel);
  int64_t nSub = 0, nFilm = 0;
  for (std::size_t i = 0; i < wetted.size(); ++i) {
    if (sub[i] != 1) {
      // Dried face: falls to the vapor-space BC below; its regime resets — a re-submerge is a
      // quench from the vapor space (recorded D-E9γ-2).
      if (evalFlips) regime[i] = 0;
      continue;
    }
    nSub++;
    const double v = T[static_cast<std::size_t>(wetted[i])];
    if (!std::isfinite(v)) continue;
    const double dT = v - TsatNow;
    if (evalFlips) {
      if (regime[i] == 0) {
        if (dT >= curve.dTchf) regime[i] = 1;  // the Cooper flux would exceed q_CHF
      } else if (dT <= rewetFraction * curve.dTchf) {
        regime[i] = 0;  // re-wet through the deadband (the Leidenfrost collapse, reduced)
      }
    }
    if (regime[i] == 1) {
      nFilm++;
      if (dT > 0) h[i] = gammaPostChfFlux(curve, dT) / dT;
      // dT <= 0 ⇒ h stays 0 (the pinned subcooled rule).
    } else if (dT > 0) {
      // Exact Cooper closure (flooded.cpp verbatim): q = (K·dT)^(1/0.33); h = q/dT.
      const double q = std::pow(curve.cooperK * dT, 1 / 0.33);
      h[i] = q / dT;
    }
  }
  filmFracOut = nSub > 0 ? static_cast<double>(nFilm) / static_cast<double>(nSub) : 0.0;
  FloodedRobinArgs ra;
  ra.nx = grid.nx;
  ra.ny = grid.ny;
  ra.dx = grid.dx;
  ra.wetted = &wetted;
  ra.kminSolid = geom.kminSolid;
  ra.kmaxSolid = geom.kmaxSolid;
  ra.floodLevel = level;
  ra.floodVaporH = geom.floodVaporH;
  ra.Tsat = TsatNow;
  ra.hFace = &h;
  return buildFloodedRobin(ra);
}

void initializePoolRuntime(PoolRuntimeState& state, const PoolMarchBindings& bindings) {
  // The caller guarantees a flooded rig and a saturation table.
  state.geom =
      buildPoolGeometry(bindings.input, bindings.grid, bindings.addedLayers, bindings.table);
  state.interp.emplace(bindings.table);
  state.P = bindings.input.flooded->pressure;
  const SatSample sat0 = state.interp->at(state.P);
  state.Tsat = sat0.Tdew;
  state.cooperK = cooperPoolH(state.P / bindings.table.Pcrit, state.geom.molarG, 1);
  if (bindings.dynamics != nullptr && bindings.dynamics->capacityW.has_value()) {
    state.capacity = *bindings.dynamics->capacityW;
  }
  if (bindings.dynamics != nullptr && bindings.dynamics->cycleEval) {
    const PoolCycleEval ev =
        bindings.dynamics->cycleEval(state.P, std::max(0.0, bindings.seedAppliedW));
    if (ev.ok) {
      state.Qpump = ev.QevapW;
      state.mdotLoop = ev.mdotKgS;
    }
  } else {
    bindings.warnings.push_back(
        W("TRANSIENT_POOL_NO_CYCLE", WarningSeverity::Info,
          "transient: dynamic pool with no attached cycle — sealed-vessel semantics "
          "(nothing pumps the pool; Q_evap = 0, so any plate heat pressurizes and boils "
          "off the inventory)."));
  }
  // Seed inventory (D-E9β-5): x_char at the seed applied power (the flooded bootstrap rule).
  state.lastStepQpool = std::max(0.0, bindings.seedAppliedW);
  const double xChar0 = characteristicQuality(state.lastStepQpool, state.mdotLoop, sat0.hfg);
  state.rhoMix =
      mixtureDensity(ziviVoidFraction(xChar0, sat0.rhoG, sat0.rhoF), sat0.rhoF, sat0.rhoG);
  if (bindings.seedCharge.has_value()) {
    state.m = bindings.seedCharge->liquidMassKg;  // the v0.6 chargeInverse semantics verbatim
    state.level = bindings.seedCharge->levelFraction;
  } else {
    const double rawLevel = bindings.input.floodLevel.value_or(0.5);
    state.level = !(rawLevel >= 0) ? 0.0 : (!(rawLevel <= 1) ? 1.0 : rawLevel);
    state.m = freeVolumeBelow(state.geom.profile, state.level) * state.rhoMix;
  }
  state.m0 = state.m;
  state.peakP = state.P;
  // β CHF anchor: Zuber at the CURRENT pool state (re-derived per schedule step). At the seed this
  // equals the α frozen anchor by construction (the flooded outcome's own ratio is
  // peak flux / zuberCHF at the same state).
  if (bindings.chfEvaluable) {
    const double qchf0 = zuberCHF(sat0.rhoF, sat0.rhoG, sat0.hfg, sat0.sigma);
    if (std::isfinite(qchf0) && qchf0 > 0) bindings.qCHF = qchf0;
    else bindings.chfEvaluable = false;
  }
  // E9/γ (D-E9γ-3): seed the lag states at the seed quasi-static operating point (τ = 0
  // knobs keep them pinned to it — the exact β limiting case) and the seed boiling curve.
  if (bindings.gammaOn) {
    state.gQs = state.Qpump;
    state.gLag1 = state.gQs;
    state.gLag2 = state.gQs;
    bindings.gammaCurve =
        gammaBoilingCurveAt(state.P, bindings.table.Pcrit, state.geom.molarG, sat0);
  }
}

void appendPoolRow(TransientResult& result, const PoolRuntimeState& state, bool gammaOn,
                   double poolDutyW, double pumpDutyW, double quasiStaticDutyW) {
  result.poolPressurePa.push_back(state.P);
  result.poolTsatK.push_back(state.Tsat);
  result.poolLiquidMassKg.push_back(state.m);
  result.poolLevelFraction.push_back(state.level);
  result.poolQpoolW.push_back(poolDutyW);
  result.poolQevapPumpedW.push_back(pumpDutyW);
  if (gammaOn) {
    result.gammaFilmAreaFrac.push_back(state.gFilmFrac);
    result.gammaQevapQsW.push_back(quasiStaticDutyW);
  }
}

bool advancePoolRuntime(PoolRuntimeState& state, const PoolMarchBindings& bindings,
                        int64_t s, double tS, double dtS, double Qpool, bool refreshCycle,
                        const std::vector<double>& field, std::string& err,
                        const char*& code) {
  if (!(dtS > 0)) return true;  // unreachable under the strict-ascent invariant
  // The delivered cycle duty is left-held over this completed schedule interval. The expensive
  // quasi-static hook may refresh its target at the END of selected intervals, for future steps.
  const double Qnet = Qpool - state.Qpump;
  const SatSample sat = state.interp->at(state.P);
  const double delta = 1e-4 * state.P;
  const SatSample satHi = state.interp->at(state.P + delta);
  const SatSample satLo = state.interp->at(state.P - delta);
  const double dRhoG = (satHi.rhoG - satLo.rhoG) / (2 * delta);
  const double dTsatDp = (satHi.Tdew - satLo.Tdew) / (2 * delta);
  const double Vcol = state.m / state.rhoMix;
  double Vvap = std::max(state.geom.profile.totalFreeVolume - Vcol, 0.0);
  // E9/γ (D-E9γ-3): the lumped loop inventory rides the vapor space as an effective extra
  // saturated-vapor volume, and the evaporator wall mass rides C_eff. Guarded — the β path
  // (γ off) takes no new arithmetic; γ-on zero knobs add bitwise zeros (gate D-E9γ-8a).
  if (bindings.gammaOn) Vvap += bindings.spec.gamma.loopVaporVolM3;
  const double Mv = sat.rhoG * Vvap;
  double Ceff = state.m * sat.cpF + Mv * sat.cpG;
  if (bindings.gammaOn) Ceff += bindings.spec.gamma.evapWallJK;
  const double denomB = 1 - sat.rhoG / state.rhoMix;
  const double D = sat.hfg * Vvap * dRhoG / denomB + Ceff * dTsatDp;
  if (!(denomB > 0) || !std::isfinite(D) || !(D > 0)) {
    code = "TRANSIENT_POOL_RANGE";
    err = "transient: the pool update is ill-conditioned at P = " + std::to_string(state.P) +
          " Pa (near-critical saturation properties?) — march aborted; the partial series "
          "up to t = " + std::to_string(tS) + " s is returned.";
    return false;
  }
  // D-E9β-4 stabilization (implementation note): the DOMINANT feedback — the plate duty's
  // first-order response to the T_sat move, dQ̄/dP ≈ −G_eff·(dT_sat/dP) with G_eff = Σ h·A
  // over the current Robin set — is treated SEMI-IMPLICITLY (backward over the schedule step):
  //   Ṗ = Q_net / (D + dt·G_eff·dT_sat/dP)
  // Unconditionally stabilizing for that mode (the pure-explicit form oscillates and
  // diverges into the fail-closed aborts whenever dtMax exceeds the pool's relaxation constant
  // (small stiff pools). Deterministic pure arithmetic; at equilibrium the term is inert
  // (Q_net → 0). A hard slew clamp |ΔP| ≤ 0.1·P per schedule step backs it as a
  // deterministic trust region (engagements are COUNTED and badged
  // TRANSIENT_POOL_SLEW_LIMITED — F-5; zero engagements on all three flagship proof dumps).
  // F-1 honesty note: on stiff steps (dt ≫ the pool relaxation time ~D/(G_eff·dT_sat/dP))
  // Dimpl runs ~7-10× D, so the update TRACKS the moving quasi-static equilibrium instead
  // of conservatively integrating the imbalance — the measured energy price is the
  // UNCONDITIONAL defect ledger below, badged TRANSIENT_POOL_STABILIZED past 25% of ∫|Q_net|.
  double Geff = 0;
  for (const cc::RobinFace& f : bindings.frozenRobin) Geff += f.h * bindings.faceArea;
  const double Dimpl = D + dtS * Geff * dTsatDp;
  double Pdot = Qnet / Dimpl;
  const double maxStepPa = 0.10 * state.P;
  bool slewClamped = false;
  if (Pdot * dtS > maxStepPa) {
    Pdot = maxStepPa / dtS;
    slewClamped = true;
  } else if (Pdot * dtS < -maxStepPa) {
    Pdot = -maxStepPa / dtS;
    slewClamped = true;
  }
  const double mdot = Vvap * dRhoG * Pdot / denomB;
  const double Pnew = state.P + Pdot * dtS;
  // The mass ledger is exact BY CONSTRUCTION (gate D-E9β-10a): m is maintained as
  // m = m₀ − Σ ṁ·Δτ, so ∫ṁ dt == m₀ − m(t) bitwise, not merely to rounding.
  const double boilOffNew = state.boilOff + mdot * dtS;
  const double mNew = state.m0 - boilOffNew;
  if (!(mNew > 0)) {
    code = "TRANSIENT_POOL_DRYOUT";
    err = "transient: the pool liquid inventory is exhausted at t = " + std::to_string(tS) +
          " s — dry-out / film transition is the γ regime; march aborted, the partial "
          "series is returned.";
    return false;
  }
  if (!(Pnew > bindings.table.P.front()) || !(Pnew < bindings.table.P.back())) {
    code = "TRANSIENT_POOL_RANGE";
    err = "transient: the pool pressure left the saturation table span at t = " +
          std::to_string(tS) + " s (P = " + std::to_string(Pnew) +
          " Pa) — extrapolated properties are refused; rebuild the march with a wider "
          "table span, or the pool excursion is genuinely outside the β model.";
    return false;
  }
  if (Pnew > state.peakP) state.peakP = Pnew;
  // F-1 (β+γ review, MAJOR — was γ-gated): the energy-conservation ledger — reservoir
  // shares per the scheme's own linearized accounting at the ACTUAL Ṗ taken — is computed
  // UNCONDITIONALLY on dynamic marches. The defect is dominated by the semi-implicit
  // DENOMINATOR (Dimpl ≈ 7-10× D on stiff steps), NOT the slew clamp (zero engagements
  // on all three flagship proof dumps): where dt runs long against the pool relaxation
  // time the update tracks the moving quasi-static equilibrium instead of conservatively
  // integrating the imbalance. Honesty readout, → 0 at equilibrium; write-only
  // accumulators, no march byte moves. The wall share exists only under γ (the march's
  // C_eff gains evapWallJK only there — the ledger mirrors the march's own closure).
  {
    const double dP = Pnew - state.P;
    const double wallJK = bindings.gammaOn ? bindings.spec.gamma.evapWallJK : 0.0;
    const double dLat = mdot * dtS * sat.hfg;
    const double dSens = (state.m * sat.cpF + Mv * sat.cpG) * dTsatDp * dP;
    const double dWall = wallJK * dTsatDp * dP;
    state.ledLatentJ += dLat;
    state.ledPoolSensJ += dSens;
    state.ledWallSensJ += dWall;
    state.ledDefectJ += Qnet * dtS - (dLat + dSens + dWall);
    state.ledAbsNetJ += std::abs(Qnet) * dtS;
  }
  if (std::isfinite(state.capacity) && Qpool > state.capacity) {
    if (!state.exceededEnterS.has_value()) state.exceededEnterS = tS - dtS;
    state.exceededDurS += dtS;
    if (!state.exceededBadged) {
      state.exceededBadged = true;
      bindings.warnings.push_back(
          W("TRANSIENT_POOL_RISING", WarningSeverity::Warning,
            "transient: the pool duty exceeds the loop capacity (stage-1 x = " +
                std::to_string(state.capacity) +
                " W) — no equilibrium exists at any pool state, so the pool pressure MUST "
                "rise while the overload lasts. The transient headroom is physical (that is "
                "why a spike above steady capacity can hold); see the capacity-exceeded "
                "duration readout."));
    }
  }
  state.nSteps++;
  if (slewClamped) state.nSlewClamped++;  // F-5: activation is disclosed, never silent
  state.boilOff = boilOffNew;
  state.P = Pnew;
  state.m = mNew;
  state.lastStepQpool = Qpool;
  if (bindings.gammaOn) {
    // The held quasi-static target drives both lag states on EVERY schedule step. A target
    // sampled at this step's end is causal input for future steps. Zero tau takes assignment
    // branches, never limit arithmetic (the exact beta tie-back).
    state.gLag1 = bindings.spec.gamma.tauPulldownS > 0
                      ? state.gQs + (state.gLag1 - state.gQs) *
                                        std::exp(-dtS / bindings.spec.gamma.tauPulldownS)
                      : state.gQs;
    state.gLag2 = bindings.spec.gamma.tauCondenserS > 0
                      ? state.gLag1 + (state.gLag2 - state.gLag1) *
                                            std::exp(-dtS / bindings.spec.gamma.tauCondenserS)
                      : state.gLag1;
    state.Qpump = state.gLag2;
  }

  // K throttles ONLY this expensive quasi-static cycle refresh. Pressure/inventory, lag,
  // level, regime, and Robin work advances at every schedule node.
  if (refreshCycle && bindings.dynamics != nullptr && bindings.dynamics->cycleEval) {
    const PoolCycleEval ev = bindings.dynamics->cycleEval(
        state.P, state.Qpump > 0 ? state.Qpump : std::max(0.0, bindings.seedAppliedW));
    const double qs = ev.ok ? ev.QevapW : 0.0;
    state.mdotLoop = ev.ok ? ev.mdotKgS : 0.0;
    if (bindings.gammaOn) {
      state.gQs = qs;
      // Algebraic stages consume the new sample immediately for the next interval. In
      // particular, two zero taus remain bit-for-bit identical to beta's direct assignment.
      if (!(bindings.spec.gamma.tauPulldownS > 0)) state.gLag1 = state.gQs;
      if (!(bindings.spec.gamma.tauCondenserS > 0)) state.gLag2 = state.gLag1;
      state.Qpump = state.gLag2;
    } else {
      state.Qpump = qs;
    }
  }
  const SatSample satNew = state.interp->at(state.P);
  state.Tsat = satNew.Tdew;
  state.cooperK = cooperPoolH(state.P / bindings.table.Pcrit, state.geom.molarG, 1);
  const double xChar = characteristicQuality(state.lastStepQpool, state.mdotLoop, satNew.hfg);
  state.rhoMix =
      mixtureDensity(ziviVoidFraction(xChar, satNew.rhoG, satNew.rhoF), satNew.rhoF, satNew.rhoG);
  state.level = levelFromMass(state.geom.profile, state.rhoMix, state.m);
  if (bindings.gammaOn) {
    // Re-derive the boiling curve and evaluate regime transitions at EVERY schedule-step
    // endpoint, then record the post-flip state for arbitrary-keyframe replay.
    bindings.gammaCurve =
        gammaBoilingCurveAt(state.P, bindings.table.Pcrit, state.geom.molarG, satNew);
    double filmFrac = 0.0;
    bindings.frozenRobin = rebuildPoolRobinGamma(
        bindings.grid, bindings.wettedFaces, state.geom, state.level, state.Tsat,
        bindings.gammaCurve, field, bindings.faceRegime, /*evalFlips=*/true,
        bindings.spec.gamma.rewetFraction, filmFrac);
    state.gFilmFrac = filmFrac;
    bindings.result.gammaRegime.push_back({s, bindings.faceRegime});
  } else {
    bindings.frozenRobin = rebuildPoolRobin(bindings.grid, bindings.wettedFaces, state.geom,
                                            state.level, state.Tsat, state.cooperK, field);
  }
  if (bindings.chfEvaluable) {
    const double qchf = zuberCHF(satNew.rhoF, satNew.rhoG, satNew.hfg, satNew.sigma);
    if (std::isfinite(qchf) && qchf > 0) bindings.qCHF = qchf;
  }
  bindings.fluidReference = state.Tsat;  // final decoration reads the synchronized end state
  return true;
}

}  // namespace transient_detail

// --------------------------------------------------------------------------------------------
// E9/γ boiling curve (D-E9γ-2) — pure, deterministic. g = 9.81 (the house constant, the
// zuberCHF spelling). Citations (research-grade, EXPERIMENTAL-badged end to end):
//   - Zuber 1959: flat-plate CHF (the existing β anchor, re-derived per schedule step).
//   - Berenson, J. Heat Transfer 83:351 (1961): minimum film-boiling flux q_min and the
//     minimum-film-boiling (Leidenfrost) superheat ΔT_MFB; the film branch is the
//     Bromley/Berenson h ∝ ΔT^(−1/4) scaling ANCHORED at the MFB point (a documented simpler
//     bound: C⁰ at the junction, no vapor-film length scale needed).
//   - Incropera & DeWitt, Fundamentals of Heat and Mass Transfer §10.4: the classical
//     boiling-curve construction (nucleate → CHF → transition → MFB → film).
//   - Witte & Lienhard, Int. J. Heat Mass Transfer 25:771 (1982): transition-boiling
//     hysteresis — the rationale for the re-wet deadband below the CHF-point superheat.
// --------------------------------------------------------------------------------------------

GammaBoilingCurve gammaBoilingCurveAt(double P, double Pcrit, double molarGramsPerMol,
                                      const SatSample& sat) {
  GammaBoilingCurve c;
  constexpr double g = 9.81;
  c.cooperK = cooperPoolH(P / Pcrit, molarGramsPerMol, 1);
  c.qCHF = zuberCHF(sat.rhoF, sat.rhoG, sat.hfg, sat.sigma);
  c.dTchf = std::pow(c.qCHF, 0.33) / c.cooperK;
  const double drho = sat.rhoF - sat.rhoG;
  const double rhoSum = sat.rhoF + sat.rhoG;
  // Berenson q_min = 0.09·ρg·hfg·[σ·g·(ρf−ρg)/(ρf+ρg)²]^(1/4).
  c.qMin = 0.09 * sat.rhoG * sat.hfg * std::pow(sat.sigma * g * drho / (rhoSum * rhoSum), 0.25);
  // Berenson ΔT_MFB = 0.127·(ρg·hfg/kg)·[g(ρf−ρg)/(ρf+ρg)]^(2/3)·[σ/(g(ρf−ρg))]^(1/2)·
  // [μg/(g(ρf−ρg))]^(1/3) — dimensionally K; every input carried by SatSample.
  const double gd = g * drho;
  const double dTmfb = 0.127 * (sat.rhoG * sat.hfg / sat.kG) *
                       std::pow(gd / rhoSum, 2.0 / 3.0) * std::sqrt(sat.sigma / gd) *
                       std::pow(sat.muG / gd, 1.0 / 3.0);
  // Well-formedness guard (documented): the transition branch needs ΔT_MFB > ΔT_CHF.
  c.dTmfb = dTmfb > 1.05 * c.dTchf ? dTmfb : 1.05 * c.dTchf;
  return c;
}

double gammaPostChfFlux(const GammaBoilingCurve& c, double dT) {
  if (!(dT > 0)) return 0.0;
  if (dT >= c.dTmfb) return c.qMin * std::pow(dT / c.dTmfb, 0.75);  // FILM branch
  if (dT > c.dTchf) {
    // TRANSITION branch: the log-log line (ΔT_CHF, q_CHF) → (ΔT_MFB, q_min).
    const double f =
        (std::log(dT) - std::log(c.dTchf)) / (std::log(c.dTmfb) - std::log(c.dTchf));
    return std::exp(std::log(c.qCHF) + f * (std::log(c.qMin) - std::log(c.qCHF)));
  }
  // Deadband continuation (only reachable inside the re-wet hysteresis band): constant h at
  // the CHF-point value — C⁰ with the transition branch at ΔT_CHF.
  return (c.qCHF / c.dTchf) * dT;
}

}  // namespace cryo::plate
