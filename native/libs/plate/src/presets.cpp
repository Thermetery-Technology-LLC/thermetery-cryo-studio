// presets.cpp — load-map presets (1:1 port of src/engine/plate/presets.ts). See presets.hpp.
//
// Layout constants are kept as the same arithmetic expressions as the web source (not
// collapsed to decimals) for exact FP parity. Labels/names/descriptions are byte-verbatim.
#include "cryo/plate/presets.hpp"

#include <limits>

#include "cryo/plate/contact_materials.hpp"

namespace cryo::plate {

namespace {

// --- E5β/E8β default contact stacks (K·mm²/W) -------------------------------
// 1:1 of presets.ts: k values FROM the gated contactMaterials table, the SAME layer lists
// through the same composeContactResistance — cross-engine value identity rides the table
// gate + identical arithmetic. Bond lines are class-typical estimates, not measurements.
//
// E8β (D-E8-6): the lidded packages migrate to the MESHED representation — the Cu IHS/lid is now
// a mesh slab (LoadPreset.ihsBlock), so each on-slab source carries the SPLIT TIMs tim1R (die→IHS)
// and tim2R (IHS→plate) instead of a single lumped contactResistance. A100 BARE-DIE stays lumped.
double kOf(std::string_view id) {
  const ContactMaterial* m = contactMaterialById(id);
  return m != nullptr ? m->kWmK : std::numeric_limits<double>::quiet_NaN();
}

/// One TIM bond line's split areal resistance (K·mm²/W) = t/k·1e3, composed from the gated table.
double timSplitR(double thicknessMm, std::string_view id) {
  return composeContactResistance({{thicknessMm, kOf(id)}});
}

/// Contact fields applied to a preset rect — lumped `{contactResistance}` (bare-die) or split
/// `{tim1R, tim2R}` (meshed lidded). Mirror of presets.ts `ContactFields`.
struct ContactFields {
  std::optional<double> contactResistance{};
  std::optional<double> tim1R{};
  std::optional<double> tim2R{};
};
void applyContact(cryo::HeatSourceRect& r, const ContactFields& c) {
  r.contactResistance = c.contactResistance;
  r.tim1R = c.tim1R;
  r.tim2R = c.tim2R;
}

/// Threadripper MESHED package: solder-TIM1 (0.1 mm) below a 3 mm Cu mesh IHS lid, Kryonaut
/// TIM2 (0.05 mm) above the plate. One lid — the same split TIMs for the IO die and every CCD.
double trTim1R() { return timSplitR(0.1, "indium-solder"); }  // ≈ 1.16 (die→IHS)
double trTim2R() { return timSplitR(0.05, "tg-kryonaut"); }   //  4.00 (IHS→plate)

/// A100 BARE-DIE stack (Gate-β review data MINOR-1, corrected 2026-07-16): the real GA100
/// package (SXM4 and PCIe) has NO lid — the cold plate contacts the exposed die and HBM stacks
/// directly through TIM. Phase-change pad only: die 0.05 mm bond line; HBM 0.15 mm (the die is
/// taller than the HBM stacks, so the pad fills a larger gap there — hence HBM's higher R″,
/// the D-E5-4 per-source contract in action). Stays LUMPED (no lid to mesh).
double a100DieContactR() {
  return composeContactResistance({{0.05, kOf("honeywell-ptm7950")}});  // ≈ 5.88 K·mm²/W
}
double a100HbmContactR() {
  return composeContactResistance({{0.15, kOf("honeywell-ptm7950")}});  // ≈ 17.65 K·mm²/W
}

/// A100 LIDDED MESHED variant: the bare-die phase-change pad (TIM1: die 0.05 / HBM 0.15 mm) below
/// a 2 mm Cu mesh lid, Kryonaut TIM2 (0.05 mm) second interface. Split TIMs; the slab is solved.
/// Public-datasheet-derived and APPROXIMATE exactly like the bare-die default. 1:1 of presets.ts.
double a100LiddedDieTim1R() { return timSplitR(0.05, "honeywell-ptm7950"); }  // ≈ 5.88 (die→lid)
double a100LiddedHbmTim1R() { return timSplitR(0.15, "honeywell-ptm7950"); }  // ≈ 17.65 (HBM→lid)
double a100LiddedTim2R() { return timSplitR(0.05, "tg-kryonaut"); }           //  4.00 (lid→plate)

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
  const ContactFields contact{std::nullopt, trTim1R(), trTim2R()};  // meshed split TIMs
  cryo::HeatSourceRect io{(TR_W - TR_IO_W) / 2, (TR_D - TR_IO_D) / 2, TR_IO_W, TR_IO_D,
                          TR_IO_FRACTION * totalPower, std::string("IO die")};
  applyContact(io, contact);
  std::vector<cryo::HeatSourceRect> rects = {io};
  const double colCenters[2] = {TR_W / 2 - TR_COL_OFFSET, TR_W / 2 + TR_COL_OFFSET};
  const double pitch = TR_CCD_D + TR_CCD_GAP;
  const double yStart = (TR_D - (4 * TR_CCD_D + 3 * TR_CCD_GAP)) / 2;
  int n = 0;
  for (double cx : colCenters) {
    for (int row = 0; row < 4; row++) {
      n++;
      cryo::HeatSourceRect ccd{cx - TR_CCD_W / 2, yStart + row * pitch, TR_CCD_W, TR_CCD_D,
                               TR_CCD_FRACTION * totalPower, std::string("CCD") + std::to_string(n)};
      applyContact(ccd, contact);
      rects.push_back(ccd);
    }
  }
  return rects;
}

/// sTR5-class Cu IHS lid: 3 mm over the FULL package footprint (preset-local origin).
constexpr cryo::IhsBlockSpec TR_IHS{0, 0, TR_W, TR_D, 3};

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

// Shared A100 geometry (die + 6 HBM); the two variants differ ONLY in the seeded contact fields,
// so the layout literals live here once and both builders pass their own die/HBM contact — a
// lumped `{contactResistance}` (bare-die) or split `{tim1R, tim2R}` (lidded meshed). 1:1 of
// presets.ts buildA100Variant.
std::vector<cryo::HeatSourceRect> buildA100Variant(double totalPower, const ContactFields& dieC,
                                                   const ContactFields& hbmC) {
  const double dieX = (A100_W - A100_DIE_W) / 2;
  const double dieY = (A100_D - A100_DIE_D) / 2;
  cryo::HeatSourceRect die{dieX,           dieY, A100_DIE_W, A100_DIE_D,
                           A100_DIE_FRACTION * totalPower, std::string("GPU die")};
  applyContact(die, dieC);
  std::vector<cryo::HeatSourceRect> rects = {die};
  const double leftX = dieX - A100_GAP - A100_HBM_W;
  const double rightX = dieX + A100_DIE_W + A100_GAP;
  const double pitch = A100_HBM_D + A100_GAP;
  const double yStart = (A100_D - (3 * A100_HBM_D + 2 * A100_GAP)) / 2;
  int n = 0;
  for (double hx : {leftX, rightX}) {
    for (int row = 0; row < 3; row++) {
      n++;
      cryo::HeatSourceRect hbm{hx, yStart + row * pitch, A100_HBM_W, A100_HBM_D,
                               A100_HBM_FRACTION * totalPower, std::string("HBM") + std::to_string(n)};
      applyContact(hbm, hbmC);
      rects.push_back(hbm);
    }
  }
  return rects;
}

std::vector<cryo::HeatSourceRect> buildA100(double totalPower) {
  return buildA100Variant(totalPower, ContactFields{a100DieContactR(), std::nullopt, std::nullopt},
                          ContactFields{a100HbmContactR(), std::nullopt, std::nullopt});
}
std::vector<cryo::HeatSourceRect> buildA100Lidded(double totalPower) {
  return buildA100Variant(
      totalPower, ContactFields{std::nullopt, a100LiddedDieTim1R(), a100LiddedTim2R()},
      ContactFields{std::nullopt, a100LiddedHbmTim1R(), a100LiddedTim2R()});
}

/// A100-lidded Cu lid: 2 mm over the FULL A100 package footprint (preset-local origin).
constexpr cryo::IhsBlockSpec A100_IHS{0, 0, A100_W, A100_D, 2};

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
          "Approximate sTR5-class layout: central 24.8 × 16 mm IO die (15% of power) flanked by two "
          "columns of four 8 × 10.5 mm CCDs (10.625% each). Geometry is approximate; seeds a MESHED "
          "3 mm Cu IHS lid (solved, not lumped) with split solder-TIM1 / Kryonaut-TIM2 interfaces. "
          "Default power 1400 W (≈ 148.75 W/CCD, the user operating point) vs the 280 W spec-TDP "
          "baseline, approximate.",
          TR_W,
          TR_D,
          &buildThreadripper,
          1400.0,
          TR_IHS,
      },
      {
          "a100",
          "NVIDIA A100-style (die + 6 HBM, bare die)",
          "Approximate SXM4-class layout: central 26 × 33 mm die (85% of power) with three 7.75 × 11 mm "
          "HBM stacks per side (2.5% each). Geometry is approximate; seeds R″ for bare-die TIM contact "
          "(phase-change pad, no lid) — the real SXM4 package, approximate.",
          A100_W,
          A100_D,
          &buildA100,
      },
      {
          "a100-lidded",
          "NVIDIA A100-style (die + 6 HBM, lidded)",
          "Approximate SXM4-class layout: central 26 × 33 mm die (85% of power) with three 7.75 × 11 mm "
          "HBM stacks per side (2.5% each). Geometry is approximate; seeds a MESHED 2 mm Cu lid (solved, "
          "not lumped) with a phase-change pad TIM1 / Kryonaut TIM2 split, approximating lidded/retrofit "
          "modules, public-datasheet-derived, approximate.",
          A100_W,
          A100_D,
          &buildA100Lidded,
          std::nullopt,
          A100_IHS,
      },
  };
  return presets;
}

}  // namespace cryo::plate
