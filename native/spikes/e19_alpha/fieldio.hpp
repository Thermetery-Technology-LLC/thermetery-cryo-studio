// ============================================================================================
// fieldio.hpp - field.bin version 2 (plan 6.2).
//
// Little-endian: magic "E19AFLD1", int32 version (2), int32 case (0 par, 1 serp, 2 bore), int32
// cpm, int32 status (0 converged, 1 stalled, 2 oscillating, 3 cap; 4 nonfinite, a spike
// extension), int32 steps, int64 fluidCells, int64 faces[3], double mdotTotal, then m on every
// face of F[0], F[1], F[2] (inflow and outflow faces included), then p per fluid cell. Every
// header field is written by its own fwrite call (no struct, so no padding bytes) and read with
// size checks. The bytes are assembled explicitly in little-endian order.
// ============================================================================================
#pragma once

#include <cstdint>
#include <string>

#include "geometry.hpp"
#include "mac.hpp"

namespace e19a {

struct FieldHeader {
  int32_t version{2};
  int32_t caseId{0};
  int32_t cpm{0};
  int32_t status{0};
  int32_t steps{0};
  int64_t fluidCells{0};
  int64_t faces[3]{0, 0, 0};
  double mdotTotal{0};
};

/// "converged" -> 0, "stalled" -> 1, "oscillating" -> 2, "cap" -> 3, "nonfinite" -> 4.
int32_t fieldStatusCode(const std::string& status);

void saveField(const std::string& path, const Geometry& g, const Mac& mac, double mdotTotal, const Flow& flow,
               int32_t status, int32_t steps);

/// Throws std::runtime_error when the file is short, has the wrong magic or version, or its case,
/// cpm, fluid count or face counts differ from g and mac.
Flow loadField(const std::string& path, const Geometry& g, const Mac& mac, double& mdotTotal,
               FieldHeader* header = nullptr);

}  // namespace e19a
