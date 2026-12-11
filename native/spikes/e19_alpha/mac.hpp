// ============================================================================================
// mac.hpp - the staggered MAC face spaces (plan 2.4).
//
// For each axis a a FaceSpace F[a], built by one sweep over fluid cells in ascending fluid
// index: for cell P, first its -a face if that face is an inflow or outflow face, then its +a
// face if the +a neighbour is fluid (Interior) or the face is an inflow or outflow face. Each
// face is numbered once. cellFace[6P + d] is the face index on axis d/2 for direction d of P, or
// -1 for a wall face (whose wetted index is Geometry::wallFace[6P + d]).
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "geometry.hpp"

namespace e19a {

enum class FaceKind : uint8_t { Interior, Inflow, Outflow };

struct FaceSpace {
  int axis{0};
  std::vector<int32_t> lo, hi;     ///< fluid index on the low / high side, -1 = the solid side of a port face
  std::vector<int32_t> bore;
  std::vector<FaceKind> kind;
  std::vector<int32_t> unknownOf;  ///< face -> momentum row (Interior faces) or -1
  std::vector<int32_t> faceOf;     ///< row -> face
  int64_t size() const { return static_cast<int64_t>(kind.size()); }
  int64_t unknowns() const { return static_cast<int64_t>(faceOf.size()); }
};

struct Mac {
  std::array<FaceSpace, 3> F;
  std::vector<int32_t> cellFace;  ///< 6 per fluid cell
};

Mac buildMac(const Geometry& g);

/// The flow state on the MAC layout: the mass flux m (kg/s, signed along +a) on every face of
/// F[a] (Interior, Inflow and Outflow), and the pressure p (Pa) per fluid cell.
struct Flow {
  std::array<std::vector<double>, 3> m;
  std::vector<double> p;
};

/// Per axis: number of Interior, Inflow and Outflow faces.
struct MacCounts {
  std::array<int64_t, 3> interior{}, inflow{}, outflow{};
};
MacCounts countMac(const Mac& m);

/// The structural checks of build step B3; returns an empty string when every one holds, else
/// the first failure.
std::string verifyMac(const Geometry& g, const Mac& m);

}  // namespace e19a
