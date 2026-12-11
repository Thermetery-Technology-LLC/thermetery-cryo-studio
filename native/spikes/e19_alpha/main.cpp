// ============================================================================================
// main.cpp - the e19_alpha command line (E19.a1 spike; never merged, see README.md).
//
// Modes are added build step by build step (alpha plan, section 7). Every mode that writes a
// compared output keeps paths, widths, times and SHAs out of it (plan section 0).
// ============================================================================================
#include <cstdio>
#include <cstring>
#include <exception>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "checks.hpp"
#include "common.hpp"
#include "geometry.hpp"

#ifndef E19A_GIT_SHA
#define E19A_GIT_SHA "unknown"
#endif

namespace {

void printUsage(std::FILE* to) {
  std::fputs(
      "e19_alpha - E19 alpha CFD spike (test-only, never merged)\n"
      "\n"
      "usage:\n"
      "  e19_alpha check --which NAME[,NAME...] [--threads N] [--out DIR]\n"
      "                               analytic checks (built so far: v1, geom, mac, v2, v3,\n"
      "                               v4, v4-lite, v5, v12, mom, v6, v7, v9)\n"
      "  e19_alpha geometry --case par|serp|bore --cpm 2|3|4 [--out DIR]\n"
      "                               build the case and print its counts as JSON\n"
      "  e19_alpha --version          print the git SHA the build was configured at\n"
      "  e19_alpha --help             print this text\n"
      "\n"
      "common options:\n"
      "  --rss-file F                 write the peak resident memory at exit (not compared)\n",
      to);
}

/// "--key value" pairs after the mode; the few flags without a value are listed in kFlags.
class Args {
 public:
  Args(int argc, char** argv, int first) {
    static const std::set<std::string> kFlags = {"--no-stop", "--dc-lagged"};
    for (int i = first; i < argc; ++i) {
      const std::string k = argv[i];
      if (k.rfind("--", 0) != 0) throw std::runtime_error("unexpected argument '" + k + "'");
      if (kFlags.count(k) != 0) {
        values_[k] = "1";
        continue;
      }
      if (i + 1 >= argc) throw std::runtime_error("option " + k + " needs a value");
      values_[k] = argv[++i];
    }
  }
  bool has(const std::string& k) {
    used_.insert(k);
    return values_.count(k) != 0;
  }
  std::string str(const std::string& k, const std::string& def) {
    used_.insert(k);
    const auto it = values_.find(k);
    return it == values_.end() ? def : it->second;
  }
  int integer(const std::string& k, int def) {
    used_.insert(k);
    const auto it = values_.find(k);
    if (it == values_.end()) return def;
    std::size_t pos = 0;
    const int v = std::stoi(it->second, &pos);
    if (pos != it->second.size()) throw std::runtime_error("option " + k + ": not an integer");
    return v;
  }
  /// Throws if an option was given that the mode never asked for.
  void rejectUnused() const {
    for (const auto& kv : values_)
      if (used_.count(kv.first) == 0) throw std::runtime_error("unknown option " + kv.first);
  }

 private:
  std::map<std::string, std::string> values_;
  std::set<std::string> used_;
};

std::vector<std::string> splitComma(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  for (const char c : s) {
    if (c == ',') {
      if (!cur.empty()) out.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

int runMode(const std::string& mode, Args& args) {
  const std::string rssFile = args.str("--rss-file", "");
  int rc = 2;
  if (mode == "check") {
    e19a::CheckOptions opt;
    opt.outDir = args.str("--out", "");
    opt.threads = args.integer("--threads", 0);
    const std::vector<std::string> names = splitComma(args.str("--which", ""));
    args.rejectUnused();
    rc = e19a::runChecks(names, opt);
  } else if (mode == "geometry") {
    const e19a::CaseSpec spec{e19a::parseCaseKind(args.str("--case", "")), args.integer("--cpm", 0)};
    const std::string out = args.str("--out", "");
    args.rejectUnused();
    if (!out.empty()) e19a::makeOutDir(out);
    const e19a::Geometry g = e19a::buildCase(spec);
    const std::string json = e19a::geometryJson(g);
    std::fputs(json.c_str(), stdout);
    if (!out.empty()) e19a::writeFile(out + "/geometry.json", json);
    rc = 0;
  } else {
    std::fprintf(stderr, "e19_alpha: unknown mode '%s'\n\n", mode.c_str());
    printUsage(stderr);
    return 2;
  }
  if (!rssFile.empty() && !e19a::writeRss(rssFile))
    std::fputs("e19_alpha: could not read the peak resident memory\n", stderr);
  return rc;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    printUsage(stderr);
    return 2;
  }
  const std::string mode = argv[1];
  if (mode == "--version") {
    std::printf("%s\n", E19A_GIT_SHA);
    return 0;
  }
  if (mode == "--help" || mode == "-h") {
    printUsage(stdout);
    return 0;
  }
  try {
    Args args(argc, argv, 2);
    return runMode(mode, args);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "e19_alpha: %s\n", e.what());
    return 2;
  }
}
