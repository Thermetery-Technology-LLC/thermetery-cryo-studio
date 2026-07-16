// ============================================================================================
// bath_sat_table.hpp — E7ε embedded saturation tables for nucleatePool bath fluids that cannot
// ride live CoolProp. 1:1 twin of src/engine/plate/bath/bathSatTable.ts (same node arrays, same
// SatTable assembly). See the web module for the Novec 649 provenance (CoolProp 6.6.0 HEOS EOS;
// transport & surface tension absent in this build → those columns 0 → Zuber CHF omitted).
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/types.hpp"  // SatTable

namespace cryo::plate {

/// The embedded SatTable for a table-source nucleatePool fluid (D-E7-23 rev), or nullopt when
/// `fluid` rides live CoolProp instead. The dispatch (simulate.cpp) supplies this to runBath
/// exactly as it supplies ipaLiquidProps() for naturalConvection — a table fluid never touches
/// CoolProp. Byte-identical arrays to the web bathSatTable.ts.
std::optional<cryo::SatTable> bathSatTableFor(const std::string& fluid);

}  // namespace cryo::plate
