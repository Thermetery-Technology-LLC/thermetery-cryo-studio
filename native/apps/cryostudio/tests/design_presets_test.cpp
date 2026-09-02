// ============================================================================================
// design_presets_test.cpp — E7δ parametric plate design presets (mirror of
// src/domain/plate/designPresets.test.ts + the plateSlice loadPlateDesignPreset test).
// Void-classification invariant (D-E7-18 / F10), preset seeding, and the dry-ice end-to-end
// natural-convection solve (COOLPROP-free — the IPA liquid table is hardcoded).
// ============================================================================================
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/plate/channels/jetChf.hpp"   // E12β A-2 predicates + the fitted-database bands
#include "cryo/plate/channels/label.hpp"
#include "cryo/plate/design_lower.hpp"      // kSampleMeshName (the pool presets' sentinel mesh)
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/voxelize.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace ca = cryo::app;

namespace {

int countCells(const std::vector<uint8_t>& cls, uint8_t value) {
  int n = 0;
  for (uint8_t c : cls) {
    if (c == value) ++n;
  }
  return n;
}

void testRegistry() {
  const std::vector<ca::PlateDesignPreset>& presets = ca::plateDesignPresets();
  ct::check(presets.size() == 9, "nine design presets ship");
  if (presets.size() < 9) return;
  ct::check(presets[0].id == "ln2-pot" && presets[0].name == "LN2 pot", "LN2 pot preset");
  ct::check(presets[1].id == "dry-ice-pot" && presets[1].name == "Dry-ice bath",
            "dry-ice pot preset");
  ct::check(presets[2].id == "waterblock" && presets[2].name == "Waterblock" &&
                presets[2].wettedMode == cryo::WettedMode::InternalChannels,
            "waterblock preset (E7β)");
  // E7 mode-showcase presets (this lane). Names are byte-identical to designPresets.ts (the sCO₂
  // name carries U+2082 subscript two); ids mirror the web registry.
  ct::check(presets[3].id == "novec-immersion" && presets[3].name == "Novec immersion" &&
                presets[3].wettedMode == cryo::WettedMode::Bath &&
                presets[3].bathFluid == "Novec649" &&
                presets[3].bathLoop == cryo::BathLoop::Closed,
            "novec-immersion preset (closed-loop nucleatePool Novec 649)");
  ct::check(presets[4].id == "water-vacuum-bath" && presets[4].name == "Water vacuum bath" &&
                presets[4].bathFluid == "Water" && presets[4].bathPressure == 5000 &&
                presets[4].bathLoop == cryo::BathLoop::Open,
            "water-vacuum-bath preset (sub-atmospheric water pool)");
  ct::check(presets[5].id == "tec-cold-plate" && presets[5].name == "TEC cold plate" &&
                presets[5].bathFamily == cryo::BathFamily::NaturalConvection &&
                presets[5].load.sources.size() == 1 && presets[5].load.sources[0].tec.has_value(),
            "tec-cold-plate preset (TEC over an IPA natural-convection bath)");
  ct::check(presets[6].id == "sco2-block" &&
                presets[6].name == "Supercritical CO₂ block (EXPERIMENTAL)" &&
                presets[6].wettedMode == cryo::WettedMode::InternalChannels &&
                presets[6].chPhase == cryo::ChannelPhase::Supercritical &&
                presets[6].chInletPressure == 8e6,
            "sco2-block preset (supercritical R744 waterblock)");

  // E12β flooded-pool pair (the jet UI arc). The two entries are the SAME rig and differ in
  // exactly one field — the jet array — so the pins below assert that sameness explicitly: the
  // die, the pool and the level keys are compared BETWEEN the two presets, not just to literals.
  ct::check(presets[7].id == "thermetery-2hp-404a-14900k" &&
                presets[7].name == "2hp single-stage 404A + 14900K die" &&
                presets[7].wettedMode == cryo::WettedMode::FloodedPool &&
                presets[7].meshName == cp::kSampleMeshName && !presets[7].jet.has_value(),
            "2hp/404A pool preset (jet-less, on the sentinel sample-plate mesh)");
  ct::check(presets[8].id == "thermetery-2hp-404a-14900k-jet" &&
                presets[8].name == "2hp single-stage 404A + 14900K die (jet array)" &&
                presets[8].wettedMode == cryo::WettedMode::FloodedPool &&
                presets[8].meshName == cp::kSampleMeshName && presets[8].jet.has_value(),
            "2hp/404A pool preset — jet variant");
  // The 14900K die: CENTRED 12 × 24 mm on the 60 × 60 mm plate at 253 W (PL2/MTP), labeled "die"
  // like every other shipped preset (the label the solve-for designation and the transient
  // profile bindings key on).
  for (const std::size_t i : {std::size_t{7}, std::size_t{8}}) {
    const ca::PlateDesignPreset& p = presets[i];
    ct::check(p.load.sources.size() == 1, p.id + ": exactly one heat source");
    if (p.load.sources.size() != 1) continue;
    const cryo::HeatSourceRect& die = p.load.sources[0];
    ct::check(die.w == 0.012 && die.d == 0.024 && die.power == 253 &&
                  die.label == std::optional<std::string>("die"),
              p.id + ": 12 × 24 mm 14900K die at 253 W");
    ct::check(die.x == (0.06 - 0.012) / 2 && die.y == (0.06 - 0.024) / 2,
              p.id + ": the die is CENTRED on the 60 × 60 mm plate");
    ct::check(p.poolRefrigerant == "R404A" && p.poolPressure == 1.2e5 && p.floodLevel == 1.0 &&
                  p.floodVaporH == 40,
              p.id + ": R404A pool at 1.2 bar, fully flooded, vapor-space h 40");
  }
  const cryo::HeatSourceRect& dieA = presets[7].load.sources[0];
  const cryo::HeatSourceRect& dieB = presets[8].load.sources[0];
  ct::check(dieA.x == dieB.x && dieA.y == dieB.y && dieA.w == dieB.w && dieA.d == dieB.d &&
                dieA.power == dieB.power && dieA.label == dieB.label &&
                presets[7].poolRefrigerant == presets[8].poolRefrigerant &&
                presets[7].poolPressure == presets[8].poolPressure &&
                presets[7].floodLevel == presets[8].floodLevel &&
                presets[7].floodVaporH == presets[8].floodVaporH &&
                presets[7].meshName == presets[8].meshName &&
                presets[7].material.k == presets[8].material.k,
            "the pool pair differs in EXACTLY one thing: the jet array");

  // LN2 pot reproduces the α-golden rim seal exactly.
  const cryo::PortRegion seal = ca::bathPotSeal(0.04, 0.04, 0.024, 0.006);
  const cryo::PortBox* box = std::get_if<cryo::PortBox>(&seal);
  ct::check(box != nullptr &&
                box->min == std::array<double, 3>{0.006, 0.006, 0.0225} &&
                box->max == std::array<double, 3>{0.034, 0.034, 0.05},
            "LN2 pot seal == α golden");
}

// F10: a wrong seal would leave 0 cavities (cavity floods to VOID_OUTSIDE) or >1 — either fails
// loudly here, before any solve. VOID_OUTSIDE=1, VOID_INTERNAL=2 (label.hpp).
void testVoidInvariant() {
  for (const ca::PlateDesignPreset& p : ca::plateDesignPresets()) {
    // Bath pots only — the waterblock (internalChannels) has its own F10 invariant
    // (testWaterblockInvariant); it is an open slab, so it legitimately carries exterior void.
    if (p.wettedMode != cryo::WettedMode::Bath) continue;
    // Only the SUPPORTED voxel range (dx ≤ 2 mm; default 1 mm). dx ≳ 2.5 mm is a genuine
    // discretization knife-edge where the seal classification leaks (both pots fail at
    // {2.5, 2.9, 3.0} mm) — documented on bathPotSeal (ui F6); coarser voxels degrade loudly via
    // BATH_NO_INTERIOR_VOID rather than being asserted here.
    for (double vs : {0.001, 0.002}) {
      const cryo::TriangleMesh mesh =
          cp::generateBathPotMesh(p.px, p.py, p.pz, p.wall, p.floor);
      const cp::VoxelizeOutcome vox = cp::voxelize(mesh, vs);
      ct::check(vox.ok, p.id + " voxelizes");
      if (!vox.ok) continue;
      const cryo::PortRegion seal = ca::bathPotSeal(p.px, p.py, p.pz, p.wall);
      const std::vector<uint8_t> cls = cp::classifyVoidsSealed(vox.grid, seal, seal);
      const cp::LabelComponentsResult lc = cp::labelComponents(vox.grid, cls);
      ct::check(lc.count == 1, p.id + " exactly one enclosed cavity",
                "count=" + std::to_string(lc.count) + " @ " + std::to_string(vs));
      ct::check(countCells(cls, 2) > 0, p.id + " interior cells present");
      ct::check(countCells(cls, 1) == 0, p.id + " no reachable exterior void");
    }
  }
}

void testSeeding() {
  ca::AppState st;
  const std::uint64_t before = st.plateInputRevision;
  st.loadPlateDesignPreset("ln2-pot");
  ct::check(st.plate.mesh != nullptr, "LN2 pot seeds a mesh");
  ct::check(st.plate.meshName == std::optional<std::string>("LN2 pot (procedural)"),
            "LN2 pot mesh name");
  ct::check(st.plate.wettedMode == cryo::WettedMode::Bath, "LN2 pot wetted mode bath");
  ct::check(st.plate.material.k == 390, "LN2 pot copper material");
  ct::check(st.plate.channels.bathFamily == cryo::BathFamily::NucleatePool, "LN2 pot family");
  ct::check(st.plate.channels.bathFluid == "Nitrogen", "LN2 pot fluid");
  ct::check(st.plate.channels.bathPouredBasis == "mass", "LN2 pot poured basis");
  ct::check(st.plate.channels.bathSeal.has_value(), "LN2 pot seal set");
  ct::check(st.plateInputRevision == before + 1, "LN2 pot one revision bump");

  const std::optional<cryo::BathSpec> bath = st.effectiveBathSpec();
  ct::check(bath.has_value() && bath->family == cryo::BathFamily::NucleatePool &&
                bath->fluid == "Nitrogen" && bath->pressure.has_value() &&
                *bath->pressure == 101325 && bath->poured.massKg.has_value() &&
                *bath->poured.massKg == 0.006,
            "LN2 pot re-derives a runnable nucleatePool bath spec");

  ca::AppState st2;
  st2.loadPlateDesignPreset("dry-ice-pot");
  const std::optional<cryo::BathSpec> dry = st2.effectiveBathSpec();
  ct::check(dry.has_value() && dry->family == cryo::BathFamily::NaturalConvection &&
                dry->fluid == "IPA" && dry->bathTemp.has_value() && *dry->bathTemp == 194.7 &&
                dry->poured.volumeM3.has_value() && *dry->poured.volumeM3 == 1.5e-5,
            "dry-ice pot re-derives a naturalConvection volume-poured bath spec");

  ca::AppState st3;
  const std::uint64_t rev3 = st3.plateInputRevision;
  st3.loadPlateDesignPreset("nope");
  ct::check(st3.plateInputRevision == rev3 &&
                st3.plate.wettedMode == cryo::WettedMode::InternalChannels,
            "unknown preset id is a no-op");
}

// regress#1 / ui F5: the LN2 preset builds its mesh with generateBathPotMesh(0.04,0.04,0.024,
// 0.006,0.006); the `plate-bath-ln2-pot` golden builds ITS mesh with the byte-frozen
// generateBathPot(). The "the LN2 preset solve IS the golden" coverage argument holds only while
// the two are byte-identical — pin it so a future generateBathPotMesh edit that leaves
// generateBathPot untouched breaks loudly (mirror of the web meshEq pin). A TriangleMesh is only
// its positions (types.hpp), so vector equality is a full mesh hash.
void testMeshPin() {
  const cryo::TriangleMesh viaParams = cp::generateBathPotMesh(0.04, 0.04, 0.024, 0.006, 0.006);
  const cryo::TriangleMesh frozen = cp::generateBathPot();
  ct::check(viaParams.positions == frozen.positions,
            "generateBathPotMesh(LN2 params) is byte-identical to the frozen generateBathPot()",
            "params=" + std::to_string(viaParams.positions.size()) +
                " frozen=" + std::to_string(frozen.positions.size()));

  // …and the SHIPPED LN2 preset (its registered px/py/pz/wall/floor) rebuilds that same mesh.
  const std::vector<ca::PlateDesignPreset>& presets = ca::plateDesignPresets();
  if (presets.empty()) return;
  const ca::PlateDesignPreset& ln2 = presets[0];
  ct::check(cp::generateBathPotMesh(ln2.px, ln2.py, ln2.pz, ln2.wall, ln2.floor).positions ==
                frozen.positions,
            "shipped LN2 preset mesh == golden generator");
}

void testDryIceSolve() {
  const std::vector<ca::PlateDesignPreset>& presets = ca::plateDesignPresets();
  if (presets.size() < 2) return;
  const ca::PlateDesignPreset& p = presets[1];
  cryo::PlateSimInput in;
  in.mesh = cp::generateBathPotMesh(p.px, p.py, p.pz, p.wall, p.floor);
  in.voxelSize = 0.002;
  in.material = p.material;
  in.hCoolant = 0;
  in.Tcoolant = p.bathTemp;
  in.wettedMode = cryo::WettedMode::Bath;
  in.load = p.load;
  cryo::BathSpec b;
  b.family = cryo::BathFamily::NaturalConvection;
  b.fluid = p.bathFluid;
  b.bathTemp = p.bathTemp;
  b.poured.volumeM3 = p.bathPouredValue;
  b.seal = ca::bathPotSeal(p.px, p.py, p.pz, p.wall);
  in.bath = b;

  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok, "dry-ice pot preset solves", r.error.value_or(""));
  ct::check(r.bath.has_value(), "dry-ice pot bath result present");
  if (r.bath.has_value()) {
    ct::check(r.bath->family == cryo::BathFamily::NaturalConvection, "dry-ice naturalConvection");
    ct::check(r.bath->Tbath.has_value() && *r.bath->Tbath == 194.7, "dry-ice bath temperature");
    ct::check(!r.bath->boiloffLh.has_value(), "dry-ice does not boil off");
    // ui F4 / regress#4: an EXACT interior-face-count assertion (the α face-count style), not the
    // old `< 0.01` ceiling that carried ~3× headroom. The dry-ice pot wets exactly 864 interior
    // faces at dx = 2 mm (submergedArea = 864·dx² = 0.003456 m²). A wetted-set regression — the
    // D-E7-18 exterior-wetting blocker, ~2× area — changes this count and fails loudly here.
    const double dx = 0.002;
    const long faces = std::lround(r.bath->submergedArea / (dx * dx));
    ct::check(faces == 864, "dry-ice exact interior-face-count (864 @ dx=2mm)",
              "faces=" + std::to_string(faces) + " area=" + std::to_string(r.bath->submergedArea));
    ct::check(r.bath->submergedArea == 0.003456, "dry-ice submerged area byte-exact",
              "area=" + std::to_string(r.bath->submergedArea));
    ct::check(r.Tmax > 194.7, "dry-ice die runs above the bath");
    // SMOKE ONLY (not the wetting gate): poolDuty ≈ ΣQ_die is the steady-state energy-closure
    // identity (Q_liq = die load for ANY wetted set — Gate α physics#6 flags it circular). The
    // face-count assertion above is the wetted-set gate; this just checks the solve converged.
    ct::check(std::abs(r.bath->poolDuty - 30) < 3, "SMOKE: dry-ice pool duty energy closure",
              "poolDuty=" + std::to_string(r.bath->poolDuty));
  }
}

// E7β waterblock (Q-E7-3 v1): F10 ported-channel invariant — the two PortRegions seal the enclosed
// channel so it classifies VOID_INTERNAL (exactly one cavity). A missing/broken port would flood the
// channel to VOID_OUTSIDE (0 cavities), failing loudly before any solve.
void testWaterblockInvariant() {
  // Covers every internalChannels preset (the E7β waterblock AND the E7ζ sco2-block, which shares
  // the same ported-channel geometry) — each must classify EXACTLY one enclosed VOID_INTERNAL
  // channel with the two ports as seals.
  for (const ca::PlateDesignPreset& wb : ca::plateDesignPresets()) {
    if (wb.wettedMode != cryo::WettedMode::InternalChannels) continue;
    for (const double vs : {0.001, 0.002}) {
      const cryo::TriangleMesh mesh = cp::generateWaterblockMesh(
          wb.wbX, wb.wbY, wb.wbZ, wb.wbChW, wb.wbChX0, wb.wbChX1, wb.wbChZ0, wb.wbChZ1);
      const cp::VoxelizeOutcome vox = cp::voxelize(mesh, vs);
      ct::check(vox.ok, wb.id + " voxelizes");
      if (!vox.ok) continue;
      const std::vector<uint8_t> cls = cp::classifyVoidsSealed(vox.grid, wb.chInlet, wb.chOutlet);
      const cp::LabelComponentsResult lc = cp::labelComponents(vox.grid, cls);
      ct::check(lc.count == 1, wb.id + " exactly one ported channel cavity",
                "count=" + std::to_string(lc.count));
      ct::check(countCells(cls, 2) > 0, wb.id + " channel interior cells present");
    }
  }
}

void testWaterblockSeeding() {
  ca::AppState st;
  const std::uint64_t before = st.plateInputRevision;
  st.loadPlateDesignPreset("waterblock");
  ct::check(st.plate.mesh != nullptr &&
                st.plate.meshName == std::optional<std::string>("Waterblock (procedural)"),
            "waterblock seeds its mesh");
  ct::check(st.plate.wettedMode == cryo::WettedMode::InternalChannels, "waterblock wetted mode");
  ct::check(st.plate.channels.enabled && st.plate.channels.phase == cryo::ChannelPhase::SinglePhase &&
                st.plate.channels.inletTemperature == 300 && st.plate.channels.mdotManual == 0.02 &&
                st.plate.channels.inlet.has_value() && st.plate.channels.outlet.has_value(),
            "waterblock seeds the single-phase channel keys + ports");
  ct::check(st.plateInputRevision == before + 1, "waterblock one revision bump");
  // The store re-derives a fixed-Water single-phase ChannelFlowSpec.
  const std::optional<cryo::ChannelFlowSpec> spec = st.effectiveChannelSpec();
  ct::check(spec.has_value() && spec->refrigerant == "Water" && spec->phase.has_value() &&
                *spec->phase == cryo::ChannelPhase::SinglePhase &&
                spec->inletTemperature.has_value() && *spec->inletTemperature == 300,
            "waterblock re-derives a single-phase Water channel spec");
}

void testWaterblockMeshPin() {
  const std::vector<ca::PlateDesignPreset>& presets = ca::plateDesignPresets();
  if (presets.size() < 3) return;
  const ca::PlateDesignPreset& wb = presets[2];
  const cryo::TriangleMesh viaParams = cp::generateWaterblockMesh(0.06, 0.02, 0.008, 0.005, 0.002,
                                                                  0.058, 0.002, 0.006);
  const cryo::TriangleMesh shipped = cp::generateWaterblockMesh(
      wb.wbX, wb.wbY, wb.wbZ, wb.wbChW, wb.wbChX0, wb.wbChX1, wb.wbChZ0, wb.wbChZ1);
  ct::check(viaParams.positions == shipped.positions,
            "shipped waterblock preset mesh == generateWaterblockMesh(its params)");
}

// A CoolProp-free synthetic constant-cp Water LiquidPropTable over [300, 312] K (the sp-golden
// operating band shape), so the T↔h map is exact and the mixed exit T is analytically pinned.
cryo::LiquidPropTable syntheticWaterTable() {
  cryo::LiquidPropTable t;
  t.fluid = "Water";
  t.pressure = 2e5;
  t.Tsat = 372.76;  // Tsat(2 bar) ≈ 393 K in reality; a high value keeps the block sub-boiling
  const int n = 8;
  const double Tlo = 300, Thi = 312;
  for (int i = 0; i < n; ++i) {
    const double Ti = Tlo + (Thi - Tlo) * i / (n - 1);
    t.T.push_back(Ti);
    t.h.push_back(4180.0 * (Ti - 300.0));  // h(inlet) = 0 at Tlo = 300
    t.rho.push_back(1000.0);
    t.mu.push_back(1e-3);
    t.k.push_back(0.6);
    t.cp.push_back(4180.0);
  }
  return t;
}

// E7β waterblock fresh single-phase solve (Q-E7-3): loads → sp solve → sensible sub-boiling ΔT.
// mixed exit T = inlet + Q/(ṁ·cp) is geometry-independent, so it tracks the sp-golden physics.
void testWaterblockSolve() {
  const std::vector<ca::PlateDesignPreset>& presets = ca::plateDesignPresets();
  if (presets.size() < 3) return;
  const ca::PlateDesignPreset& wb = presets[2];
  const cryo::LiquidPropTable table = syntheticWaterTable();

  cryo::PlateSimInput in;
  in.mesh = cp::generateWaterblockMesh(wb.wbX, wb.wbY, wb.wbZ, wb.wbChW, wb.wbChX0, wb.wbChX1,
                                       wb.wbChZ0, wb.wbChZ1);
  in.voxelSize = 0.002;
  in.material = wb.material;
  in.hCoolant = 5000;  // exterior uniform-h BC; the channel carries the duty
  in.Tcoolant = wb.chInletTemperature;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.load = wb.load;
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "Water";
  spec.mdotTotal = wb.chMdot;
  spec.inletPressure = wb.chInletPressure;
  spec.inletEnthalpy = table.h[0];  // = h(inletTemperature), the low knot
  spec.phase = cryo::ChannelPhase::SinglePhase;
  spec.inletTemperature = wb.chInletTemperature;
  spec.inlet = wb.chInlet;
  spec.outlet = wb.chOutlet;
  in.channels = spec;

  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt, nullptr, {}, table);
  ct::check(r.ok, "waterblock preset solves single-phase", r.error.value_or(""));
  ct::check(r.channels.has_value(), "waterblock channels result present");
  if (r.channels.has_value()) {
    ct::check(r.channels->phase.has_value() &&
                  *r.channels->phase == cryo::ChannelPhase::SinglePhase,
              "waterblock channels are single-phase");
    // mixed exit T = 300 + 200/(0.02·4180) = 302.39 K (the sp-golden physics, geometry-independent).
    const double analytic = 300.0 + wb.load.sources[0].power / (wb.chMdot * 4180.0);
    ct::check(r.channels->mixedExitTemperature.has_value() &&
                  std::abs(*r.channels->mixedExitTemperature - analytic) < 0.5,
              "waterblock mixed exit T tracks inlet + Q/(mdot·cp)",
              "mixedExitT=" + std::to_string(r.channels->mixedExitTemperature.value_or(0.0)));
    ct::check(r.Tmax > 300.0, "waterblock die runs above the coolant inlet");
  }
  // No boiling: the synthetic Tsat is well above the block temperatures.
  bool boiled = false;
  for (const cryo::SimWarning& w : r.warnings) if (w.code == "SP_BOILING_ONSET") boiled = true;
  ct::check(!boiled, "waterblock stays single-phase (no SP_BOILING_ONSET)");
}

// regress#3: the F10 void-classification invariant is enforced in the LOAD path (before any solve).
// At the default 1 mm voxel every shipped preset classifies exactly one enclosed cavity → clean load
// (no result). At a coarse, unsupported voxel the pots leak the seal (exterior void reachable at
// dx ≳ 2.5 mm) → loadPlateDesignPreset must refuse LOUDLY with a failed result rather than silently
// seeding a wrong wetted set. Mirror of the web plateSlice regress#3 test.
void testLoadPathVoidGuard() {
  // Default (supported) voxel → clean load, no failed result.
  ca::AppState ok;
  ok.loadPlateDesignPreset("ln2-pot");
  ct::check(ok.plate.mesh != nullptr, "guard: ln2-pot seeds a mesh at 1 mm");
  ct::check(!ok.plate.result || ok.plate.result->ok,
            "guard: supported voxel loads with no failed result (F10 holds)");

  // Coarse, unsupported voxel → the pot seal leaks; the load must refuse loudly.
  ca::AppState bad;
  bad.plate.voxelSize = 0.003;  // documented failure band (bathPotSeal): the seal leaks here
  bad.loadPlateDesignPreset("ln2-pot");
  ct::check(bad.plate.result != nullptr && !bad.plate.result->ok,
            "guard: unsupported voxel refuses loudly with a failed result (regress#3)");
  ct::check(bad.plate.result &&
                bad.plate.result->error.value_or("").find(
                    "does not classify exactly one enclosed cavity") != std::string::npos,
            "guard: the failed result carries the F10 load-path message");
}

// E7 mode-showcase presets: the store re-derives the runtime specs from the seeded channels-UI
// keys (mirror of designPresets.test.ts "registry + config"). CoolProp-free — spec assembly only.
void testShowcasePresetSeeding() {
  // novec-immersion: closed-loop nucleatePool Novec 649 → a closed-loop bath spec.
  ca::AppState st;
  st.loadPlateDesignPreset("novec-immersion");
  ct::check(st.plate.channels.bathLoop == cryo::BathLoop::Closed, "novec seeds bathLoop=Closed");
  const std::optional<cryo::BathSpec> nb = st.effectiveBathSpec();
  ct::check(nb.has_value() && nb->fluid == "Novec649" && nb->loop.has_value() &&
                *nb->loop == cryo::BathLoop::Closed && nb->pressure.has_value() &&
                *nb->pressure == 101325 && nb->poured.massKg.has_value() &&
                *nb->poured.massKg == 0.012,
            "novec re-derives a closed-loop nucleatePool Novec 649 bath spec");

  // Determinism guard (mirror of the web test): novec-closed → water-vac-open must reset bathLoop.
  st.loadPlateDesignPreset("water-vacuum-bath");
  ct::check(st.plate.channels.bathLoop == cryo::BathLoop::Open,
            "loading an open-loop preset after a closed one resets bathLoop to Open");
  const std::optional<cryo::BathSpec> wv = st.effectiveBathSpec();
  ct::check(wv.has_value() && wv->fluid == "Water" && !wv->loop.has_value() &&
                wv->pressure.has_value() && *wv->pressure == 5000,
            "water-vac re-derives an open-loop nucleatePool Water bath spec at 5 kPa");

  // tec-cold-plate: the TEC rides the die load; the bath is naturalConvection IPA.
  ca::AppState tec;
  tec.loadPlateDesignPreset("tec-cold-plate");
  ct::check(tec.plate.load.sources.size() == 1 && tec.plate.load.sources[0].tec.has_value() &&
                tec.plate.load.sources[0].tec->current == 2 &&
                tec.plate.load.sources[0].tec->qMax == 57,
            "tec-cold-plate seeds a TEC on the die load");
  const std::optional<cryo::BathSpec> tb = tec.effectiveBathSpec();
  ct::check(tb.has_value() && tb->family == cryo::BathFamily::NaturalConvection &&
                tb->fluid == "IPA",
            "tec-cold-plate re-derives a naturalConvection IPA bath spec");

  // sco2-block: a supercritical channel spec (the derive hardcodes R744).
  ca::AppState sco2;
  sco2.loadPlateDesignPreset("sco2-block");
  ct::check(sco2.plate.channels.phase == cryo::ChannelPhase::Supercritical,
            "sco2 seeds phase=Supercritical");
  const std::optional<cryo::ChannelFlowSpec> cs = sco2.effectiveChannelSpec();
  ct::check(cs.has_value() && cs->refrigerant == "R744" && cs->phase.has_value() &&
                *cs->phase == cryo::ChannelPhase::Supercritical && cs->inletPressure == 8e6,
            "sco2 re-derives a supercritical R744 channel spec");
}

// tec-cold-plate end-to-end (CoolProp-free — naturalConvection/IPA, like testDryIceSolve): the TEC
// stage composes with the bath and lands a stage, proving TEC+bath is a supported composition (no
// TEC_UNSUPPORTED_MODE). The CoolProp-backed presets are proven in solver_thread_test (app path).
void testTecBathSolve() {
  ca::AppState st;
  st.loadPlateDesignPreset("tec-cold-plate");
  st.plate.voxelSize = 0.002;
  const std::optional<cryo::PlateSimInput> in = st.plateInput();
  ct::check(in.has_value(), "tec-cold-plate assembles a plate input");
  if (!in.has_value()) return;
  ct::check(in->bath.has_value() && in->bath->family == cryo::BathFamily::NaturalConvection &&
                in->load.sources.size() == 1 && in->load.sources[0].tec.has_value(),
            "tec-cold-plate input: naturalConvection bath + TEC on the die");
  const cryo::PlateSimResult r = cp::simulatePlate(*in, std::nullopt);
  ct::check(r.ok, "tec-cold-plate solves (TEC over a naturalConvection bath, CoolProp-free)",
            r.error.value_or(""));
  bool unsupported = false;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == "TEC_UNSUPPORTED_MODE") unsupported = true;
  ct::check(!unsupported, "tec-cold-plate: TEC composes with the bath (no TEC_UNSUPPORTED_MODE)");
  ct::check(r.tecStages.has_value() && r.tecStages->size() == 1,
            "tec-cold-plate: exactly one TEC stage lands");
  if (r.tecStages.has_value() && !r.tecStages->empty()) {
    const cryo::TecStageResult& s = (*r.tecStages)[0];
    ct::check(std::abs(s.Qc - 4) < 1e-6, "tec-cold-plate: Qc = die load (4 W)");
    ct::check(s.Tc < s.Th, "tec-cold-plate: the TEC lifts heat (Tc < Th)");
    ct::check(s.Th > 194.7, "tec-cold-plate: hot side above the bath");
  }
}

// E12β — the flooded-pool pair through the SEEDING path (loadPlateDesignPreset → plate state →
// effectiveFloodedSpec). CoolProp-free: everything here is input assembly, and the app-path SOLVE
// with its realized multiplier lives in solver_thread_test (the CoolProp-gated lane).
void testPoolPresetSeeding() {
  ca::AppState st;
  const std::uint64_t before = st.plateInputRevision;
  st.loadPlateDesignPreset("thermetery-2hp-404a-14900k-jet");
  ct::check(st.plate.mesh != nullptr &&
                st.plate.meshName == std::optional<std::string>(cp::kSampleMeshName),
            "pool preset seeds the procedural sample plate under its SENTINEL name");
  ct::check(st.plate.mesh != nullptr &&
                st.plate.mesh->positions == cp::generateSamplePlate().positions,
            "…and that mesh IS generateSamplePlate() byte-for-byte (so design_lower rebuilds it)");
  ct::check(st.plate.wettedMode == cryo::WettedMode::FloodedPool, "pool preset wetted mode");
  ct::check(st.plate.channels.source == ca::ChannelsSource::Manual &&
                st.plate.channels.refrigerantManual == std::optional<std::string>("R404A") &&
                st.plate.channels.inletPressureManual == 1.2e5,
            "pool preset seeds a MANUAL pool source (self-contained: no cycle solve needed)");
  ct::check(st.plate.floodLevel == 1.0 && st.plate.floodVaporH == 40,
            "pool preset seeds the fully flooded level + vapor-space h");
  ct::check(st.plateInputRevision == before + 1, "pool preset one revision bump");
  // The load-path F10 void guard must NOT fire on a pool preset (it is a SEALED-CAVITY invariant
  // and a pool has no sealed cavity — the sample plate's five bores would fail it).
  ct::check(st.plate.result == nullptr, "pool preset load does not trip the sealed-cavity guard");

  // The jet lowers onto the runtime pool spec, VERBATIM.
  const std::optional<cryo::FloodedPoolSpec> pool = st.effectiveFloodedSpec();
  ct::check(pool.has_value() && pool->refrigerant == "R404A" && pool->pressure == 1.2e5,
            "pool preset re-derives a runnable R404A pool spec");
  ct::check(pool.has_value() && pool->jet.has_value() && pool->jet->jets == 36 &&
                pool->jet->nozzleDiameter == 2e-3 && pool->jet->pitch == 10e-3 &&
                pool->jet->standoff == 8e-3 && pool->jet->nozzleVelocity.has_value() &&
                *pool->jet->nozzleVelocity == 1.0 && !pool->jet->volumetricFlow.has_value() &&
                !pool->jet->chfMultiplier.has_value(),
            "…carrying the jet array verbatim (36 × 2 mm nozzles, 10 mm pitch, 8 mm, 1 m/s)");
  ct::check(pool.has_value() && pool->jet.has_value() && pool->jet->target.x == 0 &&
                pool->jet->target.y == 0 && pool->jet->target.w == 0.06 &&
                pool->jet->target.d == 0.06,
            "…aimed at the FULL 60 × 60 mm top face (the demo-safe footprint, E3 finding F-1)");

  // The jet-LESS twin of the same rig assembles the same pool with NO jet — the counterfactual the
  // realized-value pins in solver_thread_test are stated against.
  ca::AppState plain;
  plain.loadPlateDesignPreset("thermetery-2hp-404a-14900k");
  const std::optional<cryo::FloodedPoolSpec> plainPool = plain.effectiveFloodedSpec();
  ct::check(plainPool.has_value() && !plainPool->jet.has_value(),
            "the jet-less preset assembles the SAME pool with no jet at all");

  // AUTHORITATIVE-PRESET DISCIPLINE (the ihsBlock/transient rule): loading a preset that ships no
  // jet must CLEAR a previously loaded one, never let it ride onto a different plate.
  st.loadPlateDesignPreset("thermetery-2hp-404a-14900k");
  ct::check(!st.plate.jet.has_value(), "a jet-less pool preset CLEARS the previous preset's jet");
  st.loadPlateDesignPreset("thermetery-2hp-404a-14900k-jet");
  ct::check(st.plate.jet.has_value(), "…and re-seeds it when the jet variant is loaded again");
  st.loadPlateDesignPreset("ln2-pot");
  ct::check(!st.plate.jet.has_value() && st.plate.wettedMode == cryo::WettedMode::Bath,
            "…and a BATH preset clears it too (a jet is pool geometry, not session state)");
}

// E12β — the jet geometry the preset ships is A-2 WELL-POSED, checked against the engine's OWN
// predicates and bands (jetChf.hpp), not against re-typed literals. This is what makes the preset
// numbers editable safely: change one and the arithmetic below says which predicate broke.
void testPoolPresetJetWellPosed() {
  const std::vector<ca::PlateDesignPreset>& presets = ca::plateDesignPresets();
  if (presets.size() < 9 || !presets[8].jet.has_value()) return;
  const ca::PlateJetUI& j = *presets[8].jet;
  const double area = j.target.w * j.target.d;
  const double tiled = j.jets * j.pitch * j.pitch;
  // A-2(iii) cell consistency: the array tiles its credited surface EXACTLY (mismatch 0), so the
  // transfer stays silent with the whole tolerance to spare.
  ct::check(tiled == area, "jet preset: N·pitch² == the credited footprint area, exactly",
            "tiled=" + std::to_string(tiled) + " area=" + std::to_string(area));
  const double mismatch = std::max(tiled / area, area / tiled) - 1.0;
  ct::check(mismatch == 0.0 && mismatch < cp::kJetCellMismatchTolerance,
            "jet preset: cell-consistency transfer cannot fire");
  // A-2(ii): the nearest-square 6 × 6 array's physical outer-bore envelope fits the footprint.
  const cp::JetArrayShape shape = cp::jetArrayShape(j.jets);
  ct::check(shape.rows == 6 && shape.cols == 6, "jet preset: 36 nozzles ⇒ a 6 × 6 array");
  const double envelopeShort = (shape.rows - 1) * j.pitch + j.nozzleDiameter;
  const double envelopeLong = (shape.cols - 1) * j.pitch + j.nozzleDiameter;
  ct::check(envelopeShort <= std::min(j.target.w, j.target.d) &&
                envelopeLong <= std::max(j.target.w, j.target.d),
            "jet preset: the array FITS its footprint (no footprintSpan hard drop)");
  // Fitted-database bands: everything the geometry controls is INSIDE, so the only transfer this
  // preset discloses is the one no geometry can fix (ρf/ρg) plus the standing configuration one.
  ct::check(j.nozzleDiameter >= cp::kJetNozzleDiameterMin &&
                j.nozzleDiameter <= cp::kJetNozzleDiameterMax,
            "jet preset: nozzle diameter in band");
  ct::check(j.pitch >= cp::kJetPitchMin && j.pitch <= cp::kJetPitchMax,
            "jet preset: pitch in band");
  ct::check(j.jets >= cp::kJetCountMin && j.jets <= cp::kJetCountMax,
            "jet preset: jet count in band");
  const double areaRatio = j.jets * (3.14159265358979323846 / 4.0) * j.nozzleDiameter *
                           j.nozzleDiameter / area;
  ct::check(areaRatio >= cp::kJetAreaRatioMin && areaRatio <= cp::kJetAreaRatioMax,
            "jet preset: area ratio in band", "A_r=" + std::to_string(areaRatio));
  const double hOverD = j.standoff / j.nozzleDiameter;
  ct::check(hOverD >= cp::kJetStandoffRatioMin && hOverD <= cp::kJetStandoffRatioMax,
            "jet preset: H/D_n in band", "H/D=" + std::to_string(hOverD));
  ct::check(j.nozzleVelocity >= cp::kJetVelocityFloor &&
                j.nozzleVelocity <= cp::kJetVelocityCeiling,
            "jet preset: nozzle velocity in band");
  // The standoff sits inside the potential core AND under the pool-boiling gate ⇒ f_arr is
  // exactly 1: the preset demonstrates the correlation, not the standoff derate.
  ct::check(j.standoff <= cp::kJetPotentialCoreDiameters * j.nozzleDiameter,
            "jet preset: standoff inside the potential core (f_arr = 1, no derate)");
  ct::check(j.standoff < cp::jetStandoffPoolLimit(j.nozzleDiameter),
            "jet preset: standoff under the Katto & Kunihiro pool-boiling gate");
}

}  // namespace

int main() {
  testRegistry();
  testVoidInvariant();
  testMeshPin();
  testSeeding();
  testDryIceSolve();
  testWaterblockInvariant();
  testWaterblockSeeding();
  testWaterblockMeshPin();
  testWaterblockSolve();
  testLoadPathVoidGuard();
  testShowcasePresetSeeding();
  testTecBathSolve();
  testPoolPresetSeeding();
  testPoolPresetJetWellPosed();
  return ct::exitCode();
}
