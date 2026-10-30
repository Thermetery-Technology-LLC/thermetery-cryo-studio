// ============================================================================================
// coolant_table_cli.cpp — see coolant_table_cli.hpp.
// ============================================================================================
#include "coolant_table_cli.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

#include "coolant_fluid_json.hpp"  // parseCoolantFluidSpec / coolantFluidSpecToOjson (libs/core/src)
#include "cryo/coolant_table.hpp"
#ifdef CRYO_HAVE_COOLPROP
#include "cryo/props.hpp"  // makeCoolPropBackend
#endif

namespace cryostudio {

namespace {

using json = nlohmann::json;

// E15/M1: the FNV-1a 64 knot fingerprint is cryo::liquidTableKnotHash (cryo/coolant_table.hpp),
// shared with the secondary loop result's `tableHash` — one definition, one value.
std::uint64_t knotHash(const cryo::LiquidPropTable& t) { return cryo::liquidTableKnotHash(t); }

json finiteOrNull(double v) { return std::isfinite(v) ? json(v) : json(nullptr); }

}  // namespace

int runCoolantTableCommand(const Options& opts) {
  std::ifstream in(opts.checkCoolantTableIn, std::ios::binary);
  if (!in) {
    std::fprintf(stderr, "coolant-table: cannot open %s\n", opts.checkCoolantTableIn.c_str());
    return 1;
  }
  json doc;
  try {
    in >> doc;
  } catch (const std::exception& err) {
    std::fprintf(stderr, "coolant-table: %s is not JSON: %s\n", opts.checkCoolantTableIn.c_str(),
                 err.what());
    return 1;
  }
  if (!doc.is_object() || !doc.contains("fluid")) {
    std::fprintf(stderr, "coolant-table: input needs a `fluid` object\n");
    return 1;
  }
  const std::optional<cryo::CoolantFluidSpec> spec = cryo::parseCoolantFluidSpec(doc["fluid"]);
  if (!spec.has_value()) {
    std::fprintf(stderr, "coolant-table: `fluid` is malformed (kind/name/custom values)\n");
    return 1;
  }
  auto numOr = [&doc](const char* key, double fallback) {
    return doc.contains(key) && doc[key].is_number() ? doc[key].get<double>() : fallback;
  };
  const double pressure = numOr("pressure", 2e5);
  const double tLo = numOr("tLo", 293.15);
  const double tHi = numOr("tHi", tLo + 10.0);

  cryo::CoolantTableBuild build;
  const bool needsCoolProp = spec->kind == cryo::CoolantFluidKind::CoolProp ||
                             spec->kind == cryo::CoolantFluidKind::Incomp;
  if (needsCoolProp) {
#ifdef CRYO_HAVE_COOLPROP
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    build = cryo::buildCoolantTable(*props, *spec, pressure, tLo, tHi);
#else
    std::fprintf(stderr,
                 "coolant-table: kind '%s' needs CoolProp — this shell was built without it "
                 "(CRYO_BUILD_COOLPROP=OFF)\n",
                 cryo::toString(spec->kind));
    return 2;
#endif
  } else if (spec->kind == cryo::CoolantFluidKind::Library) {
    build = cryo::buildLibraryCoolantTable(*spec, pressure, tLo, tHi);
  } else {
    build = cryo::buildCustomCoolantTable(*spec, pressure, tLo, tHi);
  }

  json out;
  out["fluidSpec"] = json::parse(cryo::coolantFluidSpecToOjson(*spec).dump());
  out["pressure"] = pressure;
  out["tLo"] = tLo;
  out["tHi"] = tHi;
  out["ok"] = build.table.has_value();
  out["domeless"] = build.domeless;
  json warnings = json::array();
  for (const cryo::SimWarning& w : build.warnings) {
    warnings.push_back({{"code", w.code},
                        {"severity", static_cast<int>(w.severity)},
                        {"message", w.message}});
  }
  out["warnings"] = warnings;
  if (build.table.has_value()) {
    const cryo::LiquidPropTable& t = *build.table;
    json table;
    table["fluid"] = t.fluid;
    table["pressure"] = t.pressure;
    table["Tsat"] = finiteOrNull(t.Tsat);
    if (t.freezeT.has_value()) table["freezeT"] = *t.freezeT;
    table["n"] = t.T.size();
    table["T"] = t.T;
    table["h"] = t.h;
    table["rho"] = t.rho;
    table["mu"] = t.mu;
    table["k"] = t.k;
    table["cp"] = t.cp;
    char hex[32];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(knotHash(t)));
    table["knotHashFnv1a64"] = hex;
    out["table"] = table;
  }
  std::ofstream o(opts.checkCoolantTableOut, std::ios::binary);
  if (!o) {
    std::fprintf(stderr, "coolant-table: cannot write %s\n", opts.checkCoolantTableOut.c_str());
    return 1;
  }
  o << out.dump(2) << "\n";

  if (build.table.has_value()) {
    const cryo::LiquidPropTable& t = *build.table;
    std::printf("coolant-table: ok=1 fluid=%s n=%zu Tsat=%.17g freezeT=%s warnings=%zu\n",
                t.fluid.c_str(), t.T.size(), t.Tsat,
                t.freezeT ? std::to_string(*t.freezeT).c_str() : "none", build.warnings.size());
    return 0;
  }
  std::printf("coolant-table: ok=0 fluid=%s n=0 Tsat=nan freezeT=none warnings=%zu\n",
              cryo::coolantFluidName(*spec).c_str(), build.warnings.size());
  for (const cryo::SimWarning& w : build.warnings)
    std::printf("coolant-table: %s: %s\n", w.code.c_str(), w.message.c_str());
  return 1;
}

}  // namespace cryostudio
