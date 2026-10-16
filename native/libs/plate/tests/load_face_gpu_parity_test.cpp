// ============================================================================================
// load_face_gpu_parity_test — E14/M2 acceptance (x), SECOND HALF: a +z FACE LOAD solved on the
// GPU-f64 conduction backend vs the CPU-f64 backend.
//
// WHY THIS FILE EXISTS. `plate::load_face` carries the whole M2 lane but is cpu-labelled, so the
// bullet "thread-count byte-replay on a +x case, GPU vs CPU ≤ 1e-3 K on a +z case"
// (PLAN-E14-kickoff.md "## Lanes" → M2 (x)) was only ever half discharged: the thread half ran,
// the GPU half never did. `docs/design/e14-load-placement-status.md` records that as the one
// outstanding M2 acceptance bullet. This is it.
//
// WHAT IS ACTUALLY AT RISK, and it is not nothing. D-E14-8's exclusion mask changes the ROBIN
// SET, and the three `_gf` per-face GPU kernels consume a per-face conductance arena that the
// CPU assembles independently. A +z load under AllExceptBase is exactly the case where the mask
// removes Robin faces the GPU arena would otherwise carry, so "the operator is index-agnostic"
// (D-E14-3) is a claim about the GPU path too — and it had never been measured on a face load.
//
// THE RIG is the M2 (v) rig VERBATIM (load_face_test.cpp, `wettingDeltaMeasured`): the 60×60×8 mm
// sample plate at dx = 1 mm under AllExceptBase, one 20 × 20 mm `LoadFaceDir::PosZ` rect at 200 W,
// `tolerance = 1e-12` so the CG residual is below the band the gates are stated at. Reusing the
// lane's own rig means the number here is directly comparable to the (v) evidence rather than
// being a fresh unpinned case.
//
// THE GATES are M2's own acceptance names, not a cross-backend tier invented here:
//   * the published field         ≤ 1e-3 K  (M2 (x), and the shipped gpu::cg_parity / couple tier)
//   * the f64 scalars Tmax / Rjc  ≤ 1e-9 relative — the tier `load_face_test.cpp`'s
//     `kMirrorRjcRelTol` already applies to those same two scalars. The f64 scalars are computed
//     from the f64 solution before the f32 publish (simulate_prep.hpp:180-231), so unlike the
//     FIELD they can carry a band tighter than an f32 ULP, which is why M2 states two tiers.
//
// NEVER BYTE across backends: the GPU CG iteration count is chunk-quantized, so the trajectory
// legitimately differs; only the converged answer is gated (the couple_gpu_parity precedent).
// The GPU IS gated byte-identical against ITSELF on a same-device rerun.
//
// Skips (exit 125, SKIP_RETURN_CODE) when no shaderFloat64 device is reachable; label "gpu", so
// CI's `-LE gpu` is unaffected.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cc = cryo::conduction;
namespace cp = cryo::plate;

using ct::check;

namespace {

std::string num17(double v) {
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

int countCode(const cryo::PlateSimResult& r, const std::string& code) {
  int n = 0;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) n++;
  return n;
}

/// Fail-closed |a−b|∞ over the PUBLISHED f32 field. Shared void (NaN on both) agrees and is
/// skipped; a cell finite on one backend and NaN on the other is a real divergence and returns
/// infinity rather than being swallowed by std::max (couple_gpu_parity_test.cpp:130-143).
double maxAbsDT(const std::vector<float>& a, const std::vector<float>& b, int64_t& finiteCells) {
  finiteCells = 0;
  if (a.size() != b.size()) return std::numeric_limits<double>::infinity();
  double m = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    const bool na = std::isnan(a[i]), nb = std::isnan(b[i]);
    if (na && nb) continue;
    if (na || nb) return std::numeric_limits<double>::infinity();
    ++finiteCells;
    m = std::max(m, std::abs(static_cast<double>(a[i]) - static_cast<double>(b[i])));
  }
  return m;
}

/// Fail-closed relative error (an asymmetric NaN trips the gate instead of masking it).
double relErr(double a, double e) {
  const bool an = std::isnan(a), en = std::isnan(e);
  if (an != en) return std::numeric_limits<double>::infinity();
  if (an) return 0.0;
  return std::abs(a - e) / std::max(1e-30, std::abs(e));
}

/// A HeatSourceRect on a named face. In-plane parameterisation per D-E14-7; for ±z the (x,w) /
/// (y,d) pair is the shipped (x, y) meaning.
cryo::HeatSourceRect faceRect(cryo::LoadFaceDir face, double u, double v, double w, double d,
                              double power, const char* label) {
  cryo::HeatSourceRect r;
  r.x = u;
  r.y = v;
  r.w = w;
  r.d = d;
  r.power = power;
  r.label = std::string(label);
  r.face = face;
  return r;
}

/// The M2 (v) rig, verbatim at dx = 1 mm and refined at dx = 0.5 mm: the 60 x 60 x 8 mm sample
/// plate, copper, AllExceptBase, one 20 x 20 mm +z rect at 200 W, tolerance 1e-12.
cryo::PlateSimInput topLoadedSamplePlate(double dx) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateSamplePlate();
  in.voxelSize = dx;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  // The plan's energy band for a +z rig is relError < 1e-8, below the shipped default CG stop
  // (1e-6 relative residual), so the rig asks for the residual the gates are stated at — and a
  // cross-backend gate at 1e-9 relative on the f64 scalars is only meaningful once BOTH runs
  // have converged well past it. Same knob the M2 (v) rig uses.
  in.tolerance = 1e-12;
  in.load.sources.push_back(
      faceRect(cryo::LoadFaceDir::PosZ, 0.020, 0.010, 0.020, 0.020, 200.0, "top"));
  return in;
}

// --- Gates (M2's own acceptance names) ------------------------------------------------------
constexpr double kFieldGateK = 1e-3;     ///< M2 (x): GPU vs CPU <= 1e-3 K on the published field.
constexpr double kScalarRelGate = 1e-9;  ///< load_face_test.cpp's kMirrorRjcRelTol, on Tmax/Rjc.

// --- Structural pins: these are what make the parity gate NON-VACUOUS -----------------------
// A parity gate agrees trivially if the load never landed, or if it landed on the BOTTOM (the
// shipped convention this lane exists to break). These pin that the +z FACE path is what ran:
// the 20 x 20 mm rect lands (20/dx_mm)^2 cells on the plate's TOP skin (eps-INCLUSIVE column
// selection, D-E14-16), one placement row, the full 200 W, and LOAD_FACE_UNWETTED raised exactly
// once because the D-E14-8 mask took those Robin faces away — which a -z load would not do.
constexpr double kAppliedPowerW = 200.0;
constexpr double kLandedAreaM2 = 4e-4;  ///< 20 x 20 mm, resolution-independent at these two dx.

struct CaseSpec {
  const char* tag;
  double dx;
  int64_t cellCount;    ///< REALIZED and pinned EXACT (==): 20x20 at 1 mm, 40x40 at 0.5 mm.
  int64_t finiteCells;  ///< REALIZED and pinned EXACT (==): the solid-cell count of the field.
  bool mgEngaged;       ///< nx*ny*nz vs kMgMinCoarseN = 30000 (the GPU multigrid floor).
};

/// Everything that must hold on ONE backend before a cross-backend comparison means anything.
void gateOneBackendIsReal(const CaseSpec& cs, const char* who, const cryo::PlateSimResult& r) {
  const std::string tag = std::string(cs.tag) + "/" + who;
  check(r.ok, tag + ": +z face load solves", r.error.value_or(""));
  if (!r.ok) return;
  check(r.loadPlacements.has_value() && r.loadPlacements->size() == 1,
        tag + ": exactly one placement row");
  if (!r.loadPlacements.has_value() || r.loadPlacements->empty()) return;
  const cryo::LoadPlacementResult& p = (*r.loadPlacements)[0];
  check(p.kind == "rect" && p.key == "top", tag + ": the row is the +z rect", p.kind + "/" + p.key);
  check(p.cellCount == cs.cellCount, tag + ": the +z rect landed the pinned cell count",
        std::to_string(p.cellCount) + " vs " + std::to_string(cs.cellCount));
  check(p.depthSpanCells == 1, tag + ": a flat +z skin is one cell deep",
        std::to_string(p.depthSpanCells));
  check(std::abs(p.landedArea - kLandedAreaM2) <= 1e-15,
        tag + ": landedArea is the authored 20 x 20 mm", num17(p.landedArea));
  check(p.appliedPower == kAppliedPowerW, tag + ": 200 W applied exactly", num17(p.appliedPower));
  check(countCode(r, "LOAD_FACE_UNWETTED") == 1,
        tag + ": LOAD_FACE_UNWETTED once — the D-E14-8 exclusion mask engaged on the +z face");
  check(r.energyBalance.relError < 1e-8, tag + ": energy conserved to relError < 1e-8",
        num17(r.energyBalance.relError));
}

/// The case body. Returns false if either backend failed to produce a comparable result.
bool runCase(const CaseSpec& cs, cc::ConductionBackend* gpu) {
  const cryo::PlateSimInput in = topLoadedSamplePlate(cs.dx);

  const cryo::PlateSimResult cpuR = cp::simulatePlate(in, std::nullopt, nullptr);
  const cryo::PlateSimResult gpuR = cp::simulatePlate(in, std::nullopt, gpu);
  const cryo::PlateSimResult gpuR2 = cp::simulatePlate(in, std::nullopt, gpu);

  gateOneBackendIsReal(cs, "cpu", cpuR);
  gateOneBackendIsReal(cs, "gpu", gpuR);
  if (!cpuR.ok || !gpuR.ok) return false;

  const std::string tag = cs.tag;
  const int64_t totalCells =
      static_cast<int64_t>(gpuR.grid.nx) * gpuR.grid.ny * gpuR.grid.nz;
  check((totalCells >= 30000) == cs.mgEngaged,
        tag + ": the GPU multigrid floor (kMgMinCoarseN = 30000) is on the pinned side",
        std::to_string(totalCells) + " cells");

  // Same-device byte identity: the GPU reductions are fixed-shape and atomics-free, so the whole
  // plate solve reproduces itself bit-for-bit on rerun. Asserted BYTE, not toleranced.
  check(ct::bitEqualF32(gpuR.T, gpuR2.T), tag + ": GPU same-device rerun byte-identical field");
  check(gpuR.Tmax == gpuR2.Tmax && gpuR.Rjc == gpuR2.Rjc,
        tag + ": GPU same-device rerun byte-identical Tmax/Rjc");

  int64_t finiteCells = 0;
  const double dT = maxAbsDT(gpuR.T, cpuR.T, finiteCells);
  const double tmaxRel = relErr(gpuR.Tmax, cpuR.Tmax);
  const double rjcRel = relErr(gpuR.Rjc, cpuR.Rjc);
  const double tbaseRel = relErr(gpuR.TbaseAvg, cpuR.TbaseAvg);

  // dT == 0 means the two backends published the SAME f32 bytes. That is an observation, not a
  // promise (the GPU CG iteration count is chunk-quantized, so the trajectory may legitimately
  // differ and round elsewhere) — so it is printed, never gated.
  if (dT > 0) {
    std::printf("REALIZED %-14s |dT|inf = %.6e K over %lld finite cells (gate %.0e, headroom %.3gx)\n",
                cs.tag, dT, static_cast<long long>(finiteCells), kFieldGateK, kFieldGateK / dT);
  } else {
    std::printf("REALIZED %-14s |dT|inf = 0 K over %lld finite cells — the published f32 field is "
                "BIT-IDENTICAL across backends (observed, not gated)\n",
                cs.tag, static_cast<long long>(finiteCells));
  }
  std::printf("REALIZED %-14s Tmax cpu %s  gpu %s  rel %.6e\n", cs.tag, num17(cpuR.Tmax).c_str(),
              num17(gpuR.Tmax).c_str(), tmaxRel);
  std::printf("REALIZED %-14s Rjc  cpu %s  gpu %s  rel %.6e\n", cs.tag, num17(cpuR.Rjc).c_str(),
              num17(gpuR.Rjc).c_str(), rjcRel);
  std::printf("REALIZED %-14s TbaseAvg rel %.6e   iterations cpu=%d gpu=%d   cells=%lld (mg=%d)\n",
              cs.tag, tbaseRel, cpuR.iterations, gpuR.iterations,
              static_cast<long long>(totalCells), cs.mgEngaged ? 1 : 0);

  check(dT <= kFieldGateK, tag + ": GPU vs CPU |dT|inf <= 1e-3 K on the published field",
        "worst=" + num17(dT) + " K over " + std::to_string(finiteCells) + " finite cells");
  check(finiteCells == cs.finiteCells,
        tag + ": the field comparison covered the pinned solid-cell count (not vacuous)",
        std::to_string(finiteCells) + " vs " + std::to_string(cs.finiteCells));
  check(tmaxRel <= kScalarRelGate, tag + ": Tmax agrees to 1e-9 relative (f64 scalar)",
        num17(tmaxRel));
  check(rjcRel <= kScalarRelGate, tag + ": Rjc agrees to 1e-9 relative (f64 scalar)",
        num17(rjcRel));
  check(tbaseRel <= kScalarRelGate, tag + ": TbaseAvg agrees to 1e-9 relative (f64 scalar)",
        num17(tbaseRel));

  // The placement READOUT must not depend on the backend: it is produced by the prep, which the
  // two runs share, so any difference here would mean the backend leaked into the reporting path.
  const cryo::LoadPlacementResult& pc = (*cpuR.loadPlacements)[0];
  const cryo::LoadPlacementResult& pg = (*gpuR.loadPlacements)[0];
  check(pc.key == pg.key && pc.kind == pg.kind && pc.cellCount == pg.cellCount &&
            pc.appliedPower == pg.appliedPower && pc.landedArea == pg.landedArea &&
            pc.fluxDensity == pg.fluxDensity && pc.depthSpanCells == pg.depthSpanCells,
        tag + ": the loadPlacements row is IDENTICAL on both backends (every field, ==)");
  // The mask is a PREP artefact, so the Robin set the two backends were handed must match
  // exactly — this is the half of D-E14-8 the GPU arena could have got wrong on its own.
  check(cpuR.wettedArea == gpuR.wettedArea,
        tag + ": the masked wetted area is identical on both backends (==)",
        num17(cpuR.wettedArea) + " vs " + num17(gpuR.wettedArea));
  std::printf("REALIZED %-14s placement row: %s/%s cells=%lld landedArea=%s fluxDensity=%s "
              "wettedArea=%s\n",
              cs.tag, pc.kind.c_str(), pc.key.c_str(), static_cast<long long>(pc.cellCount),
              num17(pc.landedArea).c_str(), num17(pc.fluxDensity).c_str(),
              num17(cpuR.wettedArea).c_str());
  return true;
}

}  // namespace

int main() {
  // One Vulkan context for the process (the couple_gpu_parity discipline).
  const std::unique_ptr<cc::ConductionBackend> gpu =
      cc::makeConductionBackend(cc::BackendPreference::Gpu);
  if (std::string(gpu->kind()) != "gpu") {
    std::printf("SKIP load_face_gpu_parity: no GPU-f64 backend (%s)\n",
                gpu->fallbackReason().c_str());
    return 125;  // SKIP_RETURN_CODE — the N1.3 gpu-gate convention.
  }
  std::printf(
      "E14/M2 (x) +z FACE LOAD GPU-vs-CPU parity (%s)\n  gates: |dT|inf <= %.0e K on the f32 "
      "field, Tmax/Rjc/TbaseAvg <= %.0e relative on the f64 scalars\n",
      gpu->describe().c_str(), kFieldGateK, kScalarRelGate);
  // The GPU really ran (a silent CPU fallback would make the whole file vacuous): kind() said
  // "gpu" above, and an empty fallbackReason is the second half of that claim.
  check(gpu->fallbackReason().empty(), "gpu: no fallback reason recorded", gpu->fallbackReason());

  // TWO resolutions, and the second one is not decoration. The sample plate at dx = 1 mm is
  // 60x60x8 = 28,800 cells, BELOW the shipped GPU multigrid floor kMgMinCoarseN = 30000, so it
  // degenerates to the Chebyshev apply — a real regression guard for the small-problem path but
  // a VACUOUS test of the DEFAULT preconditioner's V-cycle. dx = 0.5 mm (120x120x16 = 230,400)
  // clears the floor, so the face load is measured against CPU truth on the path that ships.
  // This is the couple_gpu_parity_test.cpp:212-228 reasoning, applied to a face load.
  const CaseSpec cases[] = {
      {"1.0mm(cheb)", 1e-3, 400, 23200, false},
      {"0.5mm(mg)", 5e-4, 1600, 185600, true},
  };
  for (const CaseSpec& cs : cases) runCase(cs, gpu.get());

  return ct::exitCode();
}
