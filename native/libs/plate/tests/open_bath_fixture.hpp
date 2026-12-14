#pragma once

#include "open_bath_geometry.hpp"
#include "open_bath_input.hpp"
#include "open_bath_preparation.hpp"
#include "open_bath_topology.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <utility>

namespace cryo::plate::revb {

// E20-R728-verification.xlsx, Geometry. Independent STEP targets and raw
// STL diagnostics stay in workbook units here. Native queries are all SI.
struct Row {
  double mm, stepMl, stepCm2, stlMl, stlCm2;
};
inline constexpr std::array<Row, 8> rows{{
    {53.63091428, 124.0559517235338, 278.2229759321424, 124.0422547259212, 278.2179546881441},
    {25, 53.53776246892962, 227.8528407502825, 53.53137216459861, 227.8491243809152},
    {20.001, 41.22518227549845, 219.0581406121171, 41.22006773062611, 219.0546520757913},
    {20, 41.22271926685773, 215.0563813202311, 41.21760497718861, 215.052892829481},
    {19.999, 41.22065625821741, 215.0466220283451, 41.21554222375113, 215.0431335831707},
    {10, 20.59263286271375, 117.4634624601283, 20.5900706023686, 117.4604297266126},
    {6, 12.34059830105616, 78.42629491608712, 12.33905685244059, 78.42344448546524},
    {1, 2.025555098984164, 29.6298354860357, 2.025289665030586, 29.62721293403101}
}};

struct Fixture {
  AdaptivePlatePreparation prep;
  OpenBathGeometry profile;
};

inline Fixture prepare(double minCell) {
  const auto in = input(minCell);
  auto prep = prepareAdaptivePlate(in, *in.discretization->adaptive, {}, {}, PatchProjection::OpenBath);
  auto profile = openBathGeometry(prep);
  return {std::move(prep), std::move(profile)};
}

inline bool markerAndTips(const AdaptivePlatePreparation& p, const OpenBathGeometry& g) {
  if (p.input.load.sources.size() != 1 || p.sourcePatchAreas.size() != 1 || p.appliedPower != 0)
    return false;
  const auto& source = p.input.load.sources.front();
  if (source.x != .030 || source.y != .030 || source.w != .012 || source.d != .012 || source.power != 0)
    return false;
  const auto& patches = p.geometryField->patches;
  double marker = 0;
  for (const auto& [f, area] : p.sourcePatchAreas.front()) {
    const auto& patch = patches.at(f);
    if (p.coolantFace.at(f) || patch.kind != AdaptivePatchKind::Source ||
        patch.axis != 2 || patch.direction != -1 || std::abs(patch.min[2]) > 1e-8) return false;
    marker += area;
  }
  // Ten nanometres covers the f32 CAD transform, far below the 1 um
  // probe offset. Sum the actual horizontal coolant patches independently.
  double tips = 0;
  for (size_t f = 0; f < patches.size(); ++f) {
    const auto& patch = patches[f];
    if (p.coolantFace.at(f) && patch.axis == 2 && patch.direction == 1 &&
        std::abs(patch.min[2] - .032) < 1e-8)
      tips += patch.exchangeArea.value_or(patch.area);
  }
  const double strict = g.areaAt(.020);
  const double inclusive = g.areaAt(.020, true);
  std::cout << "markerM2=" << marker << " tipPatchesM2=" << tips
            << " strictM2=" << strict << " inclusiveM2=" << inclusive
            << " coplanarM2=" << inclusive - strict << '\n';
  return std::abs(marker - .000144) < 1e-10 && std::abs(tips - .0004) < 1e-9 &&
         std::abs(inclusive - strict - tips) < 1e-10 &&
         g.areaAt(.019999) < strict && g.areaAt(.020001) > inclusive &&
         std::abs(g.areaAt(.019999, true) - g.areaAt(.019999)) < 1e-10 &&
         std::abs(g.areaAt(.020001, true) - g.areaAt(.020001)) < 1e-10;
}

inline bool qualifies(const Fixture& fixture, bool reportRows = false) {
  const auto& p = fixture.prep;
  const auto& g = fixture.profile;
  if (!p.ok() || !g.ok() || !p.partition) return false;
  const bool cavity = g.regions == 1 && std::abs(g.floorZ - .012) <= 1e-8 &&
                      std::abs(g.rimZ - .112) <= 1e-8 &&
                      std::abs(g.capacityM3 / 238.2953e-6 - 1) <= .01;
  const bool connected = topology(p);
  const bool patches = markerAndTips(p, g);
  if (reportRows)
    std::cout << "depthM,worldZM,volumeM3,submergedAreaM2,stepVolumeErrorPct,stepAreaErrorPct,"
                 "stlVolumeErrorPct,stlAreaErrorPct,inverseErrorM\n";

  double previous = 0;
  bool monotone = true, accuracy = true;
  for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
    const auto& row = *it;
    const double h = row.mm * .001, v = g.volumeAt(h), a = g.areaAt(h);
    const double inverse = g.depthAt(v) - h;
    const double dv = v / (row.stepMl * 1e-6) - 1, da = a / (row.stepCm2 * 1e-4) - 1;
    if (reportRows)
      std::cout << h << ',' << g.floorZ + h << ',' << v << ',' << a << ','
                << 100 * dv << ',' << 100 * da << ','
                << 100 * (v / (row.stlMl * 1e-6) - 1) << ',' << 100 * (a / (row.stlCm2 * 1e-4) - 1) << ','
                << inverse << '\n';
    monotone = monotone && std::isfinite(v) && v > previous && std::isfinite(a) && a > 0;
    previous = v;
    if (row.mm == 10 || row.mm == 25 || row.mm == 53.63091428)
      accuracy = accuracy && std::abs(dv) <= .01 && std::abs(da) <= .02 && std::abs(inverse) <= 1e-6;
    if (row.mm == 20) accuracy = accuracy && std::abs(dv) <= .01;
  }
  std::cout << "cavity=" << cavity << " topology=" << connected << " markerAndTips=" << patches
            << " monotone=" << monotone << " stepAndInverse=" << accuracy << '\n';
  return cavity && connected && patches && monotone && accuracy;
}

}  // namespace cryo::plate::revb
