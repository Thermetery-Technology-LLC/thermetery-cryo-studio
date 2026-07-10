// ============================================================================================
// e2e_design_test — Gate C2 E2E: a WEB-SAVED DESIGN opens natively, solves, matches.
//
//   validation/designs/plate-e0-sample-200w.design.json  (authored in the exact shape
//   serializeDesign / src/store/appStore.ts emits — version 4, app "cryo-studio", plate section)
//       → DesignFile::open   (cryo_core, document-preserving v1..4 reader)
//       → lowerDesign        (cryo_plate, the store→worker lowering port)
//       → simulatePlate      (cryo_plate, the runPlateSim orchestrator)
//       → compared to the WEB's recorded result for the equivalent system case
//         (validation/golden/expected/wasm-cpu/plate-e0-sample-200w.json) within that case's
//         plate NATIVE_GATES (dTmaxK, rjcRelTol).
//
// The design's plate section lowers to the SAME PlateSimInput as the plate-e0-sample-200w case
// (which system_test already gates against the same expected fixture), so the fixture is a valid
// web oracle here. Lossless interchange is proven by save() BYTE-REPRODUCING the on-disk file
// (the web's JSON.stringify(_, 2) shape, untouched ambient/workshop sections preserved).
// COOLPROP-free: the design has channels disabled ⇒ E0 (no sat table).
// ============================================================================================
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/simulate.hpp"
#include "design_file.hpp"  // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)
#include "golden.hpp"

using nlohmann::json;
namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

std::string readText(const std::filesystem::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) throw std::runtime_error("cannot open " + p.string());
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

bool relOk(double a, double e, double tol) { return std::abs(a - e) <= tol * std::max(1.0, std::abs(e)); }

}  // namespace

int main() {
  const std::string caseId = "plate-e0-sample-200w";
  const std::filesystem::path designPath = ct::validationRoot() / "designs" / (caseId + ".design.json");
  const std::string text = readText(designPath);

  // 1) Opens as a valid Cryo Studio design file. -------------------------------------------------
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(text);
  ct::check(opened.ok, "design opens", opened.error);
  ct::check(design.version() == 5, "design version 5 (E4/P1 writer)");
  ct::check(design.app() == "cryo-studio", "design app tag");

  // 2) Lossless interchange. The on-disk design is byte-REPRODUCED by DesignFile::save() — save()
  //    emits exactly the web's JSON.stringify(design, _, 2) shape (2-space indent, no trailing
  //    newline, document order preserved, incl. the untouched ambient/workshop sections the native
  //    app does not model). That equality is the strong lossless-interchange proof, not merely
  //    writer fixed-point.
  const std::string s1 = design.save();
  {
    std::size_t d = 0;
    while (d < s1.size() && d < text.size() && s1[d] == text[d]) ++d;
    const std::string detail = "save()=" + std::to_string(s1.size()) + " B, file=" +
                               std::to_string(text.size()) + " B, first diff @" + std::to_string(d);
    ct::check(s1 == text, "save() byte-reproduces the on-disk design file", detail);
  }
  // …and the writer is a fixed point: re-open save() and save again → identical.
  cryo::DesignFile reopened;
  ct::check(reopened.open(s1).ok, "re-open of saved text");
  ct::check(reopened.save() == s1, "save() idempotent (fixed point)");

  // 3) Lowers to an E0 PlateSimInput (channels disabled ⇒ no sat table). -------------------------
  const cp::DesignLowerResult low = cp::lowerDesign(design);
  ct::check(low.ok, "design lowers", low.error);
  ct::check(!low.needsSatTable, "E0 design needs no sat table");
  ct::check(!low.input.channels.has_value(), "E0 design has no channels");
  ct::check(low.input.material.k == 390.0, "lowered material k = 390");
  ct::check(low.input.hCoolant == 5000.0, "lowered hCoolant = 5000");
  ct::check(low.input.Tcoolant == 250.0, "lowered Tcoolant = 250 (TcoolantManual)");
  ct::check(low.input.voxelSize == 0.001, "lowered voxelSize = 1 mm");
  ct::check(low.input.wettedMode == cryo::WettedMode::InternalChannels, "lowered wettedMode");
  ct::check(low.input.load.sources.size() == 1 && low.input.load.sources[0].power == 200.0,
            "lowered single 200 W source");

  // 4) Solves and matches the web's recorded result within the case's plate gates. ---------------
  const json caseJson = ct::loadSystemCase(caseId);
  const json gates = caseJson.at("toleranceGates").at("plate");
  const double dTmaxK = gates.at("dTmaxK").get<double>();
  const double rjcRelTol = gates.at("rjcRelTol").get<double>();

  const json exWrap = ct::loadSystemExpected(caseId);
  const json& ex = exWrap.at("result");

  const cryo::PlateSimResult r = cp::simulatePlate(low.input, std::nullopt);
  ct::check(r.ok, "native solve ok");
  ct::check(std::abs(r.Tmax - ex.at("Tmax").get<double>()) <= dTmaxK, "Tmax within dTmaxK",
            "native=" + std::to_string(r.Tmax) + " web=" + std::to_string(ex.at("Tmax").get<double>()));
  ct::check(std::abs(r.TbaseAvg - ex.at("TbaseAvg").get<double>()) <= dTmaxK, "TbaseAvg within dTmaxK");
  ct::check(relOk(r.Rjc, ex.at("Rjc").get<double>(), rjcRelTol), "Rjc within rjcRelTol",
            "native=" + std::to_string(r.Rjc) + " web=" + std::to_string(ex.at("Rjc").get<double>()));
  ct::check(relOk(r.totalPower, ex.at("totalPower").get<double>(), 1e-9), "totalPower matches");
  ct::check(relOk(r.wettedArea, ex.at("wettedArea").get<double>(), 1e-9), "wettedArea matches");
  ct::check(static_cast<int>(r.iterations) == ex.at("iterations").get<int>(), "iterations exact",
            "native=" + std::to_string(r.iterations));
  ct::check(r.grid.nx == ex.at("grid").at("nx").get<int>() &&
                r.grid.ny == ex.at("grid").at("ny").get<int>() &&
                r.grid.nz == ex.at("grid").at("nz").get<int>(),
            "grid dims match");

  // Warning-code multiset (E0: none expected). --------------------------------------------------
  std::vector<std::pair<std::string, std::string>> actW, expW;
  for (const cryo::SimWarning& w : r.warnings) actW.emplace_back(w.code, std::string());
  for (const json& c : exWrap.at("warningCodes")) expW.emplace_back(c.get<std::string>(), std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(expW, actW);
  ct::check(wr.pass, "warning codes match web", wr.describe());

  return ct::exitCode();
}
