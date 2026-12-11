// ============================================================================================
// controls_panel_wiring_test.cpp — SOURCE CHECK of ui/platelab/controls_panel.cpp.
//
// This test reads the text of the Plate Lab controls panel source (argv[1], passed by CMake as
// ${CMAKE_CURRENT_SOURCE_DIR}/ui/platelab/controls_panel.cpp) and asserts that two pieces of
// wiring are present. It does not run the panel.
//
// What it pins
//   1. The voxel-size field has no minimum and no maximum (both arguments of plateNumberField
//      are std::nullopt) and keeps its error message "Voxel size must be greater than 0 mm.".
//      Resolution is a workload policy, not a UI policy; the engine's finite-positive check and
//      its cell caps govern it.
//   2. The From-cycle jet-drive entry is wired to jetFromCycleAvailability and not to a
//      hardcoded flag. The panel computes both knowable routing conjuncts (cycle-linked source,
//      resolved pool spec) and hands them to the policy; the ImGui entry is disabled by the
//      policy's `enabled`; the tooltip is attached to that disabled item with
//      ImGuiHoveredFlags_AllowWhenDisabled (the plain IsItemHovered() idiom never fires on a
//      disabled item); the same tooltip text also rides an in-panel hint whenever the entry is
//      disabled or selected; and the advisory jetFromCycleDriveNote gets the residual conjunct's
//      stand-in (st.cycleStale). The policy itself is pinned by cryostudio::plate_panel_model.
//   3. E19 no-cap (2026-12-11): there is no default cell cap. The Grid cell cap and Solid cell
//      cap fields are drawn only for a design that carries the key, each with a "Remove cap"
//      button that drops the key and marks inputChanged, so the removal joins the panel's one
//      edit transaction (st.markPlateInputChanged in the epilogue) and is one undoable edit.
//      Their hint is the plan's one sentence; the 64 B/cell hints are gone. The voxel hint
//      appends gridMemoryNote against st.hostMemoryBudget, and the advisor card draws its
//      structural-limit line. The texts themselves are pinned by cryostudio::plate_panel_model.
//
// Why a source check
//   The panel is an ImGui renderer. No headless test can drive it: there is no ImGui harness
//   that clicks a widget, so a hardcoded `Selectable(..., Disabled=false)` or a lost tooltip
//   flag would pass every pure-policy test. Reading the source is the only check that the panel
//   uses the policy. It is deliberately a text match: a rewording of those statements fails here
//   and the test is then edited together with the panel.
//
// History
//   These checks were the native halves of two cases in src/ui/platelab/platePanelModel.test.ts
//   ("leaves voxel resolution unbounded in both panels..." and "BOTH panels drive the option from
//   the policy..."), which read this same source file from the web test tree. They moved here on
//   2026-11-24 ([F] ruling, web freeze step W2) so that no web test reads under native/. Each
//   regular expression and each needle is carried over one for one, with the web test's case name
//   and the comment on the needle as the check's name. Whitespace is normalised before the
//   second group of needles, as in the web test, because the checkout may use CRLF and the
//   statements wrap across lines.
// ============================================================================================
#include <cstdio>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>

#include "golden.hpp"

using cryo::testing::check;

namespace {

std::string readFile(const char* path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// Collapse every run of space, tab, CR and LF to one space (the web test's `norm`).
std::string norm(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  bool inWs = false;
  for (char c : text) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!inWs) out.push_back(' ');
      inWs = true;
    } else {
      out.push_back(c);
      inWs = false;
    }
  }
  return out;
}

bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: controls_panel_wiring_test <path to controls_panel.cpp>\n");
    return 2;
  }
  const std::string raw = readFile(argv[1]);
  check(!raw.empty(), "controls_panel.cpp is readable and not empty", argv[1]);
  if (raw.empty()) return 1;

  // ---- Case 1: leaves voxel resolution unbounded and delegates safety to engine cell caps ----
  {
    const char* kCase = "voxel field: ";
    std::smatch m;
    const std::regex fieldRe(R"re(plateNumberField\(ui, "Voxel size", voxelMm,[\s\S]*?"mm"\))re");
    const bool found = std::regex_search(raw, m, fieldRe);
    check(found, std::string(kCase) + "the voxel-size field call is present");
    if (found) {
      const std::string field = m[0].str();
      check(std::regex_search(field, std::regex(R"re(std::nullopt,\s*std::nullopt)re")),
            std::string(kCase) + "min and max are both std::nullopt (voxel resolution unbounded)",
            field);
    }
    check(contains(raw, "Voxel size must be greater than 0 mm."),
          std::string(kCase) + "keeps the error message 'Voxel size must be greater than 0 mm.'");
  }

  // ---- Case 2: drives the From-cycle option from the policy, not from a hardcoded flag ----
  {
    const char* kCase = "from-cycle drive: ";
    const std::string src = norm(raw);

    // The native gate reads the SAME two conjuncts, asserted as the whole three-declaration
    // block, so a proxy substituted for either one fails (the bare `plate.channels.source ==
    // ...::FromCycle` substring is also the level-from-charge read elsewhere in the file).
    check(contains(src, norm(R"cpp(const bool poolFromCycleSource =
            plate.channels.source == cryo::app::ChannelsSource::FromCycle;
        const bool poolSpecResolved = st.effectiveFloodedSpec().has_value();
        const cryostudio::ui::JetFromCycleAvailability fromCycleAvail =
            cryostudio::ui::jetFromCycleAvailability(poolFromCycleSource, poolSpecResolved);)cpp")),
          std::string(kCase) +
              "the panel computes both routing conjuncts and hands them to jetFromCycleAvailability");

    // The ImGui entry is disabled by that same `enabled`.
    check(contains(src, norm(R"cpp(fromCycleAvail.enabled ? ImGuiSelectableFlags_None
                                                       : ImGuiSelectableFlags_Disabled))cpp")),
          std::string(kCase) + "the ImGui entry is disabled by the policy's own `enabled`");

    // The tooltip is attached to THAT item with AllowWhenDisabled, asserted as the
    // hover-plus-SetTooltip pair: the plain IsItemHovered() idiom never fires on a disabled item.
    check(contains(src, norm(R"cpp(if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", fromCycleAvail.tooltip.c_str());)cpp")),
          std::string(kCase) +
              "the tooltip stays on the disabled entry (IsItemHovered with AllowWhenDisabled, then SetTooltip)");

    // The native panel draws the in-panel hint on the same condition as the web.
    check(contains(src, norm("if (byCycle || !fromCycleAvail.enabled) hintText(fromCycleAvail.tooltip.c_str());")),
          std::string(kCase) + "the in-panel hint is drawn when the entry is disabled or selected");

    // The advisory gets the residual conjunct's stand-in.
    check(contains(src, norm(R"cpp(if (auto note = cryostudio::ui::jetFromCycleDriveNote(jet.drive, poolFromCycleSource,
                                                             poolSpecResolved, st.cycleStale)))cpp")),
          std::string(kCase) + "the advisory is handed the residual conjunct's stand-in (st.cycleStale)");
  }

  // ---- Case 3: E19 no-cap — cap fields only for a present key, with Remove cap ----
  {
    const char* kCase = "no-cap fields: ";
    const std::string src = norm(raw);
    const std::string hint =
        "hintText(\"Set by this design. Runs over it are refused; remove it to run without a cap.\");";
    struct Field { const char* key; const char* label; const char* button; };
    for (const Field& f : {Field{"maxTotalCells", "Grid cell cap", "Remove cap##grid"},
                           Field{"maxSolidCells", "Solid cell cap", "Remove cap##solid"}}) {
      const std::string key = f.key;
      const std::string label = f.label;
      const std::string guard = "if (plate." + key + ".has_value()) { mutedText(\"" + label + "\");";
      const std::size_t at = src.find(guard);
      check(at != std::string::npos,
            std::string(kCase) + label + ": the field is drawn only when plate." + key + " is present");
      // The guarded block: from the guard to the next card comment.
      const std::size_t end = at == std::string::npos ? at : src.find("// ----", at);
      const std::string block =
          at == std::string::npos ? std::string() : src.substr(at, end == std::string::npos ? end : end - at);
      check(contains(block, "plateNumberField(ui, \"" + label + "\", static_cast<double>(*plate." + key + ")"),
            std::string(kCase) + label + ": the field shows the design's own value (no default)");
      check(contains(block, "if (ImGui::SmallButton(\"" + std::string(f.button) + "\")) { plate." + key +
                                ".reset(); inputChanged = true; }"),
            std::string(kCase) + label + ": Remove cap drops the key and marks inputChanged (one edit)");
      check(contains(block, hint), std::string(kCase) + label + ": the hint is the plan's sentence");
    }
    check(contains(src, "if (inputChanged || transition.changed) st.markPlateInputChanged();"),
          std::string(kCase) + "inputChanged joins the panel's one edit transaction");
    check(!contains(raw, "64 B") && !contains(raw, "formatCellMemory") &&
              !contains(raw, "value_or(cryo::plate::MAX_TOTAL_CELLS)") &&
              !contains(raw, "value_or(cryo::plate::MAX_SOLID_CELLS)"),
          std::string(kCase) + "no 64 B/cell hint and no default cap remain in the panel");
    check(contains(src, "if (const std::optional<std::string> memory = gridMemoryNote(*cellEstimate, "
                        "st.hostMemoryBudget)) note += *memory;"),
          std::string(kCase) + "the voxel hint appends the memory note against the run budget");
    check(contains(src, "if (advisor.limitLine.has_value()) warnText(*advisor.limitLine);"),
          std::string(kCase) + "the advisor card draws its structural-limit line");
  }

  return cryo::testing::exitCode();
}
