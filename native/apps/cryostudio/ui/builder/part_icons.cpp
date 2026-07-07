// part_icons.cpp — N6.0 [F] stub; the N6.2 [S] lane replaces this body (contract in the hpp).
#include "ui/builder/part_icons.hpp"

namespace cryostudio::ui {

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
  // Stub: a plain circle placeholder until the N6.2 lane transliterates icons.tsx.
  (void)kind;
  dl->AddCircle(center, size * 0.4f, color, 0, 1.7f * size / 24.0f);
}

}  // namespace cryostudio::ui
