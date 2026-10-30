// ============================================================================================
// coolant_table_cli.hpp — E15/M0 (D-E15-16): `--check-coolant-table <fluid.json> <out.json>`.
//
// The property-source gate: builds the LiquidPropTable for a CoolantFluidSpec at a given
// pressure and span and dumps it canonically (the artefact the status table pins). Input:
//   { "fluid": { kind, name, massFraction?, T0?, ... }, "pressure": Pa, "tLo": K, "tHi": K }
// Output (sorted keys, the canonical-JSON rule): the spec, pressure, span, `ok`, warnings, and
// when built: fluid, Tsat (null when +inf), freezeT (present-IFF), domeless, n, the six knot
// columns and `knotHashFnv1a64` (FNV-1a 64 over the canonical knot bytes — a run is reproducible
// from the dump alone, D-E15-2). Prints one verdict line:
//   coolant-table: ok=<0|1> fluid=<name> n=<knots> Tsat=<K> freezeT=<K|none> warnings=<n>
// Exit 0 IFF ok. Early-returns before any GLFW/Vulkan init. Kinds (a)/(b) need CoolProp (exit 2
// on a COOLPROP-off build); (c)/(d) run through cryo_coolant in every build.
// ============================================================================================
#pragma once

#include "cli_options.hpp"

namespace cryostudio {

int runCoolantTableCommand(const Options& opts);

}  // namespace cryostudio
