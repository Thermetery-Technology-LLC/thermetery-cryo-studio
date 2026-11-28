// coolant_fluid_editor_model_test.cpp - E18 2F.4, spec 2F acceptance test 7 ("Custom-fluid
// editor"), CoolProp-free: the editor's draft builds the spec parseCoolantFluidSpec reads from
// coolant-custom-const.fluid.json (name "custom"); a negative density slope gives the 320 K
// ceiling and is refused at an anchor whose 10 K span crosses it, with COOLANT_TABLE_INVALID;
// an invalid draft is never committed (E18 [F] ruling 38); a valid one is one undo step.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "coolant_fluid_json.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/coolant_table.hpp"
#include "ui/platelab/coolant_fluid_editor_model.hpp"

#ifndef CRYO_COOLANT_CUSTOM_CONST_FIXTURE
#error "CRYO_COOLANT_CUSTOM_CONST_FIXTURE must name native/tests/fixtures/coolant-custom-const.fluid.json"
#endif

namespace {

int failures = 0;

void check(bool condition, const char* message, const std::string& detail = {}) {
  if (!condition) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s%s%s\n", message, detail.empty() ? "" : " :: ", detail.c_str());
  }
}

bool contains(const std::optional<std::string>& text, const char* needle) {
  return text.has_value() && text->find(needle) != std::string::npos;
}

using cryostudio::ui::CustomFluidDraft;
using cryostudio::ui::CustomFluidField;

nlohmann::json loadFixture() {
  std::ifstream in(CRYO_COOLANT_CUSTOM_CONST_FIXTURE);
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return nlohmann::json::parse(text);
}

/// Enter the fixture's values field by field, as the editor's blur handler does (SI setter).
CustomFluidDraft enterFixture(const nlohmann::json& fluid) {
  using namespace cryostudio::ui;
  CustomFluidDraft d;
  setCustomFluidValue(d, CustomFluidField::T0, fluid["T0"].get<double>());
  setCustomFluidValue(d, CustomFluidField::Rho0, fluid["rho0"].get<double>());
  setCustomFluidValue(d, CustomFluidField::Cp0, fluid["cp0"].get<double>());
  setCustomFluidValue(d, CustomFluidField::K0, fluid["k0"].get<double>());
  // μ0 through the shown unit (mPa·s), the route the editor's field takes.
  setCustomFluidShown(d, CustomFluidField::Mu0, fluid["mu0"].get<double>() * 1000.0);
  setCustomFluidLabel(d, fluid["label"].get<std::string>());
  return d;
}

/// Test 7, first case: the entered constants equal the parsed fixture fluid, name "custom".
void specEqualsFixture() {
  using namespace cryostudio::ui;
  const nlohmann::json fx = loadFixture();
  const std::optional<cryo::CoolantFluidSpec> parsed = cryo::parseCoolantFluidSpec(fx["fluid"]);
  check(parsed.has_value(), "fixture: the custom fluid parses");
  if (!parsed) return;
  const CustomFluidDraft d = enterFixture(fx["fluid"]);
  const std::optional<cryo::CoolantFluidSpec> spec = customFluidSpec(d);
  check(spec.has_value() && *spec == *parsed, "spec == parseCoolantFluidSpec(fixture.fluid)");
  check(spec.has_value() && spec->name == "custom" && spec->kind == cryo::CoolantFluidKind::Custom,
        "spec: kind custom, name 'custom'");
  check(spec.has_value() && !spec->rhoSlope && !spec->cpSlope && !spec->kSlope &&
            !spec->muLogSlope && !spec->freezeT,
        "spec: a slope stays absent unless typed");
  const CustomFluidVerdict v = customFluidVerdict(d, 300.0, fx["pressure"].get<double>());
  check(v.canCommit && !v.message.has_value() && v.notes.empty(),
        "verdict: the constant fluid passes at 300 K", v.message.value_or(""));
  check(v.ceilingK.has_value() && std::isinf(*v.ceilingK) && v.ceilingText.find("No ceiling") == 0,
        "verdict: no negative slope, no ceiling", v.ceilingText);
  // Seeding the draft from the parsed spec gives it back verbatim (round trip through the editor).
  check(customFluidSpec(customFluidDraftFrom(parsed)) == parsed, "draftFrom: round trip");
}

/// Test 7, second case: rhoSlope −50 at anchors 300 K and 315 K.
void negativeSlopeCeiling() {
  using namespace cryostudio::ui;
  const nlohmann::json fx = loadFixture();
  CustomFluidDraft d = enterFixture(fx["fluid"]);
  setCustomFluidValue(d, CustomFluidField::RhoSlope, -50.0);
  const CustomFluidVerdict at300 = customFluidVerdict(d, 300.0, 2e5);
  check(at300.ceilingK.has_value() && *at300.ceilingK == 320.0, "ceiling: 320 K",
        at300.ceilingK ? std::to_string(*at300.ceilingK) : "<none>");
  check(at300.ceilingText.find("320.00 K") != std::string::npos, "ceiling: printed",
        at300.ceilingText);
  check(at300.canCommit && !at300.message.has_value(), "anchor 300 K: no message",
        at300.message.value_or(""));
  const CustomFluidVerdict at315 = customFluidVerdict(d, 315.0, 2e5);
  check(!at315.canCommit && contains(at315.message, cryo::COOLANT_TABLE_INVALID),
        "anchor 315 K: the text contains COOLANT_TABLE_INVALID", at315.message.value_or("<none>"));
  check(at315.ceilingK == at300.ceilingK, "ceiling does not depend on the anchor");
}

/// The draft is kept until all five required members are set; explicit zeros stay explicit.
void draftRules() {
  using namespace cryostudio::ui;
  CustomFluidDraft d;
  check(customFluidMissing(d).size() == 5 && !customFluidSpec(d), "empty draft: five missing");
  CustomFluidVerdict v = customFluidVerdict(d, 300.0, 2e5);
  check(!v.canCommit && contains(v.message, "Enter T0") && !v.ceilingK && v.ceilingText.empty(),
        "empty draft: the message names what to enter", v.message.value_or(""));
  setCustomFluidValue(d, CustomFluidField::T0, 300.0);
  setCustomFluidValue(d, CustomFluidField::Rho0, 1000.0);
  setCustomFluidValue(d, CustomFluidField::Cp0, 4000.0);
  setCustomFluidValue(d, CustomFluidField::K0, 0.6);
  check(customFluidMissing(d).size() == 1 && !customFluidSpec(d), "four of five: still a draft");
  setCustomFluidValue(d, CustomFluidField::Mu0, 1e-3);
  check(customFluidSpec(d).has_value(), "five of five: a spec");
  // A loaded explicit zero slope stays explicit through the draft.
  cryo::CoolantFluidSpec loaded = *customFluidSpec(d);
  loaded.kSlope = 0.0;
  const std::optional<cryo::CoolantFluidSpec> back = customFluidSpec(customFluidDraftFrom(loaded));
  check(back.has_value() && back->kSlope.has_value() && *back->kSlope == 0.0,
        "a loaded explicit zero stays explicit");
  // Shown units: °C for the temperatures, mPa·s for μ0; a cleared member is absent again.
  setCustomFluidShown(d, CustomFluidField::FreezeT, -10.0);
  check(d.freezeT.has_value() && std::fabs(*d.freezeT - 263.15) < 1e-12, "freezeT from °C");
  setCustomFluidShown(d, CustomFluidField::FreezeT, std::nullopt);
  check(!d.freezeT.has_value(), "a cleared member is absent");
  // A freeze point above the anchor clips the span (a note, not a refusal).
  setCustomFluidValue(d, CustomFluidField::FreezeT, 305.0);
  v = customFluidVerdict(d, 300.0, 2e5);
  check(v.canCommit && v.notes.size() == 1 && v.notes[0].find("COOLANT_TABLE_CLIPPED") == 0,
        "freezeT inside the span: a clipped note", v.notes.empty() ? "" : v.notes[0]);
  // A non-positive viscosity is refused by the builder.
  setCustomFluidValue(d, CustomFluidField::FreezeT, std::nullopt);
  setCustomFluidValue(d, CustomFluidField::Mu0, 0.0);
  v = customFluidVerdict(d, 300.0, 2e5);
  check(!v.canCommit && contains(v.message, cryo::COOLANT_TABLE_INVALID), "mu0 = 0 refused",
        v.message.value_or(""));
  // Labels: blank clears; an over-long label is cut to what the parser keeps.
  setCustomFluidLabel(d, "   ");
  check(!d.label.has_value(), "a blank label is absent");
  setCustomFluidLabel(d, std::string(120, 'x'));
  check(d.label.has_value() && d.label->size() == kCustomFluidLabelMaxBytes,
        "an over-long label is cut to the parser's limit");
}

/// The anchor and the editor view.
void anchorAndView() {
  using namespace cryostudio::ui;
  cryo::app::PlateLoopUI loop;
  loop.enabled = true;
  loop.temperatureManual = 290.0;
  check(customFluidAnchorK(loop) == 290.0, "anchor: no sink ⇒ inlet temperature");
  loop.sink = cryo::SinkSpec{cryo::SinkKind::Setpoint, 258.15, {}, {}};
  check(customFluidAnchorK(loop) == 258.15, "anchor: setpoint ⇒ supplyT");
  loop.sink = cryo::SinkSpec{cryo::SinkKind::EvaporatorUA, {}, 500.0, 250.0};
  check(customFluidAnchorK(loop) == 250.0, "anchor: evaporatorUA ⇒ Tsat");
  loop.sink = cryo::SinkSpec{cryo::SinkKind::FromCycle, {}, {}, {}};
  check(customFluidAnchorK(loop) == 290.0 &&
            customFluidAnchorName(loop).find("fromCycle") != std::string::npos,
        "anchor: fromCycle ⇒ inlet temperature, named");
  const CustomFluidEditorView view = presentCustomFluidEditor(CustomFluidDraft{}, loop);
  check(view.fields.size() == 10 && view.fields.front().field == CustomFluidField::T0 &&
            view.fields.back().field == CustomFluidField::FreezeT,
        "view: ten fields, T0 first, freezeT last");
  check(view.spanText.find("[290.00, 300.00] K") != std::string::npos, "view: the checked span",
        view.spanText);
  check(!view.verdict.canCommit && view.commitButton == "Use this fluid" &&
            view.cancelButton == "Cancel" && view.labelText.empty(),
        "view: an empty draft cannot be used");
  for (const CustomFluidFieldView& f : view.fields)
    check(!f.number.value.has_value() && f.number.clearable, "view: empty fields are clearable");
}

/// E18 [F] ruling 38: an invalid draft is never committed; a valid one is one undo step. A
/// plate.loop.fluid object the parser drops loads as an absent fluid, and the editor opens empty.
void commitRules() {
  using namespace cryostudio::ui;
  cryo::app::AppState st;
  cryo::app::PlateLoopUI loop;
  loop.enabled = true;
  loop.sink = cryo::SinkSpec{cryo::SinkKind::Setpoint, 315.0, {}, {}};
  st.plate.loop = loop;
  const auto depth = [&] { return st.editHistoryStats().undoDepth; };
  const auto gesture = [&](auto&& body) {
    st.beginDocumentEdit();
    auto out = body();
    st.commitDocumentEdit();
    return out;
  };

  // A dropped object (a custom block without mu0) is absent after the load: the editor opens on an
  // empty draft, and "Use" is refused with nothing written.
  const nlohmann::json dropped = {{"kind", "custom"}, {"T0", 300}, {"rho0", 1000}, {"cp0", 4000},
                                  {"k0", 0.6}};
  check(!cryo::parseCoolantFluidSpec(dropped).has_value(), "ruling 38: the parser drops it");
  std::optional<CustomFluidDraft> draft;
  openCustomFluidEditor(st, draft);
  check(draft.has_value() && *draft == CustomFluidDraft{}, "ruling 38: the editor opens empty");
  const std::size_t d0 = depth();
  const std::uint64_t r0 = st.plateInputRevision;
  LoopCommit c = gesture([&] { return commitCustomFluid(st, draft); });
  check(!c.changed && c.refusal.has_value() && !st.plate.loop->fluid.has_value() &&
            depth() == d0 && st.plateInputRevision == r0 && draft.has_value(),
        "an incomplete draft is refused: nothing written, no step, the draft kept",
        c.refusal.value_or("<none>"));

  // Complete but invalid at the loop's anchor (315 K setpoint; the 320 K ceiling is inside the
  // span): refused, nothing written.
  const nlohmann::json fx = loadFixture();
  *draft = enterFixture(fx["fluid"]);
  setCustomFluidValue(*draft, CustomFluidField::RhoSlope, -50.0);
  c = gesture([&] { return commitCustomFluid(st, draft); });
  check(!c.changed && contains(c.refusal, cryo::COOLANT_TABLE_INVALID) &&
            !st.plate.loop->fluid.has_value() && depth() == d0 && st.plateInputRevision == r0,
        "a draft refused at the anchor is not committed", c.refusal.value_or("<none>"));

  // Valid at a 300 K setpoint: one step, one revision, the editor closes.
  st.plate.loop->sink->supplyT = 300.0;
  c = gesture([&] { return commitCustomFluid(st, draft); });
  check(c.changed && !c.refusal && depth() == d0 + 1 && st.plateInputRevision == r0 + 1 &&
            !draft.has_value(),
        "a valid draft is one undo step and closes the editor");
  check(st.undoLabel() == "Edit coolant", "the step's label", st.undoLabel());
  check(st.plate.loop->fluid.has_value() && st.plate.loop->fluid->rhoSlope == -50.0 &&
            st.plate.loop->fluid->name == "custom",
        "the committed fluid is the draft's spec");

  // Re-opening shows the stored fluid; committing it unchanged writes nothing and closes.
  openCustomFluidEditor(st, draft);
  check(draft.has_value() && customFluidSpec(*draft) == st.plate.loop->fluid,
        "re-open: the draft is the stored fluid");
  c = gesture([&] { return commitCustomFluid(st, draft); });
  check(!c.changed && !c.refusal && depth() == d0 + 1 && !draft.has_value(),
        "unchanged: nothing written, the editor closes");

  // Undo restores the absent fluid.
  st.undoEdit();
  check(!st.plate.loop->fluid.has_value(), "undo: the fluid is absent again");

  // No loop block: nothing.
  cryo::app::AppState none;
  std::optional<CustomFluidDraft> d2;
  openCustomFluidEditor(none, d2);
  check(!d2.has_value(), "no loop block: the editor does not open");
}

}  // namespace

int main() {
  specEqualsFixture();
  negativeSlopeCeiling();
  draftRules();
  anchorAndView();
  commitRules();
  if (failures == 0) std::printf("coolant_fluid_editor_model_test: all checks passed\n");
  return failures == 0 ? 0 : 1;
}
