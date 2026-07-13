// ============================================================================================
// ui_font.cpp — shared embedded DejaVu Sans initialization for native ImGui contexts.
// ============================================================================================
#include "ui/ui_font.hpp"

#include <cstdio>

#include <imgui.h>

#include "font_data.hpp"

namespace cryostudio::ui {

ImFont* addEmbeddedUiFont(ImGuiIO& io) {
  // `ranges` is static because the atlas retains the pointer. FontDataOwnedByAtlas=false because
  // the generated TTF bytes live in the binary and must not be freed by ImGui.
  static ImVector<ImWchar> ranges;
  if (ranges.empty()) {
    ImFontGlyphRangesBuilder rb;
    rb.AddRanges(io.Fonts->GetGlyphRangesDefault());
    rb.AddText(
        "❄▾▶…—–’·ρ̇°³→ŁΣẆ✓"
        // N6 Builder strings: ⌀ cap-tube diameter fig, ⇄ plate-lab link chip (DejaVu lacks the
        // web's ⛓ U+26D3 — documented deviation in builder_layout.hpp nodeVisual), ← cascade
        // cold arrow, ṁ/η/ε inspector + palette labels (ṁ·cp, η volumetric, ε-NTU), • the
        // compile-issues list marker (U+2022 — '·' U+00B7 is a different glyph).
        "⌀⇄←ṁηε•"
        // N7 Plate Lab strings: “ ” the expectedMeshName re-import hint quotes, Δ the
        // ΔT-to-coolant / ΔP readouts, ≈ the grid-cell estimate. U+0304 (combining macron) for
        // the channel table's h̄ header — DejaVu's zero-advance mark overstrikes the h exactly
        // like the proven Q̇ (U+0307) in results_view.cpp; same literal-splitting rule applies
        // (\xCC\x84 must not be followed by a hex-digit-leading word in one literal).
        "“”Δ≈"
        "\xCC\x84"
        // N7.3 viewport z-cutoff readout: ≤ (U+2264, "Z slice ≤ {mm}").
        "≤"
        // N8 workshop gauge labels: ″ (U+2033 DOUBLE PRIME, tubes/gauges "3/8″ ACR").
        "″"
        // N8 workshop HUD: ⚠ condensation chip + ▸ collapsed-HUD caret.
        "⚠▸");
    rb.BuildRanges(&ranges);
  }
  ImFontConfig fontCfg;
  fontCfg.FontDataOwnedByAtlas = false;
  std::snprintf(fontCfg.Name, sizeof(fontCfg.Name), "DejaVuSans 15px");
  return io.Fonts->AddFontFromMemoryTTF(
      const_cast<unsigned char*>(cryostudio::dejaVuSansTTF()), cryostudio::dejaVuSansTTFSize(),
      15.0f, &fontCfg, ranges.Data);
}

}  // namespace cryostudio::ui
