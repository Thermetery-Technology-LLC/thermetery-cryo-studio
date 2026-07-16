// presets.cpp — load-map presets (1:1 port of src/engine/plate/presets.ts). See presets.hpp.
//
// Layout constants are kept as the same arithmetic expressions as the web source (not
// collapsed to decimals) for exact FP parity. Labels/names/descriptions are byte-verbatim.
#include "cryo/plate/presets.hpp"

#include <limits>

#include "cryo/plate/contact_materials.hpp"

namespace cryo::plate {

namespace {

// --- E5β default contact stacks (K·mm²/W) -----------------------------------
// 1:1 of presets.ts: k values FROM the gated contactMaterials table, the SAME layer lists
// through the same composeContactResistance — cross-engine value identity rides the table
// gate + identical arithmetic. Bond lines are class-typical estimates, not measurements.
double kOf(std::string_view id) {
  const ContactMaterial* m = contactMaterialById(id);
  return m != nullptr ? m->kWmK : std::numeric_limits<double>::quiet_NaN();
}

/// Threadripper package: indium solder-TIM1 (0.1 mm) + Cu IHS (defaultIhs 3 mm @ 390) +
/// high-k paste TIM2 (0.05 mm). One lid — the same stack for the IO die and every CCD.
double trContactR() {
  return composeContactResistance({{0.1, kOf("indium-solder")},
                                   {defaultIhs().thicknessMm, defaultIhs().kWmK},
                                   {0.05, kOf("tg-kryonaut")}});  // ≈ 12.86 K·mm²/W
}

/// A100 BARE-DIE stack (Gate-β review data MINOR-1, corrected 2026-07-16): the real GA100
/// package (SXM4 and PCIe) has NO lid — the cold plate contacts the exposed die and HBM stacks
/// directly through TIM. Phase-change pad only: die 0.05 mm bond line; HBM 0.15 mm (the die is
/// taller than the HBM stacks, so the pad fills a larger gap there — hence HBM's higher R″,
/// the D-E5-4 per-source contract in action). A lidded variant, if ever wanted, is a
/// two-literal addition to these layer lists.
double a100DieContactR() {
  return composeContactResistance({{0.05, kOf("honeywell-ptm7950")}});  // ≈ 5.88 K·mm²/W
}
double a100HbmContactR() {
  return composeContactResistance({{0.15, kOf("honeywell-ptm7950")}});  // ≈ 17.65 K·mm²/W
}

// --- Threadripper-style layout constants (m) --------------------------------
constexpr double TR_W = 0.0754;
constexpr double TR_D = 0.0585;
constexpr double TR_IO_W = 0.0248;
constexpr double TR_IO_D = 0.016;
constexpr double TR_CCD_W = 0.008;
constexpr double TR_CCD_D = 0.0105;
constexpr double TR_CCD_GAP = 0.0015;
constexpr double TR_COL_OFFSET = 0.0184;  // column x-centers at footprint center ± this
constexpr double TR_IO_FRACTION = 0.15;
constexpr double TR_CCD_FRACTION = (1 - TR_IO_FRACTION) / 8;  // 0.10625 each

std::vector<cryo::HeatSourceRect> buildThreadripper(double totalPower) {
  const double contactR = trContactR();
  std::vector<cryo::HeatSourceRect> rects = {
      {(TR_W - TR_IO_W) / 2, (TR_D - TR_IO_D) / 2, TR_IO_W, TR_IO_D,
       TR_IO_FRACTION * totalPower, std::string("IO die"), contactR},
  };
  const double colCenters[2] = {TR_W / 2 - TR_COL_OFFSET, TR_W / 2 + TR_COL_OFFSET};
  const double pitch = TR_CCD_D + TR_CCD_GAP;
  const double yStart = (TR_D - (4 * TR_CCD_D + 3 * TR_CCD_GAP)) / 2;
  int n = 0;
  for (double cx : colCenters) {
    for (int row = 0; row < 4; row++) {
      n++;
      rects.push_back({cx - TR_CCD_W / 2, yStart + row * pitch, TR_CCD_W, TR_CCD_D,
                        TR_CCD_FRACTION * totalPower, std::string("CCD") + std::to_string(n),
                        contactR});
    }
  }
  return rects;
}

// --- A100-style layout constants (m) -----------------------------------------
constexpr double A100_W = 0.055;
constexpr double A100_D = 0.045;
constexpr double A100_DIE_W = 0.026;
constexpr double A100_DIE_D = 0.033;
constexpr double A100_HBM_W = 0.00775;
constexpr double A100_HBM_D = 0.011;
constexpr double A100_GAP = 0.001;
constexpr double A100_DIE_FRACTION = 0.85;
constexpr double A100_HBM_FRACTION = (1 - A100_DIE_FRACTION) / 6;  // 0.025 each

std::vector<cryo::HeatSourceRect> buildA100(double totalPower) {
  const double dieX = (A100_W - A100_DIE_W) / 2;
  const double dieY = (A100_D - A100_DIE_D) / 2;
  const double dieContactR = a100DieContactR();
  const double hbmContactR = a100HbmContactR();
  std::vector<cryo::HeatSourceRect> rects = {
      {dieX, dieY, A100_DIE_W, A100_DIE_D, A100_DIE_FRACTION * totalPower,
       std::string("GPU die"), dieContactR},
  };
  const double leftX = dieX - A100_GAP - A100_HBM_W;
  const double rightX = dieX + A100_DIE_W + A100_GAP;
  const double pitch = A100_HBM_D + A100_GAP;
  const double yStart = (A100_D - (3 * A100_HBM_D + 2 * A100_GAP)) / 2;
  int n = 0;
  for (double hx : {leftX, rightX}) {
    for (int row = 0; row < 3; row++) {
      n++;
      rects.push_back({hx, yStart + row * pitch, A100_HBM_W, A100_HBM_D,
                        A100_HBM_FRACTION * totalPower, std::string("HBM") + std::to_string(n),
                        hbmContactR});
    }
  }
  return rects;
}

std::vector<cryo::HeatSourceRect> buildUniform(double totalPower) {
  return {{0, 0, 0.04, 0.04, totalPower, std::string("die")}};
}

}  // namespace

const std::vector<LoadPreset>& loadPresets() {
  static const std::vector<LoadPreset> presets = {
      {
          "uniform",
          "Uniform die 40×40",
          "One uniform 40 × 40 mm heat source covering the whole footprint.",
          0.04,
          0.04,
          &buildUniform,
      },
      {
          "threadripper",
          "AMD Threadripper-style (8 CCD + IO die)",
          "Approximate sTRX4-class layout: central 24.8 × 16 mm IO die (15% of power) flanked by two "
          "columns of four 8 × 10.5 mm CCDs (10.625% each). Geometry is approximate; seeds R″ for a "
          "soldered-IHS package (solder-TIM + Cu IHS + paste), approximate.",
          TR_W,
          TR_D,
          &buildThreadripper,
      },
      {
          "a100",
          "NVIDIA A100-style (die + 6 HBM)",
          "Approximate SXM4-class layout: central 26 × 33 mm die (85% of power) with three 7.75 × 11 mm "
          "HBM stacks per side (2.5% each). Geometry is approximate; seeds R″ for bare-die TIM contact "
          "(phase-change pad, no lid), approximate.",
          A100_W,
          A100_D,
          &buildA100,
      },
  };
  return presets;
}

}  // namespace cryo::plate
