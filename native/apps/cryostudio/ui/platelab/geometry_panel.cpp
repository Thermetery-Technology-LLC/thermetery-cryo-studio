// ============================================================================================
// Native Plate Lab Geometry card -- the MeshPanel.tsx renderer and its STL actions.
// ============================================================================================
#include "plate_panels.hpp"

#include "plate_panel_model.hpp"
#include "plate_panel_widgets.hpp"

#include "../ui_scale.hpp"

#include <imgui.h>

#include <cstdint>
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/plate_geometry.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/app/units.hpp"
#include "cryo/plate/cold_plate_generator.hpp"  // E18 2A.4: ColdPlatePattern, ColdPlateSpec
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"        // generateSamplePlate
#include "cryo/plate/stl.hpp"           // parseSTL, scaleMesh
#include "cryo/types.hpp"

namespace cryostudio::ui {

using namespace plate_panel_detail;

namespace {

// The path's filename component (the web uses File.name; a native open-dialog gives a full
// path). Handles both path separators.
std::string filenameOf(const std::string& path) {
  const std::size_t pos = path.find_last_of("/\\");
  return pos == std::string::npos ? path : path.substr(pos + 1);
}

void importStlFile(cryo::app::AppState& st, PlateLabUiState& ui, const std::string& path) {
  const std::string fileName = filenameOf(path);
  ui.geoError = std::nullopt;
  try {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open file");
    if (std::filesystem::file_size(path) > cryo::app::kMaxGeometryFileBytes)
      throw std::runtime_error("STL exceeds the 512 MiB safety limit");
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                      std::istreambuf_iterator<char>());
    cryo::TriangleMesh mesh = cryo::plate::parseSTL(bytes);
    if (mesh.positions.empty()) throw std::runtime_error("the file contains no triangles");
    const double factor = meshUnitFactor(ui.stlUnit);
    if (factor != 1.0) mesh = cryo::plate::scaleMesh(mesh, factor);
    // Mirror the keepSettings test AppState::importPlateMesh runs internally (app_state.cpp) so
    // we know, BEFORE the call, whether this landing is fresh (no saved/prior settings survive
    // it) or a re-import that keeps a matching name's settings.
    const bool keepSettings = st.plate.rawImport != nullptr ||
        (st.plate.expectedMeshName.has_value() && *st.plate.expectedMeshName == fileName) ||
        (st.plate.meshName.has_value() && *st.plate.meshName == fileName);
    // E4/P1: route through the import pipeline (rotate/split/hide/center) instead of the raw
    // setPlateMesh -- importPlateMesh keeps a matching saved meshImport (expectedMeshName /
    // current meshName) and derives rawImport/bodies for the Geometry card's body list.
    st.importPlateMesh(std::make_shared<const cryo::TriangleMesh>(std::move(mesh)), fileName);
    // Users overwhelmingly wire the load face to -y, so a FRESH import (never a re-import that
    // kept saved/prior settings) defaults there instead of the engine's -z identity -- the common
    // case then needs no manual combo flip. Only fires when importPlateMesh itself reset to
    // identity settings above; a saved design's stored loadFace is untouched.
    if (!keepSettings) {
      cryo::app::MeshImportSettings next = st.plate.meshImport;
      next.loadFace = cryo::app::LoadFace::NegY;
      st.setMeshImport(next);
    }
  } catch (const std::exception& e) {
    ui.geoError = "Couldn't read \"" + fileName + "\" as STL — " + e.what();
  }
}

// E18 / spec 2A (step 2A.4): the "Cold plate parameters" card's state. The panel model is pure;
// this is the one place that keeps what the card needs between frames: the refused draft (an
// invalid spec never replaces the plate, and the card keeps what the user typed) and the
// generator status, which generates the plate and may voxelize it, so it is recomputed only when
// an input it reads changes. The cache holds the meshes it was computed for, so a freed and
// reallocated mesh can never look unchanged.
struct ColdPlateCardState {
  ColdPlateCardDraft draft;
  bool haveStatus{false};
  std::shared_ptr<const cryo::TriangleMesh> mesh;
  std::shared_ptr<const cryo::TriangleMesh> rawImport;
  double voxelSize{0};
  std::optional<cryo::DiscretizationMode> mode;
  cryo::WettedMode wettedMode{};
  std::optional<cryo::PortRegion> inlet;
  std::optional<cryo::PortRegion> outlet;
  std::string blockText;
  cryo::app::AppState::ColdPlateGeneratorStatus status;
};

ColdPlateCardState& coldPlateCardState() {
  static ColdPlateCardState state;
  return state;
}

const cryo::app::AppState::ColdPlateGeneratorStatus& cachedColdPlateStatus(
    ColdPlateCardState& cs, const cryo::app::AppState& st) {
  const cryo::app::PlateLabState& p = st.plate;
  std::optional<cryo::DiscretizationMode> mode;
  if (p.discretization) mode = p.discretization->mode;
  std::string blockText = coldPlateBlockText(p.generator);
  const bool same = cs.haveStatus && cs.mesh == p.mesh && cs.rawImport == p.rawImport &&
                    cs.voxelSize == p.voxelSize && cs.mode == mode &&
                    cs.wettedMode == p.wettedMode && samePortRegion(cs.inlet, p.channels.inlet) &&
                    samePortRegion(cs.outlet, p.channels.outlet) && cs.blockText == blockText;
  if (!same) {
    cs.haveStatus = true;
    cs.mesh = p.mesh;
    cs.rawImport = p.rawImport;
    cs.voxelSize = p.voxelSize;
    cs.mode = mode;
    cs.wettedMode = p.wettedMode;
    cs.inlet = p.channels.inlet;
    cs.outlet = p.channels.outlet;
    cs.blockText = std::move(blockText);
    cs.status = st.coldPlateGeneratorStatus();
  }
  return cs.status;
}

void drawColdPlateCard(cryo::app::AppState& st, PlateLabUiState& ui) {
  ColdPlateCardState& cs = coldPlateCardState();
  dropStaleColdPlateDraft(cs.draft, st.plate.generator);
  if (!st.plate.generator) return;
  const cryo::app::AppState::ColdPlateGeneratorStatus& status = cachedColdPlateStatus(cs, st);

  ColdPlateCardInput input;
  input.block = *st.plate.generator;
  input.draft = cs.draft.spec;  // dropStaleColdPlateDraft kept it only for this block
  const auto& disc = st.plate.discretization;
  input.adaptive = disc && disc->mode == cryo::DiscretizationMode::Adaptive;
  input.cellSize = input.adaptive ? (disc->adaptive ? disc->adaptive->minCellSize : 0.0)
                                  : st.plate.voxelSize;
  input.plateMatchesParameters = status.matchesParameters;
  input.hasMesh = st.plate.mesh != nullptr;
  input.plateIsSample = input.hasMesh && !st.plate.rawImport &&
                        st.plate.meshName == std::optional<std::string>(cryo::plate::kSampleMeshName);
  input.voidRefusal = status.voidRefusal;
  input.notice = st.plate.generatorNotice;
  const ColdPlateCardPresentation card = coldPlateCardPresentation(input);

  std::optional<cryo::plate::ColdPlateSpec> attempt;
  bool detach = false;
  bool regenerate = false;
  {
    const ObjectCard object("##cold-plate-parameters", card.title);
    if (card.readOnly) {
      warnText(card.readOnlyReason);
    } else {
      mutedText(card.patternLabel);
      const std::optional<cryo::plate::ColdPlateSpec> base =
          coldPlateEditBase(cs.draft, st.plate.generator);
      bool errorShown = false;
      for (const ColdPlateCardField& field : card.fields) {
        ImGui::PushID(static_cast<int>(field.field));
        mutedText(field.label);
        if (const std::optional<double> v = plateNumberField(
                ui, "##cold-plate-field", field.value, field.digits, std::nullopt, std::nullopt,
                field.unit.c_str(), !field.enabled, -1.0f, field.limits.c_str());
            v.has_value() && base.has_value()) {
          attempt = withColdPlateField(attempt.value_or(*base), field.field, *v);
        }
        if (field.error) {
          errorText(*field.error);
          errorShown = true;
        }
        ImGui::PopID();
      }
      for (const ColdPlateCardChoice& choice : card.choices) {
        ImGui::PushID(100 + static_cast<int>(choice.field));
        mutedText(choice.label);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (!choice.enabled) ImGui::BeginDisabled();
        const std::string& current = choice.options[static_cast<std::size_t>(choice.selected)];
        if (ImGui::BeginCombo("##choice", current.c_str())) {
          for (std::size_t i = 0; i < choice.options.size(); ++i) {
            const bool selected = static_cast<int>(i) == choice.selected;
            if (ImGui::Selectable(choice.options[i].c_str(), selected) && !selected &&
                base.has_value()) {
              attempt = withColdPlateChoice(attempt.value_or(*base), choice.field,
                                            static_cast<int>(i));
            }
          }
          ImGui::EndCombo();
        }
        if (!choice.enabled) ImGui::EndDisabled();
        ImGui::PopID();
      }
      if (card.error && !errorShown) errorText(*card.error);
      if (!card.readouts.empty() &&
          ImGui::BeginTable("##cold-plate-readouts", 2, ImGuiTableFlags_SizingStretchProp)) {
        for (const ColdPlateCardReadout& r : card.readouts) resRow(r.label, r.value);
        ImGui::EndTable();
      }
      if (card.twoCellHint) warnText(*card.twoCellHint);
      if (card.adaptiveCellNote) hintText(*card.adaptiveCellNote);
      if (card.serpentineNotice) hintText(*card.serpentineNotice);
      hintText(card.portHint);
    }
    if (card.voidRefusal) errorText(*card.voidRefusal);
    if (card.notice) hintText(*card.notice);
    if (card.canDetach) {
      if (ImGui::Button(card.detachLabel.c_str())) detach = true;
      if (ImGui::IsItemHovered()) wrappedTooltip(card.detachTooltip);
    }
    if (card.showRegenerate) {
      ImGui::SameLine();
      if (ImGui::Button(card.regenerateLabel.c_str())) regenerate = true;
      if (ImGui::IsItemHovered()) wrappedTooltip(card.regenerateTooltip);
    }
  }
  // Mutations after the card closes: each is one user mutator, so the shell's transaction makes
  // it one undo step. An invalid spec changes nothing; the card keeps it as the draft. An attempt
  // that is the stored spec (a value typed back after a refusal) calls no mutator: no empty undo
  // step, the result kept; only the refused draft goes.
  if (attempt && coldPlateEditOutcome(st.plate.generator, *attempt) ==
                     ColdPlateEditOutcome::Unchanged) {
    cs.draft = ColdPlateCardDraft{};
  } else if (attempt) {
    const bool refused = st.applyColdPlateGenerator(*attempt).has_value();
    recordColdPlateEdit(cs.draft, st.plate.generator, *attempt, refused);
  } else if (regenerate) {
    (void)st.regenerateColdPlate();
  } else if (detach) {
    st.detachColdPlateGenerator();
    cs.draft = ColdPlateCardDraft{};
  }
}

void useSamplePlate(cryo::app::AppState& st, PlateLabUiState& ui) {
  ui.geoError = std::nullopt;
  try {
    cryo::TriangleMesh mesh = cryo::plate::generateSamplePlate();
    st.setPlateMesh(std::make_shared<const cryo::TriangleMesh>(std::move(mesh)),
                     std::string(cryo::plate::kSampleMeshName));
  } catch (const std::exception& e) {
    ui.geoError = std::string("Sample plate unavailable — ") + e.what();
  }
}

}  // namespace

void drawGeometryPanel(cryo::app::AppState& st, PlateLabUiState& ui,
                       const PlateLabActions& actions, bool& persistCamera) {
  beginCardGroup();
  mutedText("Geometry");

  mutedText("STL units");
  ImGui::PushID("stl-unit");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::BeginCombo("##c", meshUnitLabel(ui.stlUnit))) {
    if (ImGui::Selectable("mm (typical CAD export)", ui.stlUnit == MeshUnit::Mm)) {
      ui.stlUnit = MeshUnit::Mm;
    }
    if (ImGui::Selectable("inch", ui.stlUnit == MeshUnit::Inch)) ui.stlUnit = MeshUnit::Inch;
    if (ImGui::Selectable("m", ui.stlUnit == MeshUnit::M)) ui.stlUnit = MeshUnit::M;
    ImGui::EndCombo();
  }
  ImGui::PopID();

  const float btnW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
  // Deviation (4): the native dialog + parseSTL are synchronous -- no "Reading..." busy state.
  if (ImGui::Button("Import STL…", ImVec2(btnW, 0.0f))) {
    if (const std::optional<std::string> path = actions.openStlDialog()) {
      importStlFile(st, ui, *path);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Use sample plate", ImVec2(btnW, 0.0f))) {
    useSamplePlate(st, ui);
  }
  // E18 / spec 2A (step 2A.4): "New cold plate" (Parallel or Serpentine), one undo step.
  if (ImGui::Button("New cold plate", ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
    ImGui::OpenPopup("##new-cold-plate");
  if (ImGui::IsItemHovered())
    wrappedTooltip("Build a liquid cold plate from typed dimensions, with ports, single-phase "
                   "water and a die. Parallel bores solve on Adaptive; a serpentine on Uniform.");
  if (ImGui::BeginPopup("##new-cold-plate")) {
    std::optional<cryo::plate::ColdPlatePattern> pattern;
    if (ImGui::Selectable("Parallel")) pattern = cryo::plate::ColdPlatePattern::Parallel;
    if (ImGui::Selectable("Serpentine")) pattern = cryo::plate::ColdPlatePattern::Serpentine;
    ImGui::EndPopup();
    if (pattern) {
      ui.geoError = std::nullopt;
      st.createColdPlate(*pattern);
    }
  }

  // E7δ: parametric design presets (MeshPanel.tsx "Load design preset"). A one-shot combo that
  // seeds the mesh + bath cooling mode + interior cavity seal.
  mutedText("Load design preset");
  ImGui::PushID("design-preset");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::BeginCombo("##c", "Choose a design…")) {
    for (const cryo::app::PlateDesignPreset& preset : cryo::app::plateDesignPresets()) {
      // Interactive native creation uses the qualified method policy; implicit reference
      // APIs and authoritative file loading retain their legacy/default semantics.
      if (ImGui::Selectable(preset.name.c_str(), false))
        st.loadPlateDesignPreset(preset.id,cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", preset.description.c_str());
    }
    ImGui::EndCombo();
  }
  ImGui::PopID();
  // Twin of MeshPanel.tsx's hint, byte-for-byte. It has to name all THREE preset families now
  // (E12β review A4): the E7δ pots, the E7β waterblocks, and the flooded pools, which seed a
  // manual pool source, the level keys and — for the jet variant — a whole jet array.
  hintText("Design presets rebuild the mesh and seed their cooling mode: a pot's bath keys and "
           "interior cavity seal, a waterblock's channel keys and ports, or a flooded pool's "
           "source, liquid level and jet array. Each load is authoritative — the previously "
           "loaded design's IHS lid, transient profiles and jet array are cleared, not carried.");
  // native-only (no web twin — D-E13-11): the E13 blocks a preset also clears. Kept as a SECOND
  // line so the sentence above stays byte-verbatim with MeshPanel.tsx and the parity sweep.
  hintText("3-D source bodies, their interfaces and a loop-of-plates block are cleared as well.");

  // The STL import error renders AFTER the preset combo, matching MeshPanel.tsx's
  // [buttons] → [Load design preset] → [error] order (ui F3).
  if (ui.geoError.has_value()) errorText(*ui.geoError);
  if (!st.plate.geometryImportNotice.empty()) hintText(st.plate.geometryImportNotice);
  drawColdPlateCard(st, ui);  // E18 2A.4: only while plate.generator is set
  if (st.hasUnresolvedGeometryBindings()) {
    errorText("Geometry revision needs review before solving.");
    // Copy because an explicit selection erases its review record and re-derives bodies.
    const auto pendingBindings = st.plate.geometryUnresolvedBindings;
    bool reviewVisibility = false;
    for (const auto& binding : pendingBindings) {
      if (binding.bodyId.empty()) { reviewVisibility = true; continue; }
      const auto found = std::find_if(st.plate.sourceBodies.begin(), st.plate.sourceBodies.end(),
          [&](const auto& body) { return body.id == binding.bodyId; });
      if (found == st.plate.sourceBodies.end()) continue;
      const auto bodyIndex = static_cast<std::size_t>(found - st.plate.sourceBodies.begin());
      ImGui::PushID(binding.bodyId.c_str());
      {
      const ObjectCard bindingCard("##geometry-binding-object", "Review body | "+binding.bodyId);
      hintText(binding.reason);
      ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
      if (ImGui::BeginCombo("##remap", "Choose revised component…")) {
        for (std::size_t i = 0; i < st.plate.bodies.size(); ++i) {
          const std::string label = i < st.plate.geometryComponentNames.size() ?
              st.plate.geometryComponentNames[i] : "Body " + std::to_string(i + 1);
          ImGui::PushID(static_cast<int>(i));
          if (ImGui::Selectable(label.c_str())) {
            cryo::app::tagSourceBodyComponent(st, bodyIndex, static_cast<int>(i));
            st.resolveGeometryBinding(binding.bodyId);
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if (ImGui::Button("Use saved analytic body instead")) {
        cryo::app::tagSourceBodyComponent(st, bodyIndex, std::nullopt);
        st.resolveGeometryBinding(binding.bodyId);
      }
      } // Binding card closes before the body's stable ID.
      ImGui::PopID();
    }
    if (reviewVisibility) {
      hintText("A previously hidden component changed or is missing. Review the body visibility list.");
      if (ImGui::Button("Accept revised visibility")) st.resolveGeometryBinding("");
    }
  }

  // E4/P1: load-face / center / body-visibility controls (MeshPanel.tsx additions). Disabled
  // (but visible -- feature discoverable) when there's nothing to transform yet: no import has
  // landed in this session AND the saved settings are still identity defaults.
  {
    const bool geoDisabled =
        meshImportControlsDisabled(st.plate.rawImport != nullptr, st.plate.meshImport);
    std::optional<MeshImportIntent> pendingImport;
    if (geoDisabled) ImGui::BeginDisabled();

    mutedText("Load face");
    ImGui::PushID("load-face");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##c", loadFaceLabel(st.plate.meshImport.loadFace))) {
      for (cryo::app::LoadFace f : {cryo::app::LoadFace::NegZ, cryo::app::LoadFace::PosZ,
                                    cryo::app::LoadFace::NegX, cryo::app::LoadFace::PosX,
                                    cryo::app::LoadFace::NegY, cryo::app::LoadFace::PosY}) {
        if (ImGui::Selectable(loadFaceLabel(f), st.plate.meshImport.loadFace == f))
          pendingImport = MeshImportIntent{f, std::nullopt, std::nullopt};
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip(
          "Which face of the part carries the heat load — the import is rotated so that face "
          "becomes the base (z-min).");
    }
    ImGui::PopID();

    bool center = st.plate.meshImport.center;
    checkboxLine("center-on-origin", "Center on origin", center,
                 "Translate so the visible bounding box is centered in x/y with its base at "
                 "z = 0.");
    if (center != st.plate.meshImport.center)
      pendingImport = MeshImportIntent{std::nullopt, center, std::nullopt};

    const std::vector<PlateBodyPresentationRow>& bodyRows = presentPlateBodyRowsCached(
        ui.bodyPresentation, st.plate.rawImport, st.plate.bodies, st.plate.meshImport);
    if (!bodyRows.empty()) {
      const ObjectCard bodiesCard("##cad-bodies-object", "Imported CAD bodies");
      // Applied AFTER the table: setMeshImport re-derives and REPLACES st.plate.bodies and
      // meshImport, so mutating mid-loop would dangle `body`/`hidden` (and the tri/bounds
      // readouts below them) on the click frame.
      if (ImGui::BeginTable("##bodies", 2, ImGuiTableFlags_SizingStretchProp |
          ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg)) {
        for (const PlateBodyPresentationRow& body : bodyRows) {
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::PushID(static_cast<int>(body.index));
          bool visible = body.visible;
          if (ImGui::Checkbox("##vis", &visible)) {
            pendingImport = MeshImportIntent{
                std::nullopt, std::nullopt, BodyVisibilityIntent{body.index, visible}};
          }
          ImGui::SameLine();
          if (body.index < st.plate.geometryComponentNames.size()) {
            std::array<char, 257> name{};
            std::snprintf(name.data(), name.size(), "%s", st.plate.geometryComponentNames[body.index].c_str());
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::InputText("##name", name.data(), name.size()))
              st.plate.geometryComponentNames[body.index] = name.data();
          } else ImGui::TextUnformatted(body.label.c_str());
          ImGui::PopID();

          ImGui::TableNextColumn();
          ImGui::TextUnformatted(body.detail.c_str());
        }
        ImGui::EndTable();
      }
    }

    if (geoDisabled) ImGui::EndDisabled();
    if (pendingImport.has_value()) {
      const MeshImportTransition transition =
          reduceMeshImportIntent(st.plate.meshImport, *pendingImport);
      if (transition.changed) st.setMeshImport(transition.next);
    }
  }

  if (const std::optional<std::string> hint =
          savedMeshImportHint(st.plate.rawImport != nullptr, st.plate.meshImport)) {
    hintText(*hint);
  }

  if (st.plate.meshName.has_value() && st.plate.meshBounds.has_value()) {
    const auto& b = *st.plate.meshBounds;
    const double dx = b[1][0] - b[0][0];
    const double dy = b[1][1] - b[0][1];
    const double dz = b[1][2] - b[0][2];
    if (ImGui::BeginTable("##meshinfo", 2, ImGuiTableFlags_SizingStretchProp)) {
      resRow("File", *st.plate.meshName, kText, st.plate.meshName->c_str(), true);
      resRow("Project geometry", "Embedded on save");
      resRow("Triangles", cryo::app::fmt(static_cast<double>(st.plate.meshTriangles), 0));
      resRow("Bounding box", cryo::app::fmtMm(dx) + " × " + cryo::app::fmtMm(dy) + " × " +
                                 cryo::app::fmtMm(dz));
      ImGui::EndTable();
    }
  } else {
    hintText(noPlateGeometryHint(st));
  }

  if (st.plate.expectedMeshName.has_value()) {
    hintText("Design was saved with mesh: “" + *st.plate.expectedMeshName +
             "” — re-import it to match the saved setup.");
  }

  ImGui::Dummy(ImVec2(0.0f, 6.0f * cryostudio::ui::uiScale()));
  checkboxLine("persist-camera", "Remember camera view", persistCamera,
               "Keep the 3D camera angle when switching tabs, in both the plate lab and the "
               "workshop, instead of re-framing to the default view.");

  endCardGroup();
  ImGui::Dummy(ImVec2(0.0f, 10.0f * cryostudio::ui::uiScale()));
}

}  // namespace cryostudio::ui
