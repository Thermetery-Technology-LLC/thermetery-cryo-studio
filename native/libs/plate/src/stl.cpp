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

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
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

/// True when byte `c` is JS whitespace within a token (ASCII subset of StrWhiteSpaceChar):
/// space, tab, LF, VT, FF, CR. (JS trims a wider Unicode set incl. NBSP/U+FEFF, but STL vertex
/// tokens are ASCII; the multi-byte members are handled at the head-trim/BOM level below.)
bool isJsSpace(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

/// Faithful port of JS `Number(string)` coercion (ECMAScript StringToNumber → StrNumericLiteral)
/// — NOT `strtod`. `strtod` diverges from JS in several ways this reimplements exactly:
///   ACCEPTS: decimal floats ("1e-5", leading "+"/"-", "0.5", ".5", "5."), leading/trailing JS
///     whitespace; unsigned `0x`/`0X` hex, `0o`/`0O` octal, `0b`/`0B` binary INTEGER literals
///     (integer value); the exact words "Infinity" / "+Infinity" / "-Infinity"; an empty /
///     all-whitespace string → +0 (Number("")===0).
///   REJECTS (→ NaN, differing from strtod): hex-FLOATS with a binary `p` exponent
///     ("0x1p4", "0X1.8p1") — strtod parses these finite, JS does not; the lower-case words
///     "inf"/"infinity"/"nan" that are not exactly "Infinity" — strtod accepts them, JS does
///     not; and ANY token with trailing garbage after the number (Number("1.0x")===NaN).
/// A vertex token that yields NaN here is caught by parseASCII's !isFinite check → throw →
/// (contract) empty mesh, matching the TS end-to-end.
double jsNumber(const std::string& tok) {
  // 1. Trim leading/trailing JS whitespace (ASCII subset).
  size_t a = 0, b = tok.size();
  while (a < b && isJsSpace(static_cast<unsigned char>(tok[a]))) a++;
  while (b > a && isJsSpace(static_cast<unsigned char>(tok[b - 1]))) b--;
  const std::string s = tok.substr(a, b - a);

  // 2. Empty (or all-whitespace) → +0, per Number("") === 0.
  if (s.empty()) return 0.0;

  // 3. Exact-case Infinity words.
  if (s == "Infinity" || s == "+Infinity") return INFINITY;
  if (s == "-Infinity") return -INFINITY;

  // 4. Unsigned radix-prefixed INTEGER literals (0x/0o/0b). No sign, no fraction/exponent; JS
  //    parses the whole run of radix digits and rejects any stray char.
  if (s.size() >= 2 && s[0] == '0') {
    int radix = 0;
    switch (s[1]) {
      case 'x': case 'X': radix = 16; break;
      case 'o': case 'O': radix = 8; break;
      case 'b': case 'B': radix = 2; break;
      default: break;
    }
    if (radix != 0) {
      if (s.size() == 2) return std::nan("");  // "0x" with no digits → NaN
      double value = 0.0;
      for (size_t i = 2; i < s.size(); i++) {
        const unsigned char ch = static_cast<unsigned char>(s[i]);
        int digit;
        if (ch >= '0' && ch <= '9') digit = ch - '0';
        else if (ch >= 'a' && ch <= 'f') digit = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10;
        else return std::nan("");  // non-radix char anywhere ⇒ NaN (no trailing garbage)
        if (digit >= radix) return std::nan("");
        value = value * radix + digit;
      }
      return value;
    }
  }

  // 5. StrDecimalLiteral: optional sign, decimal digits with optional '.' and optional e/E
  //    exponent. Validate the grammar explicitly (NO hex-float 'p', NO trailing garbage), then
  //    let strtod compute the correctly-rounded double over the validated ASCII.
  size_t i = 0;
  const size_t n = s.size();
  if (s[i] == '+' || s[i] == '-') i++;
  bool digitsBefore = false, digitsAfter = false;
  while (i < n && s[i] >= '0' && s[i] <= '9') { i++; digitsBefore = true; }
  if (i < n && s[i] == '.') {
    i++;
    while (i < n && s[i] >= '0' && s[i] <= '9') { i++; digitsAfter = true; }
  }
  if (!digitsBefore && !digitsAfter) return std::nan("");  // needs at least one digit
  if (i < n && (s[i] == 'e' || s[i] == 'E')) {
    i++;
    if (i < n && (s[i] == '+' || s[i] == '-')) i++;
    bool expDigits = false;
    while (i < n && s[i] >= '0' && s[i] <= '9') { i++; expDigits = true; }
    if (!expDigits) return std::nan("");  // exponent needs digits
  }
  if (i != n) return std::nan("");  // trailing garbage ⇒ NaN (Number("1.0x") === NaN)

  // Grammar-validated decimal literal → correctly-rounded double.
  return std::strtod(s.c_str(), nullptr);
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
      // Require at least one whitespace char. (JS regex \s == our ASCII whitespace set.)
      if (p >= n || !isJsSpace(static_cast<unsigned char>(text[p]))) {
        matched = false;
        break;
      }
      while (p < n && isJsSpace(static_cast<unsigned char>(text[p]))) p++;
      // [^\s]+ — at least one non-space char.
      const size_t start = p;
      while (p < n && !isJsSpace(static_cast<unsigned char>(text[p]))) p++;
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
  // JS String.trimStart() strips the full JS WhiteSpace set INCLUDING U+FEFF (BOM). In UTF-8
  // that leading BOM is the 3 bytes EF BB BF; strip it first, then ASCII whitespace, so a
  // BOM-prefixed ASCII "solid" file is detected as ASCII (matches TS).
  if (head.size() >= 3 && static_cast<unsigned char>(head[0]) == 0xEF &&
      static_cast<unsigned char>(head[1]) == 0xBB && static_cast<unsigned char>(head[2]) == 0xBF) {
    s = 3;
  }
  while (s < head.size() && isJsSpace(static_cast<unsigned char>(head[s]))) s++;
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

/// Axis-aligned bounding box of a mesh.
///
/// INTENTIONAL NATIVE DIVERGENCE from the TS: TS `meshBounds` THROWS on an empty mesh
/// (`throw new Error('meshBounds: empty mesh')`). The C++ contract (stl.hpp) declares a
/// value-returning `MeshBounds` with no error channel, so we return an all-zeros MeshBounds
/// (`{}`) for an empty mesh instead of throwing. This is a deliberate contract choice for the
/// native tree — callers here guard emptiness upstream; the divergence never reaches a golden
/// (meshBounds is not gated) and is documented here rather than in the [F]-fixed header.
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

/// Returns a NEW mesh with every vertex rotated by `turns` × 90° right-handed about `axis`.
cryo::TriangleMesh rotateMesh90(const cryo::TriangleMesh& mesh, RotAxis axis, int turns) {
  const int n = ((turns % 4) + 4) % 4;
  std::vector<float> out = mesh.positions;
  for (int step = 0; step < n; step++) {
    for (size_t i = 0; i + 2 < out.size(); i += 3) {
      const float x = out[i];
      const float y = out[i + 1];
      const float z = out[i + 2];
      if (axis == RotAxis::X) {
        out[i + 1] = -z;
        out[i + 2] = y;
      } else if (axis == RotAxis::Y) {
        out[i] = z;
        out[i + 2] = -x;
      } else {
        out[i] = -y;
        out[i + 1] = x;
      }
    }
  }
  return {std::move(out)};
}

/// Returns a NEW mesh with (dx, dy, dz) meters added per-axis (single f64 add, one f32 store
/// rounding — matches `static_cast<float>(double + double)`).
cryo::TriangleMesh translateMesh(const cryo::TriangleMesh& mesh, double dx, double dy,
                                 double dz) {
  const std::array<double, 3> d{dx, dy, dz};
  const std::vector<float>& p = mesh.positions;
  std::vector<float> out(p.size(), 0.0f);
  for (size_t i = 0; i < p.size(); i++) {
    out[i] = static_cast<float>(static_cast<double>(p[i]) + d[i % 3]);
  }
  return {std::move(out)};
}

namespace {

/// f32 vertex weld key: the three coordinate bit patterns, with −0.0f normalized to +0.0f so
/// it welds with +0.0f (matches the web's `${-0}` === "0" template-literal string key).
using VertexKey = std::array<uint32_t, 3>;

VertexKey vertexKey(const std::vector<float>& p, size_t base) {
  VertexKey key{};
  for (int a = 0; a < 3; a++) {
    float v = p[base + static_cast<size_t>(a)];
    if (v == 0.0f) v = 0.0f;  // normalize -0.0f -> +0.0f
    key[static_cast<size_t>(a)] = std::bit_cast<uint32_t>(v);
  }
  return key;
}

}  // namespace

/// Splits a mesh into connected components (union-find over triangles, welded by exact f32
/// vertex equality). See stl.hpp for the pinned ordering/weld-key contract.
std::vector<cryo::TriangleMesh> splitComponents(const cryo::TriangleMesh& mesh) {
  const std::vector<float>& p = mesh.positions;
  const size_t triCount = p.size() / 9;
  if (triCount == 0) return {};

  // Union-find over triangle indices.
  std::vector<int> parent(triCount);
  for (size_t t = 0; t < triCount; t++) parent[t] = static_cast<int>(t);
  auto find = [&](int a) {
    while (parent[static_cast<size_t>(a)] != a) {
      parent[static_cast<size_t>(a)] = parent[static_cast<size_t>(parent[static_cast<size_t>(a)])];
      a = parent[static_cast<size_t>(a)];
    }
    return a;
  };
  auto unite = [&](int a, int b) {
    const int ra = find(a);
    const int rb = find(b);
    if (ra != rb) parent[static_cast<size_t>(ra)] = rb;
  };

  // Weld: first triangle to touch each exact vertex key is unioned with every later triangle
  // that touches the same key.
  std::map<VertexKey, int> vertexFirstTri;
  for (size_t t = 0; t < triCount; t++) {
    for (int v = 0; v < 3; v++) {
      const size_t base = t * 9 + static_cast<size_t>(v) * 3;
      const VertexKey key = vertexKey(p, base);
      auto it = vertexFirstTri.find(key);
      if (it == vertexFirstTri.end()) {
        vertexFirstTri.emplace(key, static_cast<int>(t));
      } else {
        unite(static_cast<int>(t), it->second);
      }
    }
  }

  // Group by DSU root; iterating t ascending means each group's list is already in input
  // order, and its first entry is its smallest triangle index.
  std::map<int, std::vector<size_t>> rootTriangles;
  for (size_t t = 0; t < triCount; t++) {
    rootTriangles[find(static_cast<int>(t))].push_back(t);
  }

  std::vector<std::vector<size_t>> components;
  components.reserve(rootTriangles.size());
  for (auto& [root, list] : rootTriangles) components.push_back(std::move(list));
  std::sort(components.begin(), components.end(),
            [](const std::vector<size_t>& a, const std::vector<size_t>& b) {
              return a.front() < b.front();
            });

  std::vector<cryo::TriangleMesh> out;
  out.reserve(components.size());
  for (const std::vector<size_t>& triList : components) {
    std::vector<float> pos(triList.size() * 9, 0.0f);
    for (size_t i = 0; i < triList.size(); i++) {
      const size_t src = triList[i] * 9;
      for (int a = 0; a < 9; a++) pos[i * 9 + static_cast<size_t>(a)] = p[src + static_cast<size_t>(a)];
    }
    out.push_back({std::move(pos)});
  }
  return out;
}

}  // namespace cryo::plate
