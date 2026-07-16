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
#include "cryo/plate/channels/label.hpp"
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
  ct::check(presets.size() == 2, "two design presets ship");
  if (presets.size() < 2) return;
  ct::check(presets[0].id == "ln2-pot" && presets[0].name == "LN2 pot", "LN2 pot preset");
  ct::check(presets[1].id == "dry-ice-pot" && presets[1].name == "Dry-ice bath",
            "dry-ice pot preset");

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

}  // namespace

int main() {
  testRegistry();
  testVoidInvariant();
  testMeshPin();
  testSeeding();
  testDryIceSolve();
  return ct::exitCode();
}
