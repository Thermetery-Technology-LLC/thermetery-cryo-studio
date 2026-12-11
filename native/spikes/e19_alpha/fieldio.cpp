// ============================================================================================
// fieldio.cpp - see fieldio.hpp.
// ============================================================================================
#include "fieldio.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace e19a {

namespace {

constexpr char kMagic[8] = {'E', '1', '9', 'A', 'F', 'L', 'D', '1'};

class File {
 public:
  File(const std::string& path, const char* mode) : f_(std::fopen(path.c_str(), mode)) {
    if (f_ == nullptr) throw std::runtime_error("cannot open " + path);
  }
  ~File() {
    if (f_ != nullptr) std::fclose(f_);
  }
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  std::FILE* get() const { return f_; }
  void close(const std::string& path) {
    const int rc = std::fclose(f_);
    f_ = nullptr;
    if (rc != 0) throw std::runtime_error("close failed: " + path);
  }

 private:
  std::FILE* f_;
};

void appendLE(std::vector<unsigned char>& out, uint64_t v, int bytes) {
  for (int i = 0; i < bytes; ++i) out.push_back(static_cast<unsigned char>((v >> (8 * i)) & 0xFFu));
}

uint64_t readLE(const unsigned char* p, int bytes) {
  uint64_t v = 0;
  for (int i = 0; i < bytes; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
  return v;
}

uint64_t bitsOf(double d) {
  uint64_t u = 0;
  std::memcpy(&u, &d, sizeof(u));
  return u;
}

double doubleOf(uint64_t u) {
  double d = 0;
  std::memcpy(&d, &u, sizeof(d));
  return d;
}

/// One header field: its little-endian bytes in one fwrite call.
void putField(std::FILE* f, uint64_t v, int bytes) {
  std::vector<unsigned char> b;
  appendLE(b, v, bytes);
  if (std::fwrite(b.data(), 1, b.size(), f) != b.size()) throw std::runtime_error("saveField: write failed");
}

void putArray(std::FILE* f, const std::vector<double>& a) {
  std::vector<unsigned char> b;
  b.reserve(8 * a.size());
  for (const double d : a) appendLE(b, bitsOf(d), 8);
  if (!b.empty() && std::fwrite(b.data(), 1, b.size(), f) != b.size()) throw std::runtime_error("saveField: write failed");
}

uint64_t getField(std::FILE* f, int bytes, const char* what) {
  unsigned char b[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  if (std::fread(b, 1, static_cast<std::size_t>(bytes), f) != static_cast<std::size_t>(bytes))
    throw std::runtime_error(std::string("loadField: file too short at ") + what);
  return readLE(b, bytes);
}

std::vector<double> getArray(std::FILE* f, int64_t n, const char* what) {
  std::vector<unsigned char> b(static_cast<std::size_t>(8 * n));
  if (n > 0 && std::fread(b.data(), 1, b.size(), f) != b.size())
    throw std::runtime_error(std::string("loadField: file too short in ") + what);
  std::vector<double> a(static_cast<std::size_t>(n));
  for (int64_t i = 0; i < n; ++i) a[static_cast<std::size_t>(i)] = doubleOf(readLE(&b[static_cast<std::size_t>(8 * i)], 8));
  return a;
}

int32_t caseIdOf(CaseKind k) {
  switch (k) {
    case CaseKind::Parallel: return 0;
    case CaseKind::Serpentine: return 1;
    case CaseKind::Bore: return 2;
  }
  return 0;
}

uint64_t u32(int32_t v) { return static_cast<uint64_t>(static_cast<uint32_t>(v)); }
uint64_t u64(int64_t v) { return static_cast<uint64_t>(v); }
int32_t s32(uint64_t v) { return static_cast<int32_t>(static_cast<uint32_t>(v)); }
int64_t s64(uint64_t v) { return static_cast<int64_t>(v); }

}  // namespace

int32_t fieldStatusCode(const std::string& status) {
  if (status == "converged") return 0;
  if (status == "stalled") return 1;
  if (status == "oscillating") return 2;
  if (status == "cap") return 3;
  if (status == "nonfinite") return 4;
  throw std::runtime_error("fieldStatusCode: unknown status '" + status + "'");
}

void saveField(const std::string& path, const Geometry& g, const Mac& mac, double mdotTotal, const Flow& flow,
               int32_t status, int32_t steps) {
  for (int a = 0; a < 3; ++a)
    if (static_cast<int64_t>(flow.m[static_cast<std::size_t>(a)].size()) != mac.F[static_cast<std::size_t>(a)].size())
      throw std::runtime_error("saveField: flux array size differs from the face space");
  if (static_cast<int64_t>(flow.p.size()) != g.fluidCells()) throw std::runtime_error("saveField: p has the wrong size");
  File f(path, "wb");
  if (std::fwrite(kMagic, 1, sizeof(kMagic), f.get()) != sizeof(kMagic)) throw std::runtime_error("saveField: write failed");
  putField(f.get(), u32(2), 4);
  putField(f.get(), u32(caseIdOf(g.kind)), 4);
  putField(f.get(), u32(g.cpm), 4);
  putField(f.get(), u32(status), 4);
  putField(f.get(), u32(steps), 4);
  putField(f.get(), u64(g.fluidCells()), 8);
  putField(f.get(), u64(mac.F[0].size()), 8);
  putField(f.get(), u64(mac.F[1].size()), 8);
  putField(f.get(), u64(mac.F[2].size()), 8);
  putField(f.get(), bitsOf(mdotTotal), 8);
  for (int a = 0; a < 3; ++a) putArray(f.get(), flow.m[static_cast<std::size_t>(a)]);
  putArray(f.get(), flow.p);
  f.close(path);
}

Flow loadField(const std::string& path, const Geometry& g, const Mac& mac, double& mdotTotal, FieldHeader* header) {
  File f(path, "rb");
  char magic[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  if (std::fread(magic, 1, sizeof(magic), f.get()) != sizeof(magic)) throw std::runtime_error("loadField: file too short at magic");
  if (std::memcmp(magic, kMagic, sizeof(kMagic)) != 0) throw std::runtime_error("loadField: not an E19AFLD1 file");
  FieldHeader h;
  h.version = s32(getField(f.get(), 4, "version"));
  if (h.version != 2) throw std::runtime_error("loadField: version " + std::to_string(h.version) + ", expected 2");
  h.caseId = s32(getField(f.get(), 4, "case"));
  h.cpm = s32(getField(f.get(), 4, "cpm"));
  h.status = s32(getField(f.get(), 4, "status"));
  h.steps = s32(getField(f.get(), 4, "steps"));
  h.fluidCells = s64(getField(f.get(), 8, "fluidCells"));
  for (int a = 0; a < 3; ++a) h.faces[a] = s64(getField(f.get(), 8, "faces"));
  h.mdotTotal = doubleOf(getField(f.get(), 8, "mdotTotal"));
  if (h.caseId != caseIdOf(g.kind) || h.cpm != g.cpm || h.fluidCells != g.fluidCells() || h.faces[0] != mac.F[0].size() ||
      h.faces[1] != mac.F[1].size() || h.faces[2] != mac.F[2].size())
    throw std::runtime_error("loadField: the header (case, cpm, fluid count, face counts) does not match the case");
  Flow flow;
  const char* names[3] = {"m[x]", "m[y]", "m[z]"};
  for (int a = 0; a < 3; ++a) flow.m[static_cast<std::size_t>(a)] = getArray(f.get(), h.faces[a], names[a]);
  flow.p = getArray(f.get(), h.fluidCells, "p");
  unsigned char extra = 0;
  if (std::fread(&extra, 1, 1, f.get()) != 0) throw std::runtime_error("loadField: trailing bytes after p");
  mdotTotal = h.mdotTotal;
  if (header != nullptr) *header = h;
  return flow;
}

}  // namespace e19a
