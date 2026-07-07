// loadmap.cpp — load-map editor pure layout + interaction (1:1 port of the non-rendering half
// of src/ui/platelab/LoadMapEditor.tsx). See loadmap.hpp for the binding contract.
//
// Math order is verbatim from the TSX (snapM BEFORE clamp; no re-bracketing of float
// expressions). User-visible strings (the preset overhang warning) are byte-verbatim, formatted
// through fmtMm(v, 0) exactly as tsx:164.
#include "cryo/app/loadmap.hpp"

#include <algorithm>
#include <string>
#include <variant>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/plate_geometry.hpp"  // snapM, clamp, totalPower, centerPresetSources, kSnapM
#include "cryo/app/units.hpp"           // fromMm, fmtMm
#include "cryo/plate/presets.hpp"       // loadPresets, LoadPreset

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// Layout (tsx:185-191 viewBox = (-3, -3, Wmm+6, Dmm+6), preserveAspectRatio "xMidYMid meet")
// --------------------------------------------------------------------------------------------
LoadMapLayout layoutLoadMap(double availWpx, double availHpx, double Wmm, double Dmm) {
  const double vbW = Wmm + 6;
  const double vbH = Dmm + 6;
  const double s = std::min(availWpx / vbW, availHpx / vbH);  // "meet": uniform min scale
  LoadMapLayout out;
  out.pxPerMm = s;
  // xMidYMid: leftover space split evenly; originX/originY = device px of viewBox min (mm −3).
  out.originX = (availWpx - vbW * s) / 2.0;
  out.originY = (availHpx - vbH * s) / 2.0;
  return out;
}

// tsx:44-48 — plate footprint from mesh bbox extents, 0.06×0.06 m default when no mesh.
PlateFootprint plateFootprint(
    const std::optional<std::array<std::array<double, 3>, 2>>& meshBounds) {
  if (!meshBounds.has_value()) return PlateFootprint{0.06, 0.06};
  const std::array<std::array<double, 3>, 2>& b = *meshBounds;
  return PlateFootprint{b[1][0] - b[0][0], b[1][1] - b[0][1]};
}

// --------------------------------------------------------------------------------------------
// moveDrag (tsx:83-105)
// --------------------------------------------------------------------------------------------
std::optional<cryo::HeatSourceRect> dragRect(const LoadMapDrag& drag, std::size_t sourceCount,
                                             double pointerXmm, double pointerYmm, double plateW,
                                             double plateD) {
  // Dead-drag guard (tsx:85 `d.idx >= sources.length`): nothing to replace.
  if (drag.idx < 0 || static_cast<std::size_t>(drag.idx) >= sourceCount) return std::nullopt;

  const double dxM = fromMm(pointerXmm - drag.startX);
  const double dyM = -fromMm(pointerYmm - drag.startY);  // svg y down, plate y up
  const cryo::HeatSourceRect& o = drag.orig;
  cryo::HeatSourceRect r = o;  // power/label ride along from orig
  if (drag.mode == DragMode::Move) {
    r.x = clamp(snapM(o.x + dxM), 0, std::max(0.0, plateW - o.w));
    r.y = clamp(snapM(o.y + dyM), 0, std::max(0.0, plateD - o.d));
  } else {
    r.w = clamp(snapM(o.w + dxM), kSnapM, std::max(kSnapM, plateW - o.x));
    r.d = clamp(snapM(o.d + dyM), kSnapM, std::max(kSnapM, plateD - o.y));
  }
  return r;
}

// --------------------------------------------------------------------------------------------
// addSource (tsx:116-131) — NO upper clamp on x/y (verbatim).
// --------------------------------------------------------------------------------------------
std::vector<cryo::HeatSourceRect> withAddedSource(std::vector<cryo::HeatSourceRect> sources,
                                                  double plateW, double plateD) {
  const double w = std::min(0.01, plateW);
  const double d = std::min(0.01, plateD);
  const std::size_t n = sources.size();  // label uses the pre-append count (tsx `sources.length + 1`)
  cryo::HeatSourceRect r;
  r.x = std::max(0.0, snapM((plateW - w) / 2));
  r.y = std::max(0.0, snapM((plateD - d) / 2));
  r.w = w;
  r.d = d;
  r.power = 100;
  r.label = std::string("src ") + std::to_string(n + 1);
  sources.push_back(std::move(r));
  return sources;
}

// --------------------------------------------------------------------------------------------
// duplicateSource (tsx:133-143) — +2 mm offset snap-clamped like Move; label only when the
// original label is present AND non-empty (web `s.label ?` truthiness), else undefined.
// --------------------------------------------------------------------------------------------
std::vector<cryo::HeatSourceRect> withDuplicatedSource(std::vector<cryo::HeatSourceRect> sources,
                                                       int idx, double plateW, double plateD) {
  if (idx < 0 || static_cast<std::size_t>(idx) >= sources.size()) return sources;
  const cryo::HeatSourceRect s = sources[static_cast<std::size_t>(idx)];
  cryo::HeatSourceRect copy = s;
  copy.x = clamp(snapM(s.x + 0.002), 0, std::max(0.0, plateW - s.w));
  copy.y = clamp(snapM(s.y + 0.002), 0, std::max(0.0, plateD - s.d));
  if (s.label.has_value() && !s.label->empty())
    copy.label = *s.label + " copy";
  else
    copy.label = std::nullopt;
  sources.push_back(std::move(copy));
  return sources;
}

// --------------------------------------------------------------------------------------------
// applyPreset (tsx:150-168)
// --------------------------------------------------------------------------------------------
std::optional<PresetApplication> applyPreset(const std::string& presetId, double presetPower,
                                             double plateW, double plateD) {
  const std::vector<cryo::plate::LoadPreset>& presets = cryo::plate::loadPresets();
  const cryo::plate::LoadPreset* preset = nullptr;
  for (const cryo::plate::LoadPreset& p : presets) {
    if (p.id == presetId) {
      preset = &p;
      break;
    }
  }
  if (preset == nullptr) return std::nullopt;  // unknown/empty presetId (tsx:152 early return)

  std::vector<cryo::HeatSourceRect> built = preset->build(presetPower);
  CenteredPreset centered =
      centerPresetSources(built, preset->footprintW, preset->footprintD, plateW, plateD);

  PresetApplication out;
  out.sources = std::move(centered.sources);
  // tsx:161-165 — warn string byte-verbatim, every dimension through fmtMm(v, 0); fits ⇒ clear.
  if (centered.fits) {
    out.warn = std::nullopt;
  } else {
    out.warn = "Preset footprint " + fmtMm(preset->footprintW, 0) + " × " +
               fmtMm(preset->footprintD, 0) + " exceeds the plate (" + fmtMm(plateW, 0) + " × " +
               fmtMm(plateD, 0) + ") — sources overhang the base.";
  }
  return out;
}

// --------------------------------------------------------------------------------------------
// applySources (tsx:57-60) — the STORE half. See loadmap.hpp STORE RULE.
// --------------------------------------------------------------------------------------------
void applyLoadSources(AppState& st, std::vector<cryo::HeatSourceRect> next) {
  const double newTotal = totalPower(next);  // tsx `totalPower(next)` — from the argument
  st.plate.load.sources = std::move(next);
  // FIRST coldplate node (node order) with linkedToPlateLab == true: mirror Q. updateNodeData
  // marks the cycle stale even when Q is unchanged — preserved verbatim (loadmap.hpp STORE RULE).
  for (PartNode& n : st.nodes) {
    if (kindOf(n.data) != PartKind::Coldplate) continue;
    const ColdPlateData& cpd = std::get<ColdPlateData>(n.data);
    if (!cpd.linkedToPlateLab) continue;
    ColdPlateData patched = cpd;  // partial patch {Q}: preserve linkedToPlateLab + evapDP
    patched.Q = newTotal;
    st.updateNodeData(n.id, PartData{patched});
    break;
  }
}

}  // namespace cryo::app
