// part_icons.cpp — N6.2 [S] lane: transliteration of src/ui/builder/icons.tsx (contract in the
// hpp). Every icon is a fixed set of strokes in a 24x24 logical SVG viewBox (stroke width 1.7,
// round caps/joins, fill: none); this file maps that viewBox onto `size` px centered at `center`
// (scale = size/24) and strokes it with ImDrawList primitives.
//
// DEVIATIONS (same spirit as the precedent in ui/ph_diagram.cpp / ui/results_view.cpp):
//   - ImDrawList has no round line-cap/line-join mode, so joins/caps render as ImGui's default
//     (mitered/butt) instead of the SVG's round — cosmetic-only at these small icon sizes.
//   - SVG `opacity="N"` on a sub-path is reproduced by alpha-scaling `color` for that sub-path.
#include "ui/builder/part_icons.hpp"

namespace cryostudio::ui {

namespace {

ImU32 withAlpha(ImU32 col, float alpha) {
  ImVec4 v = ImGui::ColorConvertU32ToFloat4(col);
  v.w *= alpha;
  return ImGui::ColorConvertFloat4ToU32(v);
}

// Maps a point in the 24x24 SVG viewBox to screen space: centered at `center`, scaled by `s`.
struct Mapper {
  ImVec2 center;
  float s;
  ImVec2 operator()(float x, float y) const {
    return ImVec2(center.x + (x - 12.0f) * s, center.y + (y - 12.0f) * s);
  }
};

}  // namespace

ImU32 partKindColor(cryo::app::PartKind kind) {
  using cryo::app::PartKind;
  switch (kind) {
    case PartKind::Compressor: return IM_COL32(0x53, 0xd7, 0xf0, 0xff);  // --accent
    case PartKind::Condenser: return IM_COL32(0xff, 0x8a, 0x3d, 0xff);   // --hot
    case PartKind::Evaporator:
    case PartKind::Coldplate: return IM_COL32(0x43, 0xd1, 0x8a, 0xff);   // --ok
    case PartKind::Txv:
    case PartKind::Captube: return IM_COL32(0x7e, 0x93, 0xa9, 0xff);     // --muted
    case PartKind::Cascadehx: return IM_COL32(0xb7, 0x8c, 0xf5, 0xff);
  }
  return IM_COL32(0x7e, 0x93, 0xa9, 0xff);
}

ImU32 partMiniMapColor(cryo::app::PartKind kind) { return partKindColor(kind); }

void drawPartIcon(ImDrawList* dl, cryo::app::PartKind kind, ImVec2 center, float size,
                  ImU32 color) {
  using cryo::app::PartKind;
  const float s = size / 24.0f;
  const float sw = 1.7f * s;  // stroke-width 1.7 scaled with the viewBox
  const Mapper P{center, s};

  switch (kind) {
    case PartKind::Compressor: {
      // <circle cx=12 cy=12 r=8.5/> <path d="M8.5 15.5 12 7.5l3.5 8"/>
      dl->AddCircle(P(12.0f, 12.0f), 8.5f * s, color, 0, sw);
      const ImVec2 pts[3] = {P(8.5f, 15.5f), P(12.0f, 7.5f), P(15.5f, 15.5f)};
      dl->AddPolyline(pts, 3, color, sw);
      break;
    }
    case PartKind::Condenser: {
      // <rect x=3 y=10 w=18 h=8.5 rx=1.5/>
      dl->AddRect(P(3.0f, 10.0f), P(21.0f, 18.5f), color, 1.5f * s, sw);
      // <path d="M7.5 10v8.5M12 10v8.5M16.5 10v8.5" opacity=.55/>
      const ImU32 faint = withAlpha(color, 0.55f);
      dl->AddLine(P(7.5f, 10.0f), P(7.5f, 18.5f), faint, sw);
      dl->AddLine(P(12.0f, 10.0f), P(12.0f, 18.5f), faint, sw);
      dl->AddLine(P(16.5f, 10.0f), P(16.5f, 18.5f), faint, sw);
      // <path d="M7 6.5V3.5M12 6.5V3.5M17 6.5V3.5"/>
      dl->AddLine(P(7.0f, 6.5f), P(7.0f, 3.5f), color, sw);
      dl->AddLine(P(12.0f, 6.5f), P(12.0f, 3.5f), color, sw);
      dl->AddLine(P(17.0f, 6.5f), P(17.0f, 3.5f), color, sw);
      break;
    }
    case PartKind::Evaporator: {
      // <rect x=3 y=4 w=18 h=8.5 rx=1.5/>
      dl->AddRect(P(3.0f, 4.0f), P(21.0f, 12.5f), color, 1.5f * s, sw);
      // <path d="M7.5 4v8.5M12 4v8.5M16.5 4v8.5" opacity=.55/>
      const ImU32 faint = withAlpha(color, 0.55f);
      dl->AddLine(P(7.5f, 4.0f), P(7.5f, 12.5f), faint, sw);
      dl->AddLine(P(12.0f, 4.0f), P(12.0f, 12.5f), faint, sw);
      dl->AddLine(P(16.5f, 4.0f), P(16.5f, 12.5f), faint, sw);
      // <path d="M12 15.5v5M9.8 16.6l4.4 2.8M14.2 16.6l-4.4 2.8"/> (snow)
      dl->AddLine(P(12.0f, 15.5f), P(12.0f, 20.5f), color, sw);
      dl->AddLine(P(9.8f, 16.6f), P(14.2f, 19.4f), color, sw);
      dl->AddLine(P(14.2f, 16.6f), P(9.8f, 19.4f), color, sw);
      break;
    }
    case PartKind::Coldplate: {
      // <rect x=3 y=12.5 w=18 h=5 rx=1/> <rect x=8 y=6 w=8 h=6.5 rx=1/>
      dl->AddRect(P(3.0f, 12.5f), P(21.0f, 17.5f), color, 1.0f * s, sw);
      dl->AddRect(P(8.0f, 6.0f), P(16.0f, 12.5f), color, 1.0f * s, sw);
      // <path d="M6 17.5v3M10 17.5v3M14 17.5v3M18 17.5v3" opacity=.7/> (legs)
      const ImU32 faint = withAlpha(color, 0.7f);
      dl->AddLine(P(6.0f, 17.5f), P(6.0f, 20.5f), faint, sw);
      dl->AddLine(P(10.0f, 17.5f), P(10.0f, 20.5f), faint, sw);
      dl->AddLine(P(14.0f, 17.5f), P(14.0f, 20.5f), faint, sw);
      dl->AddLine(P(18.0f, 17.5f), P(18.0f, 20.5f), faint, sw);
      break;
    }
    case PartKind::Txv: {
      // <path d="M4.5 8.5v7.5l7.5-3.75L4.5 8.5Z"/> <path d="M19.5 8.5v7.5L12 12.25l7.5-3.75Z"/>
      dl->AddTriangle(P(4.5f, 8.5f), P(4.5f, 16.0f), P(12.0f, 12.25f), color, sw);
      dl->AddTriangle(P(19.5f, 8.5f), P(19.5f, 16.0f), P(12.0f, 12.25f), color, sw);
      // <path d="M12 12V6.5M9 6.5h6"/> (stem)
      dl->AddLine(P(12.0f, 12.0f), P(12.0f, 6.5f), color, sw);
      dl->AddLine(P(9.0f, 6.5f), P(15.0f, 6.5f), color, sw);
      break;
    }
    case PartKind::Captube: {
      // <path d="M2 12h2.6"/> 3x <circle r=3.1/> <path d="M21.1 12H22"/>
      dl->AddLine(P(2.0f, 12.0f), P(4.6f, 12.0f), color, sw);
      dl->AddCircle(P(8.0f, 12.0f), 3.1f * s, color, 0, sw);
      dl->AddCircle(P(13.0f, 12.0f), 3.1f * s, color, 0, sw);
      dl->AddCircle(P(18.0f, 12.0f), 3.1f * s, color, 0, sw);
      dl->AddLine(P(21.1f, 12.0f), P(22.0f, 12.0f), color, sw);
      break;
    }
    case PartKind::Cascadehx: {
      // <rect x=3 y=5.5 w=18 h=13 rx=2/>
      dl->AddRect(P(3.0f, 5.5f), P(21.0f, 18.5f), color, 2.0f * s, sw);
      // <path d="M6.5 10h9.5m0 0-2.2-2.2M16 10l-2.2 2.2"/> (hot arrow ->, shaft + chevron)
      dl->AddLine(P(6.5f, 10.0f), P(16.0f, 10.0f), color, sw);
      dl->AddLine(P(16.0f, 10.0f), P(13.8f, 7.8f), color, sw);
      dl->AddLine(P(16.0f, 10.0f), P(13.8f, 12.2f), color, sw);
      // <path d="M17.5 14.5H8m0 0 2.2-2.2M8 14.5l2.2 2.2" opacity=.8/> (cold arrow <-)
      const ImU32 faint = withAlpha(color, 0.8f);
      dl->AddLine(P(17.5f, 14.5f), P(8.0f, 14.5f), faint, sw);
      dl->AddLine(P(8.0f, 14.5f), P(10.2f, 12.3f), faint, sw);
      dl->AddLine(P(8.0f, 14.5f), P(10.2f, 16.7f), faint, sw);
      break;
    }
  }
}

}  // namespace cryostudio::ui
