// ============================================================================================
// ihs_test — E8/α meshed-IHS native unit battery (the α-review remediation gate: engine MAJOR-1
// provenance composition, engine MINOR-1 voxel-resolution edge-flush refusal, persistence
// MINOR-1 guard/refuse/ignore warning paths). CoolProp-free; every solve runs on a small
// single-channel waterblock (20×20×6 mm, enclosed channel ⇒ internalChannels E0) so the whole
// battery is sub-second. Mirrors the web ihs.test.ts assertions the goldens do not cover
// (the two plate-e8-* goldens are happy-path and warning-free).
//
// Warning-cardinality witnesses (D-E8-2/3 — "once per solve" vs "once per offending source"):
//   IHS_PARTIAL_OVERLAP          ×1 per offending source (2 straddling sources ⇒ exactly 2)
//   IHS_TIM_SPLIT_IGNORED        ×1 per offending source (both ignore directions)
//   IHS_THIN_GRID                ×1 per solve (non-refusing)
// D-E8γ-3: the D-E8-2 IHS_WETTED_MODE_UNSUPPORTED refusal is RETIRED — a base-wetting mode + slab
// now solves (the load-face-region exclusion makes the slab flanks/underside adiabatic).
// ============================================================================================
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/voxelize.hpp"
#include "faces.hpp"  // cryo::conduction::{GridView, classifyVoids, collectBoundaryFaces} (γ shift-equality)
#include "golden.hpp"
#include "address_space_limit.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

// Small enclosed-channel waterblock: 20×20×6 mm, one 4 mm channel, x ∈ [2,18] mm, z ∈ [2,4] mm.
cryo::TriangleMesh smallBlock() {
  return cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
}

// 12×12 mm slab centered-ish on the block, 3 mm (3 layers at dx = 1 mm — no thin warning).
cryo::IhsBlockSpec slab12() { return cryo::IhsBlockSpec{0.004, 0.004, 0.012, 0.012, 3.0}; }

// On-slab 6×6 mm die, ≥ 1 mm inside every slab edge.
cryo::HeatSourceRect die6(double power = 50.0) {
  cryo::HeatSourceRect r{0.007, 0.007, 0.006, 0.006, power, std::string("die")};
  return r;
}

cryo::PlateSimInput baseInput(cryo::WettedMode mode = cryo::WettedMode::InternalChannels) {
  cryo::PlateSimInput in;
  in.mesh = smallBlock();
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 10000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = mode;
  return in;
}

int countCode(const cryo::PlateSimResult& r, const std::string& code) {
  int n = 0;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) n++;
  return n;
}

// The web engine.test.ts TEC1_12706 datasheet (usable at 3 A).
cryo::TecStageSpec tec12706() { return cryo::TecStageSpec{57, 66, 6.4, 14.4, 300, 3, {}}; }

// ---- engine MAJOR-1: provenance present-IFF-ihsBlock-active on every solved path -------------

void provenanceComposition() {
  {
    // Standalone E0 + IHS: the block is CREATED with engineVersion = E8_IHS_ENGINE_VERSION
    // (e8-ihs-0.2.0 as of D-V4-1) and NO ihsEngineVersion — the α-golden shape (byte-stability
    // witness). The assertion reads the live constant, so a future bump keeps it correct.
    cryo::PlateSimInput in = baseInput();
    in.ihsBlock = slab12();
    in.load.sources.push_back(die6());
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "prov standalone: solve ok");
    ct::check(r.provenance.has_value() &&
                  r.provenance->engineVersion == std::string(cryo::E8_IHS_ENGINE_VERSION),
              "prov standalone: engineVersion = E8_IHS_ENGINE_VERSION");
    ct::check(r.provenance.has_value() && !r.provenance->ihsEngineVersion.has_value(),
              "prov standalone: NO ihsEngineVersion (the α-golden shape)");
  }
  {
    // TEC + IHS on E0: the TEC block keeps engineVersion; e8-ihs rides ihsEngineVersion
    // (the tecEngineVersion sub-field precedent, review engine MAJOR-1).
    cryo::PlateSimInput in = baseInput();
    in.ihsBlock = slab12();
    cryo::HeatSourceRect r0 = die6();
    r0.tec = tec12706();
    in.load.sources.push_back(r0);
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "prov tec+ihs: solve ok");
    ct::check(r.tecStages.has_value(), "prov tec+ihs: tecStages present");
    ct::check(r.contactSources.has_value() && (*r.contactSources)[0].onIhs.value_or(false),
              "prov tec+ihs: the slab is genuinely active (onIhs)");
    ct::check(r.provenance.has_value() &&
                  r.provenance->engineVersion == std::string(cryo::E7_TEC_ENGINE_VERSION),
              "prov tec+ihs: TEC keeps engineVersion");
    ct::check(r.provenance.has_value() && r.provenance->ihsEngineVersion.has_value() &&
                  *r.provenance->ihsEngineVersion == std::string(cryo::E8_IHS_ENGINE_VERSION),
              "prov tec+ihs: e8-ihs rides ihsEngineVersion");
  }
  {
    // TEC WITHOUT a slab: no ihsEngineVersion (the IFF holds in the absent direction).
    cryo::PlateSimInput in = baseInput();
    cryo::HeatSourceRect r0 = die6();
    r0.tec = tec12706();
    in.load.sources.push_back(r0);
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.provenance.has_value() &&
                  r.provenance->engineVersion == std::string(cryo::E7_TEC_ENGINE_VERSION),
              "prov tec-only: TEC engineVersion");
    ct::check(r.provenance.has_value() && !r.provenance->ihsEngineVersion.has_value(),
              "prov tec-only: no ihsEngineVersion without a slab");
  }
}

// ---- engine MINOR-1: voxel-resolution edge-flush refusal -------------------------------------

void edgeFlushRefusal() {
  // Slab right edge at x = 0.0155 m = the center of column 15 (dx = 1 mm): the eps-exclusive
  // slab fill drops column 15 while the eps-inclusive landing includes it. Continuous coverage
  // says Inside; the voxel-resolution check must refuse with IHS_PARTIAL_OVERLAP.
  const cryo::IhsBlockSpec flushSlab{0.004, 0.004, 0.0115, 0.012, 3.0};
  cryo::HeatSourceRect flushDie{0.0095, 0.007, 0.006, 0.006, 50.0, std::string("flush")};
  ct::check(cp::rectSlabCoverage(flushDie.x, flushDie.y, flushDie.w, flushDie.d, flushSlab) ==
                cp::SlabCoverage::Inside,
            "edge-flush: the continuous check alone says Inside");
  ct::check(!cp::ihsLandingContained(20, 20, 1e-3, flushDie.x, flushDie.y, flushDie.w, flushDie.d,
                                     flushSlab),
            "edge-flush: the voxel-resolution check catches the boundary column");
  cryo::PlateSimInput in = baseInput();
  in.ihsBlock = flushSlab;
  in.load.sources.push_back(flushDie);
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(!r.ok, "edge-flush: solve refused");
  ct::check(countCode(r, "IHS_PARTIAL_OVERLAP") == 1, "edge-flush: IHS_PARTIAL_OVERLAP ×1");
  ct::check(!r.contactSources.has_value(), "edge-flush: no contactSources on a refusal");

  // Nudged half a voxel inboard, the same die solves cleanly on the same slab.
  cryo::PlateSimInput ok = baseInput();
  ok.ihsBlock = flushSlab;
  cryo::HeatSourceRect nudged = flushDie;
  nudged.x -= 0.0005;
  ok.load.sources.push_back(nudged);
  const cryo::PlateSimResult r2 = cp::simulatePlate(ok, std::nullopt);
  ct::check(r2.ok, "edge-flush: nudged half a voxel solves");
  ct::check(countCode(r2, "IHS_PARTIAL_OVERLAP") == 0, "edge-flush: nudged emits no overlap");
  ct::check(r2.contactSources.has_value() && (*r2.contactSources)[0].onIhs.value_or(false),
            "edge-flush: nudged die is on-slab");
}

// ---- persistence MINOR-1: guard/refuse/ignore warning paths + cardinalities ------------------

void warningPaths() {
  {
    // D-E8γ-3: a base-wetting mode + slab now SOLVES (the mode guard is retired). A solid box is
    // used (allExceptBase needs an exterior wetted surface, not the enclosed-channel block). The
    // retired code must never surface, and the on-slab die still gets its meshed decoration.
    cryo::PlateSimInput in = baseInput(cryo::WettedMode::AllExceptBase);
    in.mesh = cp::makeBoxMesh({0.0, 0.0, 0.0}, {0.02, 0.02, 0.006});
    in.ihsBlock = slab12();
    in.load.sources.push_back(die6());
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "D-E8γ-3: allExceptBase + slab solves (no refusal)");
    ct::check(countCode(r, "IHS_WETTED_MODE_UNSUPPORTED") == 0,
              "D-E8γ-3: the retired IHS_WETTED_MODE_UNSUPPORTED never fires");
    ct::check(r.contactSources.has_value() && (*r.contactSources)[0].onIhs.value_or(false),
              "D-E8γ-3: the on-slab die keeps its meshed decoration in allExceptBase");
  }
  {
    // Partial overlap (once per OFFENDING source): two straddling sources ⇒ exactly 2.
    cryo::PlateSimInput in = baseInput();
    in.ihsBlock = slab12();  // footprint x ∈ [4, 16] mm
    in.load.sources.push_back(cryo::HeatSourceRect{0.002, 0.007, 0.004, 0.004, 20.0, std::string("straddleL")});
    in.load.sources.push_back(cryo::HeatSourceRect{0.014, 0.007, 0.004, 0.004, 20.0, std::string("straddleR")});
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(!r.ok, "partial ×2: solve refused");
    ct::check(countCode(r, "IHS_PARTIAL_OVERLAP") == 2,
              "partial ×2: IHS_PARTIAL_OVERLAP once per offending source");
  }
  {
    // Thin grid (once per solve, non-refusing): 1 mm slab ⇒ 1 layer at dx = 1 mm.
    cryo::PlateSimInput in = baseInput();
    cryo::IhsBlockSpec thin = slab12();
    thin.thicknessMm = 1.0;
    in.ihsBlock = thin;
    in.load.sources.push_back(die6());
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "thin grid: solve still runs");
    ct::check(countCode(r, "IHS_THIN_GRID") == 1, "thin grid: IHS_THIN_GRID ×1 per solve");
  }
  {
    // TIM-split ignore, direction 1 (once per offending source): splits WITHOUT a slab ⇒ ×2 for
    // two offending sources; the lumped decoration is unaffected.
    cryo::PlateSimInput in = baseInput();
    cryo::HeatSourceRect a{0.005, 0.005, 0.004, 0.004, 20.0, std::string("a")};
    a.contactResistance = 10.0;
    a.tim1R = 5.0;
    cryo::HeatSourceRect b{0.011, 0.011, 0.004, 0.004, 20.0, std::string("b")};
    b.tim2R = 3.0;
    in.load.sources.push_back(a);
    in.load.sources.push_back(b);
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "split ignore (no slab): solve ok");
    ct::check(countCode(r, "IHS_TIM_SPLIT_IGNORED") == 2,
              "split ignore (no slab): once per offending source (×2)");
    ct::check(r.contactSources.has_value() && r.contactSources->size() == 1 &&
                  (*r.contactSources)[0].contactResistance == 10.0 &&
                  !(*r.contactSources)[0].onIhs.has_value(),
              "split ignore (no slab): the lumped E5α path is untouched");
  }
  {
    // TIM-split ignore, direction 2: lumped R″ on an ON-slab source ⇒ ignored (echo 0) + ×1.
    cryo::PlateSimInput in = baseInput();
    in.ihsBlock = slab12();
    cryo::HeatSourceRect d = die6();
    d.contactResistance = 99.0;
    d.tim1R = 4.0;
    d.tim2R = 2.0;
    in.load.sources.push_back(d);
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "split ignore (on-slab R\"): solve ok");
    ct::check(countCode(r, "IHS_TIM_SPLIT_IGNORED") == 1, "split ignore (on-slab R\"): ×1");
    ct::check(r.contactSources.has_value() && (*r.contactSources)[0].contactResistance == 0.0 &&
                  (*r.contactSources)[0].onIhs.value_or(false) &&
                  (*r.contactSources)[0].tim1R.value_or(-1) == 4.0 &&
                  (*r.contactSources)[0].tim2R.value_or(-1) == 2.0,
              "split ignore (on-slab R\"): meshed decoration with the splits, R\" echo 0");
  }
}

// ---- D-E8γ-1 shift-equality invariant (γ-review lens2 NOTE-4): native ordered witness ---------
// Mirror of the web ihs.test.ts "D-E8γ-1 shift-equality invariant" describe block: on the sample
// plate + a 40×40×3 mm centered slab, the wetted multiset with the slab equals the no-slab
// multiset with every linear index shifted by nx·ny·addedLayers (ordered), exteriorUnwetted
// likewise, and internalChannels is unaffected. SCOPE (lens1 NOTE-1): holds for geometries whose
// base plane is SOLID under the slab footprint — the real load-face case, which this fixture
// represents (a re-entrant base void would be capped/sealed by the slab, a physically-correct
// divergence not asserted here).

void shiftEqualityInvariant() {
  namespace cc = cryo::conduction;
  const cp::VoxelizeOutcome vox = cp::voxelize(cp::generateSamplePlate(), 1e-3);
  ct::check(vox.ok, "shift-eq: sample plate voxelizes");
  const cp::VoxelGrid& grid = vox.grid;
  const cryo::IhsBlockSpec slab{0.01, 0.01, 0.04, 0.04, 3.0};
  const cp::AugmentedGrid aug = cp::augmentGridForIhs(grid, slab);
  ct::check(aug.addedLayers == 3, "shift-eq: 3 mm slab at dx=1 mm adds 3 layers");
  const int64_t nxny = grid.nx * grid.ny;
  const int64_t shift = nxny * aug.addedLayers;

  const cc::GridView gvBase{grid.nx, grid.ny, grid.nz, grid.dx, &grid.solid};
  const cc::GridView gvAug{aug.grid.nx, aug.grid.ny, aug.grid.nz, aug.grid.dx, &aug.grid.solid};
  const std::vector<uint8_t> clsBase = cc::classifyVoids(gvBase);
  const std::vector<uint8_t> clsAug = cc::classifyVoids(gvAug);

  const auto shifted = [shift](const std::vector<int64_t>& v) {
    std::vector<int64_t> out;
    out.reserve(v.size());
    for (int64_t c : v) out.push_back(c + shift);
    return out;
  };

  // allExceptBase (floodedPool collects identically — the level cutoff is Robin-build policy).
  {
    const cc::BoundaryFaces base =
        cc::collectBoundaryFaces(gvBase, clsBase, cc::WettedMode::AllExceptBase, 0);
    const cc::BoundaryFaces withSlab =
        cc::collectBoundaryFaces(gvAug, clsAug, cc::WettedMode::AllExceptBase, aug.addedLayers);
    ct::check(!base.wetted.empty(), "shift-eq aeb: base wetted non-empty");
    ct::check(withSlab.wetted == shifted(base.wetted),
              "shift-eq aeb: wetted multiset shifts by nx*ny*addedLayers (ordered)");
    ct::check(withSlab.exteriorUnwetted == shifted(base.exteriorUnwetted),
              "shift-eq aeb: exteriorUnwetted shifts likewise (slab flanks excluded)");
    bool noSlabLayerFace = true;
    for (int64_t c : withSlab.wetted)
      if (c / nxny < aug.addedLayers) noSlabLayerFace = false;
    ct::check(noSlabLayerFace, "shift-eq aeb: no wetted face lives in a slab layer");
  }
  // internalChannels unaffected (the α-golden path).
  {
    const cc::BoundaryFaces base =
        cc::collectBoundaryFaces(gvBase, clsBase, cc::WettedMode::InternalChannels, 0);
    const cc::BoundaryFaces withSlab =
        cc::collectBoundaryFaces(gvAug, clsAug, cc::WettedMode::InternalChannels, aug.addedLayers);
    ct::check(!base.wetted.empty(), "shift-eq ic: base wetted non-empty");
    ct::check(withSlab.wetted == shifted(base.wetted),
              "shift-eq ic: internalChannels wetted multiset shifts (unaffected by the slab)");
  }
}


void augmentationAllocationBounds() {
  cp::VoxelGrid grid; grid.nx=grid.ny=4; grid.nz=1; grid.dx=0.001;
  grid.solid.assign(16,1);
  cryo::IhsBlockSpec slab{0,0,0.004,0.004,2};
  const auto at=cp::augmentGridForIhs(grid,slab,48,48);
  ct::check(!at.capExceeded&&at.grid.solid.size()==48&&at.addedLayers==2,
            "IHS: an exact total/solid cap accepts the unchanged grid");
  const auto below=cp::augmentGridForIhs(grid,slab,47,48);
  ct::check(below.capExceeded&&below.grid.solid.empty(),
            "IHS: one cell past total cap refuses before allocation");
  ct::check(cp::augmentGridForIhs(grid,slab,48,47).capExceeded,
            "IHS: one cell past solid cap refuses");
  slab.thicknessMm=std::numeric_limits<double>::max();
  ct::check(cp::augmentGridForIhs(grid,slab).capExceeded,
            "IHS: finite unrepresentable layer count refuses before integer conversion");
  auto in=baseInput(); in.ihsBlock=slab;
  const auto huge=cp::simulatePlate(in,std::nullopt);
  ct::check(!huge.ok&&countCode(huge,"GRID_CAP_EXCEEDED_AFTER_AUGMENT")==1,
            "IHS: real solve reports an allocation refusal for huge authored thickness");
  slab.thicknessMm=2; slab.x=std::numeric_limits<double>::max();
  ct::check(cp::augmentGridForIhs(grid,slab).capExceeded,
            "IHS: finite unrepresentable footprint refuses before integer conversion");
}

// E19 no-cap: the memory admission's total (admissionTotalCells) refuses before the mask is
// allocated, after the caps; nullopt and an admitted total leave the result byte-identical.
void augmentationMemoryAdmission() {
  cp::VoxelGrid grid; grid.nx=grid.ny=4; grid.nz=1; grid.dx=0.001;
  grid.solid.assign(16,1);
  const cryo::IhsBlockSpec slab{0,0,0.004,0.004,2};
  const auto free=cp::augmentGridForIhs(grid,slab);
  ct::check(!free.memoryRefusedTotal&&free.grid.solid.size()==48,
            "IHS admission: no total given, nothing refused");
  const auto at=cp::augmentGridForIhs(grid,slab,std::nullopt,std::nullopt,48);
  ct::check(!at.memoryRefusedTotal&&!at.capExceeded&&at.grid.solid==free.grid.solid&&
                at.grid.nx==free.grid.nx&&at.grid.ny==free.grid.ny&&at.grid.nz==free.grid.nz&&
                at.grid.origin==free.grid.origin&&at.addedLayers==free.addedLayers,
            "IHS admission: a total equal to the augmented grid is byte-identical to none");
  const auto over=cp::augmentGridForIhs(grid,slab,std::nullopt,std::nullopt,47);
  ct::check(over.memoryRefusedTotal==std::optional<int64_t>(48)&&!over.capExceeded&&
                over.grid.nx==0&&over.grid.solid.empty(),
            "IHS admission: one cell over refuses with the augmented total and an empty grid");
  const auto capFirst=cp::augmentGridForIhs(grid,slab,47,std::nullopt,10);
  ct::check(capFirst.capExceeded&&!capFirst.memoryRefusedTotal,
            "IHS admission: an explicit cap refuses first");
  // A 2,147,418,112-cell augmentation (32768 x 32767 x 2) refused under an address-space limit
  // of 1 GiB above the current size: an allocation before the admission would throw.
  cp::VoxelGrid big; big.nx=32768; big.ny=32767; big.nz=1; big.dx=0.001;
  const cryo::IhsBlockSpec thin{0,0,0.004,0.004,1};
  std::optional<int64_t> refused;
  bool threw=false;
  if(ct::runUnderAddressSpaceLimit(1ull<<30,[&]{
       refused=cp::augmentGridForIhs(big,thin,cp::MAX_STRUCTURAL_CELLS,std::nullopt,1).memoryRefusedTotal;
     },&threw)){
    ct::check(!threw,"IHS admission: refusal comes before the mask is allocated");
    ct::check(refused==std::optional<int64_t>(2'147'418'112),"IHS admission: the large total is named");
  }
}

}  // namespace

int main() {
  augmentationAllocationBounds();
  augmentationMemoryAdmission();
  provenanceComposition();
  edgeFlushRefusal();
  warningPaths();
  shiftEqualityInvariant();
  return ct::exitCode();
}
