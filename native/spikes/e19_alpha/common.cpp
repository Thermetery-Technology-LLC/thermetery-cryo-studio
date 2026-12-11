// ============================================================================================
// common.cpp - see common.hpp.
// ============================================================================================
#include "common.hpp"

#include <array>
#include <charconv>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#endif

#include "cpu_threads.hpp"

namespace e19a {

Pool::Pool(unsigned width) : tp(static_cast<int>(width < 1u ? 1u : width)) {}

unsigned resolveWidth(int requested, int64_t unknowns) {
  return cryo::conduction::resolveCpuThreadCount(requested, unknowns);
}

// ---- the fixed 256-block reduction --------------------------------------------------------------
// Verbatim copy of blockRange, combineTree and dotReduce from libs/conduction/src/cg_cpu.cpp
// (kBlocks = 256), so that the spike's reductions have the solver's shape; E19.g1 extracts a
// shared header later. Block b covers [b ceil(n/256), min(n, (b+1) ceil(n/256))), each block is
// summed sequentially in ascending order, and the 256 partials are combined by a fixed binary
// tree on the calling thread: the result is a pure function of n and the data.
namespace {

constexpr int64_t kBlocks = 256;

struct BlockRange {
  int64_t begin;
  int64_t end;
};
inline BlockRange blockRange(int64_t n, int64_t b) {
  const int64_t chunk = (n + kBlocks - 1) / kBlocks;  // ceil(n/K)
  int64_t begin = b * chunk;
  int64_t end = begin + chunk;
  if (begin > n) begin = n;
  if (end > n) end = n;
  return {begin, end};
}

double combineTree(std::array<double, kBlocks>& part) {
  int64_t width = kBlocks;
  while (width > 1) {
    const int64_t half = width / 2;
    for (int64_t i = 0; i < half; i++) part[static_cast<size_t>(i)] += part[static_cast<size_t>(i + half)];
    width = half;
  }
  return part[0];
}

double dotReduce(cryo::conduction::ThreadPool& pool, const double* a, const double* bb, int64_t n) {
  std::array<double, kBlocks> part{};  // value-initialized to 0.0
  pool.parallelFor(static_cast<std::size_t>(kBlocks), [&](std::size_t blkBegin, std::size_t blkEnd) {
    for (std::size_t blk = blkBegin; blk < blkEnd; ++blk) {
      const BlockRange rng = blockRange(n, static_cast<int64_t>(blk));
      double s = 0.0;
      for (int64_t i = rng.begin; i < rng.end; ++i) s += a[i] * bb[i];
      part[blk] = s;
    }
  });
  return combineTree(part);
}

// The same blocks and tree for a plain sum (not in cg_cpu.cpp; same shape).
double sumReduce(cryo::conduction::ThreadPool& pool, const double* a, int64_t n) {
  std::array<double, kBlocks> part{};
  pool.parallelFor(static_cast<std::size_t>(kBlocks), [&](std::size_t blkBegin, std::size_t blkEnd) {
    for (std::size_t blk = blkBegin; blk < blkEnd; ++blk) {
      const BlockRange rng = blockRange(n, static_cast<int64_t>(blk));
      double s = 0.0;
      for (int64_t i = rng.begin; i < rng.end; ++i) s += a[i];
      part[blk] = s;
    }
  });
  return combineTree(part);
}

}  // namespace

double dotFixed(Pool& pool, const double* a, const double* b, int64_t n) {
  if (n <= 0) return 0.0;
  return dotReduce(pool.tp, a, b, n);
}

double sumFixed(Pool& pool, const double* a, int64_t n) {
  if (n <= 0) return 0.0;
  return sumReduce(pool.tp, a, n);
}

double norm2Fixed(Pool& pool, const double* a, int64_t n) {
  return std::sqrt(dotFixed(pool, a, a, n));
}

double maxAbs(Pool& pool, const double* a, int64_t n) {
  if (n <= 0) return 0.0;
  std::array<double, kBlocks> part{};
  std::array<unsigned char, kBlocks> nan{};
  pool.tp.parallelFor(static_cast<std::size_t>(kBlocks), [&](std::size_t blkBegin, std::size_t blkEnd) {
    for (std::size_t blk = blkBegin; blk < blkEnd; ++blk) {
      const BlockRange rng = blockRange(n, static_cast<int64_t>(blk));
      double m = 0.0;
      unsigned char sawNan = 0;
      for (int64_t i = rng.begin; i < rng.end; ++i) {
        const double v = std::fabs(a[i]);
        if (std::isnan(v)) sawNan = 1;
        else if (v > m) m = v;
      }
      part[blk] = m;
      nan[blk] = sawNan;
    }
  });
  double m = 0.0;
  for (int64_t b = 0; b < kBlocks; ++b) {
    if (nan[static_cast<size_t>(b)] != 0) return std::nan("");
    if (part[static_cast<size_t>(b)] > m) m = part[static_cast<size_t>(b)];
  }
  return m;
}

// ---- formatting -----------------------------------------------------------------------------------
namespace {
bool g_nonFinite = false;  // written by output code only, which runs on the calling thread
}

std::string fmt(double v) {
  if (!std::isfinite(v)) {
    g_nonFinite = true;
    return "null";
  }
  char buf[64];
  const std::to_chars_result r = std::to_chars(buf, buf + sizeof(buf), v);
  if (r.ec != std::errc()) throw std::runtime_error("fmt: to_chars failed");
  return std::string(buf, r.ptr);
}

std::string fmt(int64_t v) {
  char buf[32];
  const std::to_chars_result r = std::to_chars(buf, buf + sizeof(buf), v);
  if (r.ec != std::errc()) throw std::runtime_error("fmt: to_chars failed");
  return std::string(buf, r.ptr);
}

bool fmtSawNonFinite() { return g_nonFinite; }
void fmtResetNonFinite() { g_nonFinite = false; }

namespace {
template <class T>
std::string fmtArrayT(const std::vector<T>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (i > 0) s += ", ";
    s += fmt(v[i]);
  }
  s += "]";
  return s;
}
}  // namespace

std::string fmtArray(const std::vector<double>& v) { return fmtArrayT(v); }
std::string fmtArray(const std::vector<int64_t>& v) { return fmtArrayT(v); }
std::string fmtArray(const std::vector<int>& v) { return fmtArrayT(v); }

std::string jsonString(const std::string& s) {
  std::string o = "\"";
  for (const char c : s) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c == '\n') o += "\\n";
    else if (c == '\t') o += "\\t";
    else if (u < 0x20u) {
      static const char hex[] = "0123456789abcdef";
      o += "\\u00";
      o += hex[(u >> 4) & 0xFu];
      o += hex[u & 0xFu];
    } else {
      o += c;
    }
  }
  o += "\"";
  return o;
}

// ---- JsonWriter -------------------------------------------------------------------------------------
JsonWriter::JsonWriter() {
  out_ = "{";
  first_.push_back(true);
}

void JsonWriter::keyPrefix(const std::string& key) {
  if (first_.empty()) throw std::runtime_error("JsonWriter: write after finish");
  if (!first_.back()) out_ += ",";
  first_.back() = false;
  out_ += "\n";
  out_.append(2 * first_.size(), ' ');
  out_ += jsonString(key);
  out_ += ": ";
}

void JsonWriter::beginObject(const std::string& key) {
  keyPrefix(key);
  out_ += "{";
  first_.push_back(true);
}

void JsonWriter::endObject() {
  if (first_.size() < 2) throw std::runtime_error("JsonWriter: endObject without beginObject");
  const bool empty = first_.back();
  first_.pop_back();
  if (!empty) {
    out_ += "\n";
    out_.append(2 * first_.size(), ' ');
  }
  out_ += "}";
}

void JsonWriter::kv(const std::string& key, double v) { keyPrefix(key); out_ += fmt(v); }
void JsonWriter::kv(const std::string& key, int64_t v) { keyPrefix(key); out_ += fmt(v); }
void JsonWriter::kv(const std::string& key, bool v) { keyPrefix(key); out_ += v ? "true" : "false"; }
void JsonWriter::kv(const std::string& key, const std::string& v) { keyPrefix(key); out_ += jsonString(v); }
void JsonWriter::kvArray(const std::string& key, const std::vector<double>& v) { keyPrefix(key); out_ += fmtArray(v); }
void JsonWriter::kvArray(const std::string& key, const std::vector<int64_t>& v) { keyPrefix(key); out_ += fmtArray(v); }
void JsonWriter::kvArray(const std::string& key, const std::vector<int>& v) { keyPrefix(key); out_ += fmtArray(v); }
void JsonWriter::kvRaw(const std::string& key, const std::string& raw) { keyPrefix(key); out_ += raw; }

std::string JsonWriter::finish() {
  if (first_.size() != 1) throw std::runtime_error("JsonWriter: unclosed object at finish");
  const bool empty = first_.back();
  first_.pop_back();
  if (!empty) out_ += "\n";
  out_ += "}\n";
  return out_;
}

// ---- TsvWriter --------------------------------------------------------------------------------------
void TsvWriter::open(const std::string& path, const std::vector<std::string>& header) {
  out_.open(path, std::ios::binary | std::ios::trunc);
  if (!out_) throw std::runtime_error("cannot open " + path);
  nCols_ = header.size();
  std::string h;
  for (std::size_t i = 0; i < header.size(); ++i) {
    if (i > 0) h += "\t";
    h += header[i];
  }
  h += "\n";
  out_.write(h.data(), static_cast<std::streamsize>(h.size()));
  if (!out_) throw std::runtime_error("write failed: " + path);
  cur_ = 0;
  line_.clear();
}

void TsvWriter::col(const std::string& v) {
  if (cur_ >= nCols_) throw std::runtime_error("TsvWriter: too many columns");
  if (cur_ > 0) line_ += "\t";
  line_ += v;
  ++cur_;
}
void TsvWriter::col(double v) { col(fmt(v)); }
void TsvWriter::col(int64_t v) { col(fmt(v)); }

void TsvWriter::endRow() {
  if (cur_ != nCols_) throw std::runtime_error("TsvWriter: row has the wrong column count");
  line_ += "\n";
  out_.write(line_.data(), static_cast<std::streamsize>(line_.size()));
  out_.flush();
  if (!out_) throw std::runtime_error("TsvWriter: write failed");
  line_.clear();
  cur_ = 0;
}

void TsvWriter::close() {
  if (out_.is_open()) out_.close();
}

// ---- files --------------------------------------------------------------------------------------------
void writeFile(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) throw std::runtime_error("cannot open " + path);
  f.write(text.data(), static_cast<std::streamsize>(text.size()));
  f.close();
  if (!f) throw std::runtime_error("write failed: " + path);
}

void makeOutDir(const std::string& path) {
  namespace fs = std::filesystem;
  std::error_code ec;
  if (fs::exists(fs::path(path), ec)) throw std::runtime_error("--out exists (refused): " + path);
  if (!fs::create_directories(fs::path(path), ec) || ec)
    throw std::runtime_error("cannot create --out " + path);
}

bool writeRss(const std::string& path) {
  int64_t peak = -1;
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS pmc;
  pmc.cb = sizeof(pmc);
  if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)) != 0)
    peak = static_cast<int64_t>(pmc.PeakWorkingSetSize);
#else
  std::ifstream st("/proc/self/status");
  std::string line;
  while (std::getline(st, line)) {
    if (line.rfind("VmHWM:", 0) == 0) {
      int64_t kb = 0;
      bool any = false;
      for (const char c : line) {
        if (c >= '0' && c <= '9') {
          kb = kb * 10 + (c - '0');
          any = true;
        }
      }
      if (any) peak = kb * 1024;
      break;
    }
  }
#endif
  if (peak < 0) return false;
  writeFile(path, "peakRssBytes " + fmt(peak) + "\n");
  return true;
}

std::string hostName() {
#ifdef _WIN32
  char buf[256];
  DWORD size = static_cast<DWORD>(sizeof(buf));
  if (GetComputerNameA(buf, &size) != 0) return std::string(buf, static_cast<std::size_t>(size));
#else
  char buf[256] = {0};
  if (gethostname(buf, sizeof(buf) - 1) == 0) return std::string(buf);
#endif
  return "unknown";
}

bool envValue(const char* name, std::string& value) {
  const char* v = std::getenv(name);
  if (v == nullptr) return false;
  value = v;
  return true;
}

}  // namespace e19a
