// ============================================================================================
// common.hpp - the E19 alpha determinism kit (plan 2.9) and the output writers (plan 6.3).
//
//   Pool, resolveWidth      the conduction ThreadPool and its width rule (cpu_threads.hpp)
//   dotFixed, sumFixed      the fixed 256-block reduction of libs/conduction/src/cg_cpu.cpp
//   maxAbs                  an order-free maximum (max is exact, so any order gives the same bits)
//   forEach                 ThreadPool::parallelFor over [0, n), static contiguous partition
//   fmt                     std::to_chars shortest round-trip; NaN and infinities print null
//   JsonWriter, TsvWriter   the compared-file formats (binary mode, LF, fixed key order)
//   writeRss                peak resident memory from the OS at exit (--rss-file; not compared)
//
// Nothing here reads a clock, draws a random number or reads hardware_concurrency; the width
// rule reads it once, outside the math, through cryo::conduction::resolveCpuThreadCount.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "thread_pool.hpp"

namespace e19a {

/// Constant fluid properties at T_in = 300 K (plan 2.1).
struct Props {
  double rho = 996.6;
  double mu = 8.54e-4;
  double kf = 0.61;
  double cp = 4180.0;
  double Tin = 300.0;
};

/// The conduction ThreadPool at a fixed width. The width steers only how work is distributed.
struct Pool {
  explicit Pool(unsigned width);
  cryo::conduction::ThreadPool tp;
  unsigned width() const { return tp.size(); }
};

/// = cryo::conduction::resolveCpuThreadCount(requested, unknowns): an explicit request wins,
/// then CRYO_SOLVER_THREADS, then the size-based automatic rule.
unsigned resolveWidth(int requested, int64_t unknowns);

/// sum_i a[i] b[i] with the fixed 256-block reduction (cg_cpu.cpp dotReduce). The result is a
/// pure function of the data and n, never of the pool width.
double dotFixed(Pool& pool, const double* a, const double* b, int64_t n);
/// sum_i a[i] with the same 256 blocks and tree.
double sumFixed(Pool& pool, const double* a, int64_t n);
/// max_i |a[i]|; NaN if any element is NaN. Order-free (max is exact), computed per fixed block.
double maxAbs(Pool& pool, const double* a, int64_t n);
/// sqrt(dotFixed(a, a)).
double norm2Fixed(Pool& pool, const double* a, int64_t n);

/// Run body(begin, end) over a static contiguous partition of [0, n). Every write inside the
/// body must go to an index owned by the iteration (plan section 0).
template <class F>
void forEach(Pool& pool, int64_t n, F&& body) {
  if (n <= 0) return;
  pool.tp.parallelFor(static_cast<std::size_t>(n), [&](std::size_t b, std::size_t e) {
    body(static_cast<int64_t>(b), static_cast<int64_t>(e));
  });
}

// ---- formatting (plan 6.3) -------------------------------------------------------------------

/// Shortest round-trip text of v (std::to_chars, no precision argument). NaN and infinities
/// print "null" and raise the process-wide non-finite flag (fmtSawNonFinite).
std::string fmt(double v);
std::string fmt(int64_t v);
inline std::string fmt(int v) { return fmt(static_cast<int64_t>(v)); }
inline std::string fmt(unsigned v) { return fmt(static_cast<int64_t>(v)); }
bool fmtSawNonFinite();
void fmtResetNonFinite();

/// "[a, b, c]" with fmt on every element.
std::string fmtArray(const std::vector<double>& v);
std::string fmtArray(const std::vector<int64_t>& v);
std::string fmtArray(const std::vector<int>& v);

/// A JSON object with a fixed key order: one key per line, two spaces of indent per level,
/// arrays inline with ", ", no trailing spaces, final LF.
class JsonWriter {
 public:
  JsonWriter();
  void beginObject(const std::string& key);  ///< nested object under key
  void endObject();
  void kv(const std::string& key, double v);
  void kv(const std::string& key, int64_t v);
  void kv(const std::string& key, int v) { kv(key, static_cast<int64_t>(v)); }
  void kv(const std::string& key, bool v);
  void kv(const std::string& key, const std::string& v);
  void kv(const std::string& key, const char* v) { kv(key, std::string(v)); }
  void kvArray(const std::string& key, const std::vector<double>& v);
  void kvArray(const std::string& key, const std::vector<int64_t>& v);
  void kvArray(const std::string& key, const std::vector<int>& v);
  /// Already-formatted JSON text (an inline array of arrays, say).
  void kvRaw(const std::string& key, const std::string& raw);
  /// The finished text (closes the root object). Call once.
  std::string finish();

 private:
  void keyPrefix(const std::string& key);
  std::string out_;
  std::vector<bool> first_;  // per open object: no member written yet
};

std::string jsonString(const std::string& s);

/// A tab-separated file: a header line, then rows, LF, binary mode. Throws on a column-count
/// mismatch or an I/O failure.
class TsvWriter {
 public:
  TsvWriter() = default;
  /// Open path (truncating) and write the header.
  void open(const std::string& path, const std::vector<std::string>& header);
  bool isOpen() const { return out_.is_open(); }
  void col(double v);
  void col(int64_t v);
  void col(int v) { col(static_cast<int64_t>(v)); }
  void col(const std::string& v);
  void endRow();
  void close();

 private:
  std::ofstream out_;
  std::size_t nCols_{0};
  std::size_t cur_{0};
  std::string line_;
};

/// Write text to path in binary mode (no newline translation). Throws on failure.
void writeFile(const std::string& path, const std::string& text);
/// Create the run output directory; refuses (throws) if it already exists.
void makeOutDir(const std::string& path);
/// Peak resident memory of this process from the OS, one line "peakRssBytes <n>". Linux:
/// VmHWM of /proc/self/status; Windows: PeakWorkingSetSize. Not a compared file.
bool writeRss(const std::string& path);
/// The machine's name for run-info.json (not compared); "unknown" when the OS does not say.
std::string hostName();
/// The value of an environment variable, and whether it is set.
bool envValue(const char* name, std::string& value);

}  // namespace e19a
