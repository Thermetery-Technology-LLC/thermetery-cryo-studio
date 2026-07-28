// ============================================================================================
// cryo/app/graph_types.hpp — C++ mirror of the builder-graph contract (src/store/graphTypes.ts).
//
// [F]-ONLY CONTRACT FILE (E3/N5.0). Field-for-field, name-for-name mirror; port modules must
// not edit it. All params SI (see cryo/types.hpp header block for the binding mirror
// conventions — TS number → double, `?` → std::optional, string unions → enum class with
// to/from-string, JSON field names = member names verbatim).
//
// Node params intentionally mirror the src/engine/types.ts component params so the graph→spec
// compiler (cryo/app/compile.hpp, port of src/domain/graph/compile.ts) is a projection.
//
// Web-side shape notes binding for graph_io (the DesignFile document reifier):
//   - The web PartNode is a React Flow Node: { id, type: kind, position: {x, y}, data: {...} }
//     plus transient React Flow props (selected/measured/...). The native PartNode reifies
//     ONLY id/position/data; everything else on the node object is preserved untouched in the
//     backing document (document-preserving patch-in-place, never rebuild node objects).
//   - The web PartEdge carries the routed-line spec at edge.data.line (PartEdgeData). The
//     native PartEdge flattens it to `line`; graph_io owns the data.line <-> line mapping.
//   - sourceHandle/targetHandle may be absent in files; consumers apply the web defaults
//     ('out' / 'in') at USE time (compile.ts does `?? 'out'`), never at parse time.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "cryo/types.hpp"  // LineSpec, SystemSpec

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// PartKind
// --------------------------------------------------------------------------------------------

enum class PartKind : uint8_t {
  Compressor,
  Condenser,
  Evaporator,
  Coldplate,
  Txv,
  Captube,
  Cascadehx,
};

/// Iteration order = the web's Object.keys(PART_LABELS) order (designFile.ts PART_KINDS) — the
/// palette and the design-file kind sanitizer both follow it.
inline constexpr std::array<PartKind, 7> PART_KINDS = {
    PartKind::Compressor, PartKind::Condenser, PartKind::Evaporator, PartKind::Coldplate,
    PartKind::Txv,        PartKind::Captube,   PartKind::Cascadehx,
};

inline constexpr const char* toString(PartKind k) {
  switch (k) {
    case PartKind::Compressor: return "compressor";
    case PartKind::Condenser: return "condenser";
    case PartKind::Evaporator: return "evaporator";
    case PartKind::Coldplate: return "coldplate";
    case PartKind::Txv: return "txv";
    case PartKind::Captube: return "captube";
    case PartKind::Cascadehx: return "cascadehx";
  }
  return "compressor";
}

/// Mirror of designFile.ts isPartKind: nullopt for anything not a known kind string.
std::optional<PartKind> partKindFromString(const std::string& s);

// --------------------------------------------------------------------------------------------
// Per-kind node data (mirrors graphTypes.ts *Data interfaces; SI throughout)
// --------------------------------------------------------------------------------------------

struct CompressorData {
  /// CoolProp fluid name — the loop's refrigerant lives on its compressor.
  std::string refrigerant;
  double displacement{0};      ///< m³/rev
  double speed{0};             ///< rev/s
  double etaVolumetric{0};
  double etaVolSlope{0};
  double etaIsentropic{0};
  double heatLossFraction{0};
  /// Commanded system charge, GRAMS (UI unit; compile converts to kg) — E4/P3 M2. Present
  /// iff > 0; absent = no commanded charge (M1 manual flooded level). Canonical-absent:
  /// graph_io adopts iff finite > 0, emits iff has_value, and ERASES the doc key when a
  /// native edit clears it — every pre-P3 fixture stays byte-identical (web sanitizeNode
  /// mirror; the key is deliberately NOT in defaultPartData on either side).
  std::optional<double> refrigerantCharge;
};

enum class CondenserMedium : uint8_t { Air, Water };

inline constexpr const char* toString(CondenserMedium m) {
  switch (m) {
    case CondenserMedium::Air: return "air";
    case CondenserMedium::Water: return "water";
  }
  return "air";
}

std::optional<CondenserMedium> condenserMediumFromString(const std::string& s);

struct CondenserData {
  double UA{0};                ///< W/K
  double mediumInletT{0};      ///< K
  /// W/K; +Infinity = fixed-T reservoir (serialized as the STRING "Infinity" in JSON —
  /// key-scoped revive/encode owned by DesignFile).
  double mediumFlowCapacity{0};
  double subcooling{0};        ///< K
  /// Fan/pump knob (UI convenience — the engine only ever sees the derived
  /// mediumFlowCapacity): airflow 0 = "capacity entered directly"; the Inspector sets it back
  /// to 0 whenever mediumFlowCapacity is edited by hand, so the two never disagree.
  CondenserMedium medium{CondenserMedium::Air};
  double airflow{0};           ///< m³/h; 0 = unset
};

struct EvaporatorData {
  double UA{0};                ///< W/K
  double mediumInletT{0};      ///< K
  double mediumFlowCapacity{0};///< W/K
};

struct ColdPlateData {
  /// Imposed heat load, W. Kept in sync with the plate-lab load map total when linked.
  double Q{0};
  /// When true, Q mirrors the plate lab's load map total.
  bool linkedToPlateLab{false};
  /// Evaporator-internal pressure drop, Pa (E1: plate-computed channel ΔP written by
  /// PlateLab's "Apply to loop"). 0 = none. Compiled into LoopSpec.evapDP.
  double evapDP{0};
  /// Flooded evaporator cycle exit (E4/P4): suction pinned to saturated vapor (x = 1), TXV
  /// superheat bypassed. Canonical-absent (the charge-key pattern): graph_io adopts iff the
  /// doc value is boolean true, emits iff true, and ERASES the doc key when false — every
  /// pre-P4 fixture stays byte-identical (web sanitizeNode mirror).
  bool flooded{false};
};

struct TxvData {
  double superheat{0};         ///< K
};

struct CapTubeData {
  double diameter{0};          ///< m
  double length{0};            ///< m
  /// Suction-line heat-exchange length, m (NATIVE-ONLY — no web twin). Canonical-absent:
  /// adopted iff finite > 0, erased from the document when cleared. Declared LAST so brace-
  /// init literals stay arity-stable.
  std::optional<double> lengthHX;
};

struct CascadeHxData {
  double UA{0};                ///< W/K
};

/// Tagged union of the seven node payloads; the JSON `kind` field selects the alternative
/// (variant index order == PART_KINDS order == the enum order above).
using PartData = std::variant<CompressorData, CondenserData, EvaporatorData, ColdPlateData,
                              TxvData, CapTubeData, CascadeHxData>;

/// The `kind` tag of a PartData value (variant index → PartKind; total, never throws).
PartKind kindOf(const PartData& data);

/// Mirror of graphTypes.ts defaultPartData(kind) — values verbatim.
PartData defaultPartData(PartKind kind);

// --------------------------------------------------------------------------------------------
// Nodes / edges (reified views over the DesignFile document — see header block)
// --------------------------------------------------------------------------------------------

struct Vec2 {
  double x{0};
  double y{0};
};

struct PartNode {
  std::string id;
  Vec2 position;
  PartData data;
};

struct PartEdge {
  std::string id;
  std::string source;
  std::string target;
  std::optional<std::string> sourceHandle;  ///< consumers default to "out" at use time
  std::optional<std::string> targetHandle;  ///< consumers default to "in" at use time
  /// v2 routed-tube line spec (web: edge.data.line), written back by the workshop router or a
  /// manual editor. Absent ⇒ engine v1 path for that segment.
  std::optional<LineSpec> line;
};

// --------------------------------------------------------------------------------------------
// Ports / labels (compiler + canvas contract)
// --------------------------------------------------------------------------------------------

/// Port (handle) ids used on nodes and edges — the compiler depends on these:
///  - every part: 'in' (refrigerant in), 'out' (refrigerant out)
///  - cascadehx instead has: 'hot-in', 'hot-out' (low-stage condensing side),
///    'cold-in', 'cold-out' (high-stage evaporating side)
/// Edges connect out→in following refrigerant flow direction.
struct PartPorts {
  std::vector<std::string> inputs;
  std::vector<std::string> outputs;
};

/// Mirror of graphTypes.ts PART_PORTS (returns a ref to a function-local static table).
const PartPorts& partPorts(PartKind kind);

/// Mirror of graphTypes.ts PART_LABELS.
inline constexpr const char* partLabel(PartKind k) {
  switch (k) {
    case PartKind::Compressor: return "Compressor";
    case PartKind::Condenser: return "Condenser";
    case PartKind::Evaporator: return "Evaporator";
    case PartKind::Coldplate: return "Cold plate";
    case PartKind::Txv: return "TXV";
    case PartKind::Captube: return "Cap tube";
    case PartKind::Cascadehx: return "Cascade HX";
  }
  return "Compressor";
}

// --------------------------------------------------------------------------------------------
// Compiler output (mirror of graphTypes.ts CompileOutput)
// --------------------------------------------------------------------------------------------

struct CompileOutput {
  /// nullopt ⇔ web `spec: null` (errors present). ambient is attached by the caller at run
  /// time (appStore.runCycle), never by the compiler.
  std::optional<SystemSpec> spec;
  /// Error strings VERBATIM from compile.ts — they are the test contract.
  std::vector<std::string> errors;
};

}  // namespace cryo::app
