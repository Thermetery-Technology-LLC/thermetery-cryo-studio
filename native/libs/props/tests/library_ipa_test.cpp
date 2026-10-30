// ============================================================================================
// library_ipa_test (labels cpu;props) — E15/M0 acceptance (iv): the `library` IPA table
// reproduces the eight bath_ipa_props.cpp knots EXACTLY (`==` on ρ, μ, k, cp against the bath's
// own byte-frozen ipaLiquidStateAt) and freezeT == 184; plus the span rules (endpoint knots by
// the bath's linear interpolation, band clipping with COOLANT_TABLE_CLIPPED, unknown name).
// CoolProp-FREE.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <string>

#include "bath_ipa_props.hpp"  // cryo::plate::ipaLiquidStateAt (libs/plate/src, the frozen copy)
#include "cryo/coolant_table.hpp"
#include "test_util.hpp"

using cryotest::check;

namespace {

bool hasCode(const std::vector<cryo::SimWarning>& ws, const char* code) {
  for (const auto& w : ws)
    if (w.code == code) return true;
  return false;
}

void fullBand() {
  cryo::CoolantFluidSpec spec;
  spec.kind = cryo::CoolantFluidKind::Library;
  spec.name = "IPA";
  const cryo::CoolantTableBuild b = cryo::buildLibraryCoolantTable(spec, 1e5, 184.0, 300.0);
  check(b.table.has_value(), "ipa: full band builds");
  check(b.warnings.empty(), "ipa: full band emits no warning");
  check(b.domeless, "ipa: dome-less");
  if (!b.table) return;
  const cryo::LiquidPropTable& t = *b.table;
  const double knots[8] = {184, 195, 210, 230, 250, 270, 290, 300};
  check(t.T.size() == 8, "ipa: exactly the eight knots");
  for (std::size_t i = 0; i < t.T.size() && i < 8; ++i) {
    check(t.T[i] == knots[i], "ipa: knot T == bath knot " + std::to_string(i));
    const cryo::plate::BathLiquidState s = cryo::plate::ipaLiquidStateAt(t.T[i]);
    check(t.rho[i] == s.rho, "ipa: rho == bath knot " + std::to_string(i));
    check(t.mu[i] == s.mu, "ipa: mu == bath knot " + std::to_string(i));
    check(t.k[i] == s.k, "ipa: k == bath knot " + std::to_string(i));
    check(t.cp[i] == s.cp, "ipa: cp == bath knot " + std::to_string(i));
  }
  check(t.freezeT.has_value() && *t.freezeT == 184.0, "ipa: freezeT == 184");
  check(t.Tsat == 300.0, "ipa: Tsat is the band top (validity ceiling) == 300");
  check(t.fluid == "IPA", "ipa: table fluid name");
  check(t.pressure == 1e5, "ipa: pressure carried");
  // Trapezoid h recomputed independently from the bath cp knots.
  double h = 0;
  check(t.h[0] == 0.0, "ipa: h(first knot) == 0");
  for (std::size_t i = 1; i < t.T.size(); ++i) {
    const double cpa = cryo::plate::ipaLiquidStateAt(t.T[i - 1]).cp;
    const double cpb = cryo::plate::ipaLiquidStateAt(t.T[i]).cp;
    h += 0.5 * (cpa + cpb) * (t.T[i] - t.T[i - 1]);
    check(t.h[i] == h, "ipa: trapezoid h == at knot " + std::to_string(i));
    check(t.h[i] > t.h[i - 1], "ipa: h ascending");
  }
}

void interiorSpan() {
  cryo::CoolantFluidSpec spec;
  spec.kind = cryo::CoolantFluidKind::Library;
  spec.name = "IPA";
  const cryo::CoolantTableBuild b = cryo::buildLibraryCoolantTable(spec, 2e5, 200.0, 280.0);
  check(b.table.has_value() && b.warnings.empty(), "ipa span: builds without warning");
  if (!b.table) return;
  const cryo::LiquidPropTable& t = *b.table;
  check(t.T.size() == 6, "ipa span: endpoints + the four interior knots");
  check(t.T.front() == 200.0 && t.T.back() == 280.0, "ipa span: endpoints are the span");
  const cryo::plate::BathLiquidState s200 = cryo::plate::ipaLiquidStateAt(200.0);
  check(t.rho.front() == s200.rho && t.mu.front() == s200.mu && t.k.front() == s200.k &&
            t.cp.front() == s200.cp,
        "ipa span: endpoint values are the bath's linear interpolation");
  check(t.h.front() == 0.0, "ipa span: h anchored at the span floor");
}

void clippedAndUnknown() {
  cryo::CoolantFluidSpec spec;
  spec.kind = cryo::CoolantFluidKind::Library;
  spec.name = "IPA";
  const cryo::CoolantTableBuild b = cryo::buildLibraryCoolantTable(spec, 1e5, 150.0, 320.0);
  check(b.table.has_value(), "ipa clip: still builds");
  check(hasCode(b.warnings, cryo::COOLANT_TABLE_CLIPPED), "ipa clip: COOLANT_TABLE_CLIPPED");
  if (b.table) check(b.table->T.size() == 8 && b.table->T.front() == 184.0 && b.table->T.back() == 300.0,
                     "ipa clip: clipped to the band");

  const cryo::CoolantTableBuild outside = cryo::buildLibraryCoolantTable(spec, 1e5, 100.0, 150.0);
  check(!outside.table.has_value() && hasCode(outside.warnings, cryo::COOLANT_TABLE_INVALID),
        "ipa outside band: COOLANT_TABLE_INVALID, no table");

  spec.name = "Glycerol";
  const cryo::CoolantTableBuild unknown = cryo::buildLibraryCoolantTable(spec, 1e5, 200.0, 280.0);
  check(!unknown.table.has_value() && hasCode(unknown.warnings, cryo::COOLANT_FLUID_UNKNOWN),
        "ipa unknown: COOLANT_FLUID_UNKNOWN, no table");

  // The registry carries the entry the selector offers.
  bool found = false;
  for (const cryo::CoolantLibraryEntry& e : cryo::coolantLibrary())
    if (e.kind == cryo::CoolantFluidKind::Library && e.name == "IPA") found = true;
  check(found, "registry: library IPA entry present");
  check(cryo::coolantLibrary().front().kind == cryo::CoolantFluidKind::CoolProp &&
            cryo::coolantLibrary().front().name == "Water",
        "registry: Water first (the shipped default)");
}

}  // namespace

int main() {
  fullBand();
  interiorSpan();
  clippedAndUnknown();
  return cryotest::summary("props::library_ipa");
}
