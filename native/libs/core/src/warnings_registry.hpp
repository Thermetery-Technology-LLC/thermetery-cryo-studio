// ============================================================================================
// warnings_registry.hpp — the (code -> permitted severities) table, byte-matching every
// SimWarning emission site in the TS engine (N1.1, D-N7).
//
// WHY A SET OF SEVERITIES PER CODE (not a single severity):
//   Five TS codes emit at TWO different severities depending on a runtime condition:
//     HIGH_DISCHARGE_TEMP  warning (>110 C)  / critical (>135 C)   cycle/warnings.ts
//     HIGH_PRESSURE_RATIO  warning (>10)     / critical (>16)      cycle/warnings.ts
//     FLOW_MALDISTRIBUTION info (>1.5)       / warning (>2.0)      plate/channels/warnings.ts
//     DRYOUT_RISK          warning (exit)    / critical (interior) plate/channels/warnings.ts
//     CHANNEL_PROPS_RANGE  warning (>10% dropped) / critical       plate/channels/satTable.ts
//   The registry is DUPLICATE-FREE ON CODE (exactly one entry per code) while faithfully
//   listing every severity that code can legitimately carry — the only representation that is
//   both duplicate-free and byte-faithful to the emission sites. isRegistered(code, severity)
//   is the parity-side membership test.
//
// Codes that never reach a golden fixture's warning set (internal hard-failure codes routed
// through report.ts errorResult() and couple.ts fatal(): CHANNEL_SPEC_INVALID,
// CHANNEL_MODE_UNSUPPORTED, CHANNEL_NONE_FED, CHANNEL_CONDUCTION_FAILED, NO_CONVERGENCE,
// LOOSE_CONVERGENCE, etc.) are still enumerated so the registry documents the full contract.
// ============================================================================================
#pragma once

#include <string>
#include <vector>

#include "cryo/types.hpp"

namespace cryo {

struct WarningRegistryEntry {
  const char* code;
  /// Every severity this code is emitted at across the TS engine (1 or 2 entries).
  std::vector<WarningSeverity> severities;
  /// Source module (for diagnostics only; not gated).
  const char* module;
};

/// The full, duplicate-free-on-code registry.
const std::vector<WarningRegistryEntry>& warningsRegistry();

/// True iff `code` is registered AND `severity` is one of its permitted severities.
bool isRegisteredWarning(const std::string& code, WarningSeverity severity);

/// True iff `code` appears in the registry (any severity).
bool isRegisteredCode(const std::string& code);

}  // namespace cryo
