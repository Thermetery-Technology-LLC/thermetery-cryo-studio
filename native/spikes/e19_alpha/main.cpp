// ============================================================================================
// main.cpp - the e19_alpha command line (E19.a1 spike; never merged, see README.md).
//
// Modes are added build step by build step (alpha plan, section 7). Every mode that writes a
// compared output keeps paths, widths, times and SHAs out of it (plan section 0).
// ============================================================================================
#include <charconv>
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
#include "convection.hpp"
#include "fieldio.hpp"
#include "geometry.hpp"
#include "mac.hpp"
#include "poisson.hpp"
#include "projection.hpp"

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
      "                               v4, v4-lite, v5, v12, mom, v6, v7, proj, v9)\n"
      "  e19_alpha geometry --case par|serp|bore --cpm 2|3|4 [--out DIR]\n"
      "                               build the case and print its counts as JSON\n"
      "  e19_alpha flow --case par|serp|bore --cpm 2|3|4 --mdot-total-kg-s X\n"
      "                 --scheme vanleer|upwind --dtau-rule cfl|visc --dtau-c C [--max-steps 3000]\n"
      "                 [--save-field] [--threads N] --out DIR\n"
      "                 [--poisson-tol 1e-10] [--bicg-tol 1e-10] [--bicg-max 5000] [--stall-window 50]\n"
      "                 [--stall-factor 0.5] [--cold-probe-every 100]\n"
      "                               a pseudo-time projection run (plan 2.6, 2.10); writes result.json,\n"
      "                               history.tsv, admission.json, run-info.json and, with --save-field,\n"
      "                               field.bin into DIR (which must not exist)\n"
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
    static const std::set<std::string> kFlags = {"--no-stop", "--dc-lagged", "--save-field"};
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
  double real(const std::string& k, double def) {
    used_.insert(k);
    const auto it = values_.find(k);
    if (it == values_.end()) return def;
    double v = 0.0;
    const char* b = it->second.data();
    const char* e = b + it->second.size();
    const std::from_chars_result r = std::from_chars(b, e, v);
    if (r.ec != std::errc() || r.ptr != e) throw std::runtime_error("option " + k + ": not a number");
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

std::string envJson(const char* name) {
  std::string v;
  return e19a::envValue(name, v) ? e19a::jsonString(v) : std::string("null");
}

/// run-info.json (not compared): the command line, the build SHA, widths, the environment, host.
std::string runInfoJson(const std::string& cmdLine, int threadsRequested, unsigned poolWidth) {
  e19a::JsonWriter j;
  j.kv("schema", "e19-alpha-run-info-1");
  j.kv("commandLine", cmdLine);
  j.kv("gitSha", E19A_GIT_SHA);
  j.kv("threadsRequested", threadsRequested);
  j.kv("flowPoolWidth", static_cast<int64_t>(poolWidth));
  j.kvRaw("CRYO_HOST_THREADS", envJson("CRYO_HOST_THREADS"));
  j.kvRaw("CRYO_SOLVER_THREADS", envJson("CRYO_SOLVER_THREADS"));
  j.kv("host", e19a::hostName());
  return j.finish();
}

int runFlow(Args& args, const std::string& cmdLine) {
  const e19a::CaseSpec spec{e19a::parseCaseKind(args.str("--case", "")), args.integer("--cpm", 0)};
  const double mdot = args.real("--mdot-total-kg-s", -1.0);
  e19a::FlowControls fc;
  fc.scheme = e19a::parseScheme(args.str("--scheme", ""));
  const std::string rule = args.str("--dtau-rule", "");
  if (rule != "cfl" && rule != "visc") throw std::runtime_error("--dtau-rule must be cfl or visc");
  fc.viscRule = rule == "visc";
  fc.dtauC = args.real("--dtau-c", -1.0);
  fc.maxSteps = args.integer("--max-steps", 3000);
  fc.poissonTol = args.real("--poisson-tol", 1e-10);
  fc.bicgTol = args.real("--bicg-tol", 1e-10);
  fc.bicgMax = args.integer("--bicg-max", 5000);
  fc.stallWindow = args.integer("--stall-window", 50);
  fc.stallFactor = args.real("--stall-factor", 0.5);
  fc.coldProbeEvery = args.integer("--cold-probe-every", 100);
  const bool saveField = args.has("--save-field");
  const int threads = args.integer("--threads", 0);
  const std::string out = args.str("--out", "");
  args.rejectUnused();
  if (!(mdot > 0.0)) throw std::runtime_error("--mdot-total-kg-s must be positive");
  if (!(fc.dtauC > 0.0)) throw std::runtime_error("--dtau-c must be positive");
  if (fc.stallWindow < 1 || fc.maxSteps < 0) throw std::runtime_error("--stall-window and --max-steps out of range");
  if (out.empty()) throw std::runtime_error("flow needs --out DIR");
  e19a::makeOutDir(out);
  const e19a::Geometry g = e19a::buildCase(spec);
  const e19a::Mac mac = e19a::buildMac(g);
  const e19a::Props props;
  e19a::Pool pool(e19a::resolveWidth(threads, g.fluidCells()));
  e19a::writeFile(out + "/run-info.json", runInfoJson(cmdLine, threads, pool.width()));
  e19a::writeFile(out + "/admission.json", e19a::admissionJson(g, props, mdot));
  e19a::PoissonWrapper pw(g, threads);
  e19a::TsvWriter hist;
  hist.open(out + "/history.tsv", e19a::historyHeader());
  const e19a::FlowRun r = e19a::runProjection(pool, g, mac, props, mdot, fc, pw, &hist);
  hist.close();
  const e19a::FlowOutputs o = e19a::flowOutputs(pool, g, mac, r.flow);
  e19a::writeFile(out + "/result.json", e19a::flowResultJson(g, mac, props, fc, r, o));
  if (saveField) e19a::saveField(out + "/field.bin", g, mac, mdot, r.flow, e19a::fieldStatusCode(r.status), r.steps);
  std::printf("flow %s cpm %d mdot %s: status %s, steps %d, firstStallStep %d, rMom0 %s, rMomFinal %s, rContFinal %s\n",
              e19a::caseName(g.kind), g.cpm, e19a::fmt(mdot).c_str(), r.status.c_str(), r.steps, r.firstStallStep,
              e19a::fmt(r.rMom0).c_str(), e19a::fmt(r.rMomFinal).c_str(), e19a::fmt(r.rContFinal).c_str());
  return r.status == "nonfinite" ? 1 : 0;
}

int runMode(const std::string& mode, Args& args, const std::string& cmdLine) {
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
  } else if (mode == "flow") {
    rc = runFlow(args, cmdLine);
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
    std::string cmdLine;
    for (int i = 0; i < argc; ++i) {
      if (i > 0) cmdLine += " ";
      cmdLine += argv[i];
    }
    return runMode(mode, args, cmdLine);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "e19_alpha: %s\n", e.what());
    return 2;
  }
}
