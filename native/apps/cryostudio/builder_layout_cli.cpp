// ============================================================================================
// builder_layout_cli.cpp — window-free Builder layout artifact generation.
// ============================================================================================
#include "builder_layout_cli.hpp"

#include <cfloat>
#include <cstdio>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "cryo/app/builder_layout.hpp"
#include "cli_options.hpp"
#include "headless_app_source.hpp"
#include "ui/ui_font.hpp"

namespace cryostudio {

int runBuilderLayoutCommand(const Options& opts) {
  cryo::app::AppState app;
  std::string loadError;
  if (!loadHeadlessAppSource(app, opts.loadDemo, opts.openPath, loadError)) {
    std::fprintf(stderr, "dump-layout: %s\n", loadError.c_str());
    return 1;
  }
  return runBuilderLayoutDump(app, opts.dumpGraphLayout, opts.checkLayout);
}

int runBuilderLayoutDump(const cryo::app::AppState& app, const std::string& outputPath,
                         const std::string& goldenPath) {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImFont* font = ui::addEmbeddedUiFont(ImGui::GetIO());
  if (font == nullptr) {
    std::fprintf(stderr, "dump-layout: embedded font failed to load\n");
    ImGui::DestroyContext();
    return 1;
  }
  const cryo::app::TextMeasurer measure = [font](const std::string& text, double sizePx) {
    const ImVec2 s = font->CalcTextSizeA(static_cast<float>(sizePx), FLT_MAX, 0.0f, text.c_str(),
                                         text.c_str() + text.size());
    return cryo::app::Vec2{static_cast<double>(s.x), static_cast<double>(s.y)};
  };
  const cryo::app::GraphLayout layout = cryo::app::layoutGraph(app.nodes, measure);
  const cryo::app::ViewTransform fit =
      cryo::app::fitViewTransform(cryo::app::graphBounds(layout), cryo::app::Vec2{1280, 720});

  nlohmann::ordered_json doc;
  doc["viewport"] = {{"w", 1280}, {"h", 720}};
  doc["fitView"] = {{"x", fit.x}, {"y", fit.y}, {"zoom", fit.zoom}};
  doc["nodes"] = nlohmann::ordered_json::array();
  for (const cryo::app::NodeLayout& n : layout.nodes) {
    nlohmann::ordered_json jn;
    jn["id"] = n.id;
    jn["kind"] = cryo::app::toString(n.kind);
    jn["rect"] = {{"x", n.rect.x}, {"y", n.rect.y}, {"w", n.rect.w}, {"h", n.rect.h}};
    jn["pins"] = nlohmann::ordered_json::array();
    for (const cryo::app::PinLayout& p : n.pins) {
      jn["pins"].push_back({{"id", p.id},
                             {"out", p.isOutput},
                             {"side", p.side == cryo::app::Side::Left ? "left" : "right"},
                             {"x", p.pos.x},
                             {"y", p.pos.y}});
    }
    doc["nodes"].push_back(std::move(jn));
  }
  doc["edges"] = nlohmann::ordered_json::array();
  for (const cryo::app::PartEdge& e : app.edges) {
    nlohmann::ordered_json je;
    je["id"] = e.id;
    je["points"] = nlohmann::ordered_json::array();
    if (const std::optional<cryo::app::EdgeEndpoints> ep = cryo::app::edgeEndpoints(layout, e)) {
      for (const cryo::app::Vec2& p :
           cryo::app::smoothStepPoints(ep->source, ep->sourceSide, ep->target, ep->targetSide)) {
        je["points"].push_back({p.x, p.y});
      }
    }
    doc["edges"].push_back(std::move(je));
  }
  ImGui::DestroyContext();

  const std::string dumped = doc.dump(2) + "\n";
  {
    std::ofstream out(outputPath, std::ios::binary);
    out << dumped;
    if (!out) {
      std::fprintf(stderr, "dump-layout: write failed: %s\n", outputPath.c_str());
      return 1;
    }
  }
  std::printf("dump-layout: wrote %s (%zu nodes, %zu edges)\n", outputPath.c_str(),
              layout.nodes.size(), app.edges.size());

  if (!goldenPath.empty()) {
    std::ifstream gf(goldenPath, std::ios::binary);
    std::stringstream gs;
    gs << gf.rdbuf();
    if (!gf) {
      std::fprintf(stderr, "dump-layout: golden unreadable: %s\n", goldenPath.c_str());
      return 1;
    }
    const bool match = gs.str() == dumped;
    std::printf("dump-layout: golden gate (%s) = %s\n", goldenPath.c_str(),
                match ? "MATCH" : "MISMATCH");
    return match ? 0 : 1;
  }
  return 0;
}

}  // namespace cryostudio
