// ============================================================================================
// presets_test.cpp — transliteration of the loadPresets describe() block in
// src/engine/plate/plate.test.ts, plus Lane A additions (id order, fraction-sum tolerance,
// rect counts, footprints, every rect inside its footprint) per the N7.1a task spec.
// ============================================================================================
#include <cmath>
#include <limits>
#include <string>

#include "cryo/plate/contact_materials.hpp"
#include "cryo/plate/presets.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
using cryo::plate::loadPresets;

int main() {
  const auto& presets = loadPresets();

  // ---- ids order VERBATIM: ["uniform", "threadripper", "a100", "a100-lidded"]
  //      (plate.test.ts:138) ----
  ct::check(presets.size() == 4, "loadPresets: exactly 4 presets");
  if (presets.size() == 4) {
    ct::check(presets[0].id == "uniform", "loadPresets: presets[0].id == uniform");
    ct::check(presets[1].id == "threadripper", "loadPresets: presets[1].id == threadripper");
    ct::check(presets[2].id == "a100", "loadPresets: presets[2].id == a100");
    ct::check(presets[3].id == "a100-lidded", "loadPresets: presets[3].id == a100-lidded");
  }

  // ---- plate.test.ts: 'has the three required presets with fractions summing to 1' ----
  for (const auto& preset : presets) {
    const auto rects = preset.build(1000);
    double total = 0;
    for (const auto& r : rects) total += r.power;
    // toBeCloseTo(1000, 6): |actual - 1000| < 0.5e-6
    ct::check(std::abs(total - 1000) < 0.5e-6,
               "loadPresets[" + preset.id + "]: fractions sum to totalPower (1000)",
               "got " + std::to_string(total));
    for (const auto& r : rects) {
      ct::check(r.x >= -1e-12, "loadPresets[" + preset.id + "]: rect.x >= -1e-12");
      ct::check(r.y >= -1e-12, "loadPresets[" + preset.id + "]: rect.y >= -1e-12");
      ct::check(r.x + r.w <= preset.footprintW + 1e-12,
                 "loadPresets[" + preset.id + "]: rect.x+w <= footprintW");
      ct::check(r.y + r.d <= preset.footprintD + 1e-12,
                 "loadPresets[" + preset.id + "]: rect.y+d <= footprintD");
    }
  }

  // ---- plate.test.ts: 'threadripper has 1 IO die + 8 CCDs; a100 has 1 die + 6 HBM' ----
  const cryo::plate::LoadPreset* tr = nullptr;
  const cryo::plate::LoadPreset* a100 = nullptr;
  for (const auto& p : presets) {
    if (p.id == "threadripper") tr = &p;
    if (p.id == "a100") a100 = &p;
  }
  ct::check(tr != nullptr, "loadPresets: threadripper found");
  ct::check(a100 != nullptr, "loadPresets: a100 found");
  if (tr != nullptr) {
    const auto rects = tr->build(100);
    ct::check(rects.size() == 9, "threadripper: build(100).length == 9");
    ct::check(!rects.empty() && std::abs(rects[0].power - 15) < 0.5e-9,
               "threadripper: rects[0].power ~ 15");
  }
  if (a100 != nullptr) {
    const auto rects = a100->build(100);
    ct::check(rects.size() == 7, "a100: build(100).length == 7");
    ct::check(!rects.empty() && std::abs(rects[0].power - 85) < 0.5e-9,
               "a100: rects[0].power ~ 85");
  }

  // ============================================================================
  // Lane A additions (task spec, not in plate.test.ts):
  //   - per-preset fraction sums == totalPower within 1e-12·total
  //   - rect counts (1 / 9 / 7)
  //   - footprints
  //   - every rect inside its footprint
  // ============================================================================
  {
    // rect counts
    ct::check(presets[0].build(1000).size() == 1, "uniform: rect count == 1");
    ct::check(presets[1].build(1000).size() == 9, "threadripper: rect count == 9");
    ct::check(presets[2].build(1000).size() == 7, "a100: rect count == 7");
    ct::check(presets[3].build(1000).size() == 7, "a100-lidded: rect count == 7");
  }
  {
    // footprints (byte-verbatim constants from presets.ts)
    ct::check(presets[0].footprintW == 0.04, "uniform: footprintW == 0.04");
    ct::check(presets[0].footprintD == 0.04, "uniform: footprintD == 0.04");
    ct::check(presets[1].footprintW == 0.0754, "threadripper: footprintW == TR_W");
    ct::check(presets[1].footprintD == 0.0585, "threadripper: footprintD == TR_D");
    ct::check(presets[2].footprintW == 0.055, "a100: footprintW == A100_W");
    ct::check(presets[2].footprintD == 0.045, "a100: footprintD == A100_D");
    // a100-lidded reuses the A100 geometry/footprint (same builder, different seeded R″).
    ct::check(presets[3].footprintW == 0.055, "a100-lidded: footprintW == A100_W");
    ct::check(presets[3].footprintD == 0.045, "a100-lidded: footprintD == A100_D");
  }
  {
    // per-preset fraction sums == totalPower within 1e-12*total, and every rect inside
    // its footprint, at a totalPower that is not a round number (exercises real FP paths).
    const double totalPower = 437.125;
    for (const auto& preset : presets) {
      const auto rects = preset.build(totalPower);
      double sum = 0;
      for (const auto& r : rects) sum += r.power;
      ct::check(std::abs(sum - totalPower) <= 1e-12 * totalPower,
                 "loadPresets[" + preset.id + "]: sum == totalPower within 1e-12*total",
                 "got " + std::to_string(sum) + " vs " + std::to_string(totalPower));
      for (const auto& r : rects) {
        const bool inside = r.x >= -1e-12 && r.y >= -1e-12 &&
                             r.x + r.w <= preset.footprintW + 1e-12 &&
                             r.y + r.d <= preset.footprintD + 1e-12;
        ct::check(inside, "loadPresets[" + preset.id + "]: rect inside footprint");
      }
    }
  }

  // ---- Labels byte-verbatim (contract: names/descriptions/labels render in the UI) ----
  ct::check(presets[0].name == "Uniform die 40×40", "uniform: name byte-verbatim");
  ct::check(presets[0].description ==
                "One uniform 40 × 40 mm heat source covering the whole footprint.",
             "uniform: description byte-verbatim");
  ct::check(presets[1].name == "AMD Threadripper-style (8 CCD + IO die)",
             "threadripper: name byte-verbatim");
  ct::check(presets[1].description ==
                "Approximate sTR5-class layout: central 24.8 × 16 mm IO die (15% of power) "
                "flanked by two columns of four 8 × 10.5 mm CCDs (10.625% each). Geometry is "
                "approximate; seeds a MESHED 3 mm Cu IHS lid (solved, not lumped) with split "
                "solder-TIM1 / Kryonaut-TIM2 interfaces. Default power 1400 W (≈ 148.75 W/CCD, "
                "the user operating point) vs the 280 W spec-TDP baseline, approximate.",
             "threadripper: description byte-verbatim");
  ct::check(presets[2].name == "NVIDIA A100-style (die + 6 HBM, bare die)",
             "a100: name byte-verbatim");
  ct::check(presets[2].description ==
                "Approximate SXM4-class layout: central 26 × 33 mm die (85% of power) with "
                "three 7.75 × 11 mm HBM stacks per side (2.5% each). Geometry is approximate; "
                "seeds R″ for bare-die TIM contact (phase-change pad, no lid) — the real SXM4 "
                "package, approximate.",
             "a100: description byte-verbatim");
  ct::check(presets[3].name == "NVIDIA A100-style (die + 6 HBM, lidded)",
             "a100-lidded: name byte-verbatim");
  ct::check(presets[3].description ==
                "Approximate SXM4-class layout: central 26 × 33 mm die (85% of power) with "
                "three 7.75 × 11 mm HBM stacks per side (2.5% each). Geometry is approximate; "
                "seeds a MESHED 2 mm Cu lid (solved, not lumped) with a phase-change pad TIM1 / "
                "Kryonaut TIM2 split, approximating lidded/retrofit modules, "
                "public-datasheet-derived, approximate.",
             "a100-lidded: description byte-verbatim");

  {
    const auto rects = presets[0].build(400);
    ct::check(rects.size() == 1 && rects[0].label.has_value() && *rects[0].label == "die",
               "uniform: rect label == die");
  }
  if (tr != nullptr) {
    const auto rects = tr->build(100);
    ct::check(rects.size() == 9 && rects[0].label.has_value() && *rects[0].label == "IO die",
               "threadripper: rects[0].label == IO die");
    for (int i = 1; i <= 8; i++) {
      const std::string want = "CCD" + std::to_string(i);
      ct::check(static_cast<size_t>(i) < rects.size() && rects[static_cast<size_t>(i)].label.has_value() &&
                     *rects[static_cast<size_t>(i)].label == want,
                 "threadripper: rects[" + std::to_string(i) + "].label == " + want);
    }
  }
  if (a100 != nullptr) {
    const auto rects = a100->build(100);
    ct::check(rects.size() == 7 && rects[0].label.has_value() && *rects[0].label == "GPU die",
               "a100: rects[0].label == GPU die");
    for (int i = 1; i <= 6; i++) {
      const std::string want = "HBM" + std::to_string(i);
      ct::check(static_cast<size_t>(i) < rects.size() && rects[static_cast<size_t>(i)].label.has_value() &&
                     *rects[static_cast<size_t>(i)].label == want,
                 "a100: rects[" + std::to_string(i) + "].label == " + want);
    }
  }

  // ============================================================================
  // E5β/E8β default contact fields — composed FROM the gated contactMaterials table with the
  // SAME expressions as presets.ts (presetContact.test.ts is the web twin; cross-engine value
  // identity rides the table gate + identical arithmetic). E8β (D-E8-6) migrated the lidded
  // packages to the MESHED representation: split TIMs (tim1R/tim2R) + a mesh ihsBlock instead of
  // a lumped contactResistance. A100 BARE-DIE stays lumped; uniform stays stack-free.
  // ============================================================================
  {
    using cryo::plate::composeContactResistance;
    using cryo::plate::contactMaterialById;
    const auto kOf = [](const char* id) {
      const cryo::plate::ContactMaterial* m = contactMaterialById(id);
      return m != nullptr ? m->kWmK : std::numeric_limits<double>::quiet_NaN();
    };
    // Meshed split-TIM areal resistances (one bond line each).
    const double trTim1 = composeContactResistance({{0.1, kOf("indium-solder")}});
    const double trTim2 = composeContactResistance({{0.05, kOf("tg-kryonaut")}});
    const double liddedDieTim1 = composeContactResistance({{0.05, kOf("honeywell-ptm7950")}});
    const double liddedHbmTim1 = composeContactResistance({{0.15, kOf("honeywell-ptm7950")}});
    const double liddedTim2 = composeContactResistance({{0.05, kOf("tg-kryonaut")}});
    // A100 BARE-DIE (unchanged, LUMPED): phase-change pad only, no lid.
    const double dieExpected = composeContactResistance({{0.05, kOf("honeywell-ptm7950")}});
    const double hbmExpected = composeContactResistance({{0.15, kOf("honeywell-ptm7950")}});

    if (tr != nullptr) {
      const auto rects = tr->build(1400);
      ct::check(rects.size() == 9, "tr contact: 9 rects at 1400 W");
      for (const auto& r : rects) {
        ct::check(r.tim1R.has_value() && *r.tim1R == trTim1 && r.tim2R.has_value() &&
                      *r.tim2R == trTim2 && !r.contactResistance.has_value(),
                  "tr contact: rect carries split TIMs, no lumped R″");
      }
      ct::check(std::abs(trTim1 - 1.1628) < 1e-3, "tr contact: TIM1 ~1.1628 K*mm2/W",
                "got " + std::to_string(trTim1));
      ct::check(std::abs(trTim2 - 4.0) < 1e-6, "tr contact: TIM2 == 4.0 K*mm2/W");
      // 3 mm Cu IHS mesh slab over the full package footprint (preset-local origin).
      ct::check(tr->ihsBlock.has_value() && tr->ihsBlock->x == 0 && tr->ihsBlock->y == 0 &&
                    tr->ihsBlock->w == tr->footprintW && tr->ihsBlock->d == tr->footprintD &&
                    tr->ihsBlock->thicknessMm == 3,
                "tr contact: seeds a 3 mm meshed IHS over the footprint");
      ct::check(tr->defaultPower.has_value() && *tr->defaultPower == 1400,
                "tr contact: default power == 1400 W");
    }
    if (a100 != nullptr) {
      const auto rects = a100->build(400);
      ct::check(rects.size() == 7 && rects[0].contactResistance.has_value() &&
                    *rects[0].contactResistance == dieExpected && !rects[0].tim1R.has_value(),
                "a100 contact: die carries the exact LUMPED die compose (no split TIMs)");
      for (size_t i = 1; i < rects.size(); ++i) {
        ct::check(rects[i].contactResistance.has_value() &&
                      *rects[i].contactResistance == hbmExpected && !rects[i].tim1R.has_value(),
                  "a100 contact: HBM" + std::to_string(i) + " carries the exact HBM compose");
      }
      ct::check(!a100->ihsBlock.has_value(), "a100 contact: bare-die, no meshed slab");
      ct::check(std::abs(dieExpected - 5.8824) < 1e-3, "a100 contact: die ~5.8824 K*mm2/W",
                "got " + std::to_string(dieExpected));
      ct::check(std::abs(hbmExpected - 17.6471) < 1e-3, "a100 contact: HBM ~17.6471 K*mm2/W",
                "got " + std::to_string(hbmExpected));
      ct::check(dieExpected != hbmExpected,
                "a100 contact: die and HBM stacks differ (D-E5-4 per-source)");
    }
    // a100-lidded (presets[3]): MESHED — split TIMs (die/HBM differ in TIM1) + a 2 mm mesh lid.
    {
      const auto& lidded = presets[3];
      const auto rects = lidded.build(400);
      ct::check(rects.size() == 7 && rects[0].tim1R.has_value() &&
                    *rects[0].tim1R == liddedDieTim1 && rects[0].tim2R.has_value() &&
                    *rects[0].tim2R == liddedTim2 && !rects[0].contactResistance.has_value(),
                "a100-lidded contact: die carries the exact split TIMs, no lumped R″");
      for (size_t i = 1; i < rects.size(); ++i) {
        ct::check(rects[i].tim1R.has_value() && *rects[i].tim1R == liddedHbmTim1 &&
                      rects[i].tim2R.has_value() && *rects[i].tim2R == liddedTim2 &&
                      !rects[i].contactResistance.has_value(),
                  "a100-lidded contact: HBM" + std::to_string(i) + " carries the split TIMs");
      }
      ct::check(std::abs(liddedDieTim1 - 5.8824) < 1e-3,
                "a100-lidded contact: die TIM1 ~5.8824 K*mm2/W",
                "got " + std::to_string(liddedDieTim1));
      ct::check(std::abs(liddedHbmTim1 - 17.6471) < 1e-3,
                "a100-lidded contact: HBM TIM1 ~17.6471 K*mm2/W",
                "got " + std::to_string(liddedHbmTim1));
      ct::check(liddedDieTim1 != liddedHbmTim1,
                "a100-lidded contact: die and HBM TIM1 differ (D-E5-4 per-source)");
      // 2 mm Cu lid mesh slab over the full A100 footprint.
      ct::check(lidded.ihsBlock.has_value() && lidded.ihsBlock->x == 0 &&
                    lidded.ihsBlock->y == 0 && lidded.ihsBlock->w == lidded.footprintW &&
                    lidded.ihsBlock->d == lidded.footprintD && lidded.ihsBlock->thicknessMm == 2,
                "a100-lidded contact: seeds a 2 mm meshed lid over the footprint");
    }
    {
      const auto rects = presets[0].build(400);
      ct::check(rects.size() == 1 && !rects[0].contactResistance.has_value() &&
                    !rects[0].tim1R.has_value() && !presets[0].ihsBlock.has_value(),
                "uniform: deliberately NO contact stack, no slab");
    }
  }

  return ct::exitCode();
}
