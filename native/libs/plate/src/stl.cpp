// ============================================================================================
// stl.cpp — N4.1 [O]. 1:1 transliteration of src/engine/plate/stl.ts.
//
// STL parsing (binary + ASCII) and mesh utilities.
//
// Coordinates are kept exactly as authored in the file (no unit scaling here);
// the caller decides whether to apply e.g. mm→m via scaleMesh().
//
// Format detection:
//  1. Binary: byteLength >= 84 and byteLength === 84 + 50·triangleCount, where
//     triangleCount is the little-endian uint32 at offset 80. This check runs
//     FIRST because some binary exporters write headers that begin with "solid".
//  2. ASCII: the text starts with "solid" (after leading whitespace) AND the
//     body parses into whole triangles (3 vertices each).
// Anything else is rejected with an Error.
//
// Degenerate triangles (any non-finite coordinate, or zero-area — i.e. the
// cross product of two edges has exactly zero squared magnitude) are dropped.
//
// PORT NOTE: the TS parseSTL throws on unrecognized/malformed input; the C++ contract
// (stl.hpp) is to return an empty mesh instead. parseSTL therefore catches the internal
// throw and returns { positions: {} }, matching the module goldens (error cases record
// ok=false with no positions). Everything else — detection ORDER, the negated degenerate
// predicate, LE reads, strtod (JS Number) tokenization, f32 store rounding — is verbatim.
// ============================================================================================
#include "cryo/plate/stl.hpp"

#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace cryo::plate {

namespace {

/// Scratch buffer for one triangle (9 coords).
// (TS: `const TRI = new Float64Array(9);` — a module-level scratch. Here it is a local per
// parse to stay reentrant; the value semantics are identical.)

/// True when the 9-coordinate triangle in `v` is unusable (non-finite or zero area).
bool isDegenerate(const std::array<double, 9>& v) {
  for (int a = 0; a < 9; a++) {
    if (!std::isfinite(v[a])) return true;
  }
  const double e1x = v[3] - v[0];
  const double e1y = v[4] - v[1];
  const double e1z = v[5] - v[2];
  const double e2x = v[6] - v[0];
  const double e2y = v[7] - v[1];
  const double e2z = v[8] - v[2];
  const double cx = e1y * e2z - e1z * e2y;
  const double cy = e1z * e2x - e1x * e2z;
  const double cz = e1x * e2y - e1y * e2x;
  return !(cx * cx + cy * cy + cz * cz > 0);
}

/// Read a little-endian IEEE-754 float32 from `bytes` at byte offset `off`.
/// Mirrors DataView.getFloat32(off, /*littleEndian=*/true).
float getFloat32LE(const std::vector<uint8_t>& bytes, size_t off) {
  uint32_t bits = static_cast<uint32_t>(bytes[off]) |
                  (static_cast<uint32_t>(bytes[off + 1]) << 8) |
                  (static_cast<uint32_t>(bytes[off + 2]) << 16) |
                  (static_cast<uint32_t>(bytes[off + 3]) << 24);
  float f;
  std::memcpy(&f, &bits, sizeof f);
  return f;
}

/// Read a little-endian uint32 from `bytes` at byte offset `off`.
/// Mirrors DataView.getUint32(off, /*littleEndian=*/true).
uint32_t getUint32LE(const std::vector<uint8_t>& bytes, size_t off) {
  return static_cast<uint32_t>(bytes[off]) |
         (static_cast<uint32_t>(bytes[off + 1]) << 8) |
         (static_cast<uint32_t>(bytes[off + 2]) << 16) |
         (static_cast<uint32_t>(bytes[off + 3]) << 24);
}

/// Parse a full token as JS Number() does: strtod over the whole string, requiring the ENTIRE
/// token to be consumed (JS Number() returns NaN on any trailing garbage). Accepts the tokens
/// the TS accepts — "1e+5", leading "+", "Infinity" (strtod parses "inf"/"infinity"
/// case-insensitively). An unparseable/partly-parsed token yields NaN, so isDegenerate's
/// !Number.isFinite path drops it — but the ASCII parser's own finiteness check throws first,
/// exactly like the TS.
double jsNumber(const std::string& tok) {
  const char* c = tok.c_str();
  char* end = nullptr;
  const double d = std::strtod(c, &end);
  if (end != c + tok.size()) {
    return std::nan("");  // trailing non-numeric chars ⇒ JS Number() is NaN
  }
  return d;
}

cryo::TriangleMesh parseBinary(const std::vector<uint8_t>& buffer, uint32_t count) {
  std::array<double, 9> TRI{};
  std::vector<float> positions(static_cast<size_t>(count) * 9, 0.0f);
  size_t w = 0;
  for (uint32_t t = 0; t < count; t++) {
    // 84-byte preamble, 50 bytes per triangle: 12-byte normal (ignored),
    // 36 bytes of vertices, 2-byte attribute. Offsets are not 4-aligned → DataView.
    const size_t base = 84 + 50 * static_cast<size_t>(t) + 12;
    for (int a = 0; a < 9; a++) TRI[a] = getFloat32LE(buffer, base + 4 * static_cast<size_t>(a));
    if (!isDegenerate(TRI)) {
      for (int a = 0; a < 9; a++) positions[w + a] = static_cast<float>(TRI[a]);
      w += 9;
    }
  }
  if (w != positions.size()) positions.resize(w);
  return {positions};
}

/// True when byte `c` is JS regex \s (whitespace): space, tab, LF, VT, FF, CR (the ASCII
/// subset the fixtures exercise; TS \s also covers a few Unicode spaces not used here).
bool isSpace(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

/// Transliteration of the /\bvertex\s+([^\s]+)\s+([^\s]+)\s+([^\s]+)/g scan: find each
/// whole-word "vertex" followed by three whitespace-delimited non-space tokens.
cryo::TriangleMesh parseASCII(const std::string& text) {
  std::vector<double> coords;
  const size_t n = text.size();
  size_t i = 0;
  const std::string kw = "vertex";
  while (i < n) {
    // Locate the next "vertex" keyword.
    const size_t pos = text.find(kw, i);
    if (pos == std::string::npos) break;
    // \b before "vertex": the preceding char must not be a word char [A-Za-z0-9_].
    const bool wordBefore =
        pos > 0 && (std::isalnum(static_cast<unsigned char>(text[pos - 1])) || text[pos - 1] == '_');
    if (wordBefore) {
      i = pos + 1;
      continue;
    }
    size_t p = pos + kw.size();
    // \s+ then a non-space token, three times.
    std::array<std::string, 3> tokens;
    bool matched = true;
    for (int a = 0; a < 3; a++) {
      // Require at least one whitespace char.
      if (p >= n || !isSpace(static_cast<unsigned char>(text[p]))) {
        matched = false;
        break;
      }
      while (p < n && isSpace(static_cast<unsigned char>(text[p]))) p++;
      // [^\s]+ — at least one non-space char.
      const size_t start = p;
      while (p < n && !isSpace(static_cast<unsigned char>(text[p]))) p++;
      if (p == start) {
        matched = false;
        break;
      }
      tokens[static_cast<size_t>(a)] = text.substr(start, p - start);
    }
    if (!matched) {
      i = pos + 1;
      continue;
    }
    const double x = jsNumber(tokens[0]);
    const double y = jsNumber(tokens[1]);
    const double z = jsNumber(tokens[2]);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
      throw std::runtime_error("Malformed ASCII STL: non-numeric vertex");
    }
    coords.push_back(x);
    coords.push_back(y);
    coords.push_back(z);
    i = p;  // regex /g continues after the full match
  }
  if (coords.size() == 0) {
    throw std::runtime_error("Malformed ASCII STL: no vertices found");
  }
  if (coords.size() % 9 != 0) {
    throw std::runtime_error("Malformed ASCII STL: vertex count is not a multiple of 3");
  }
  std::array<double, 9> TRI{};
  std::vector<float> positions(coords.size(), 0.0f);
  size_t w = 0;
  for (size_t t = 0; t < coords.size(); t += 9) {
    for (int a = 0; a < 9; a++) TRI[a] = coords[t + static_cast<size_t>(a)];
    if (!isDegenerate(TRI)) {
      for (int a = 0; a < 9; a++) positions[w + a] = static_cast<float>(TRI[a]);
      w += 9;
    }
  }
  if (w != positions.size()) positions.resize(w);
  return {positions};
}

/// The throwing core (mirrors the TS parseSTL body 1:1). parseSTL() wraps this and converts a
/// throw into an empty mesh per the C++ contract.
cryo::TriangleMesh parseSTLOrThrow(const std::vector<uint8_t>& buffer) {
  const size_t byteLength = buffer.size();
  if (byteLength >= 84) {
    const uint32_t count = getUint32LE(buffer, 80);
    if (84 + 50 * static_cast<size_t>(count) == byteLength) return parseBinary(buffer, count);
  }
  const std::vector<uint8_t>& bytes = buffer;
  const size_t headLen = bytes.size() < 256 ? bytes.size() : 256;
  // head = decode(bytes[0..headLen]).trimStart().toLowerCase()
  std::string head(reinterpret_cast<const char*>(bytes.data()), headLen);
  size_t s = 0;
  while (s < head.size() && isSpace(static_cast<unsigned char>(head[s]))) s++;
  head = head.substr(s);
  for (char& ch : head) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  if (head.rfind("solid", 0) == 0) {  // startsWith("solid")
    std::string full(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return parseASCII(full);
  }
  throw std::runtime_error(
      "Unrecognized STL file: not a valid binary STL (84 + 50·n byte layout) and not ASCII "
      "(does not start with \"solid\")");
}

}  // namespace

/// Parse a binary or ASCII STL file. Units are as-authored — caller scales.
cryo::TriangleMesh parseSTL(const std::vector<uint8_t>& bytes) {
  try {
    return parseSTLOrThrow(bytes);
  } catch (const std::exception&) {
    return {};  // contract: malformed/empty input yields an empty mesh (TS throws).
  }
}

/// Returns a NEW mesh with every coordinate multiplied by `factor`.
cryo::TriangleMesh scaleMesh(const cryo::TriangleMesh& mesh, double factor) {
  const std::vector<float>& p = mesh.positions;
  std::vector<float> out(p.size(), 0.0f);
  for (size_t i = 0; i < p.size(); i++) {
    // TS: out[i] = p[i] * factor — the multiply is JS f64 (p[i] widens, factor is f64),
    // then the Float32Array store rounds to f32.
    out[i] = static_cast<float>(static_cast<double>(p[i]) * factor);
  }
  return {out};
}

/// Axis-aligned bounding box of a mesh. (TS throws on an empty mesh; the C++ contract returns
/// zeros — mirrored here.)
MeshBounds meshBounds(const cryo::TriangleMesh& mesh) {
  const std::vector<float>& p = mesh.positions;
  if (p.size() == 0) return {};
  MeshBounds b;
  b.min = {INFINITY, INFINITY, INFINITY};
  b.max = {-INFINITY, -INFINITY, -INFINITY};
  for (size_t i = 0; i < p.size(); i += 3) {
    for (int a = 0; a < 3; a++) {
      const double v = p[i + static_cast<size_t>(a)];
      if (v < b.min[static_cast<size_t>(a)]) b.min[static_cast<size_t>(a)] = v;
      if (v > b.max[static_cast<size_t>(a)]) b.max[static_cast<size_t>(a)] = v;
    }
  }
  return b;
}

}  // namespace cryo::plate
