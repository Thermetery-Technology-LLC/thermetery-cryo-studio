// ============================================================================================
// design_file.hpp — Cryo Studio design JSON open/sanitize/save (N1.1; schema v5 since E4/P1).
//
// DOCUMENT-PRESERVING. The parsed nlohmann::ordered_json is the backing store; save()
// re-serializes the (possibly patched) document so unmodelled content — extra node fields,
// unknown top-level keys — round-trips byte-losslessly. Modelled sections patch in place
// compare-then-write (graph/ambient/plate via the app layer; workshop since N8 through a
// typed reify + sanitize-compare guard, so designs whose workshop state never changed stay
// byte-identical). The native side exposes TYPED VIEWS over the document (version/app, the
// plate section incl. PlateChannelsUI-shaped fields, and per-edge LineSpec extraction); the
// full builder-graph/workshop reification is app-layer work (cryo_app graph_io).
//
// Semantics ported from src/store/designFile.ts parseDesignFile/serializeDesignFile:
//   - versions 1..5 accepted; writer stamps version 5 (E4/P1).
//   - app must be "cryo-studio" or "cryobench"; nodes/edges must be arrays.
//   - unknown node `kind` REJECTS the whole file (error names the offending node).
//   - dangling edges (source/target not among node ids) drop SILENTLY.
//   - each edge's data.line is sanitized (cleanLineSpec + cleanLineSegments): a malformed
//     line drops the whole line field; malformed/aggregate-mismatched segments drop the
//     `segments` array but keep the lumped scalars (>0.1% aggregate mismatch = drop).
//   - plate.channels sanitized to PlateChannelsUI defaults field-by-field.
//   - plate.load port regions sanitized (sanitizePortRegion) via channels.inlet/outlet.
//   - mediumFlowCapacity serializes as the STRING "Infinity" when +inf, revives from it —
//     key-scoped to exactly that member name (designFile.ts contract).
//
// The Infinity string transform is applied on PARSE (revive "Infinity"->+inf) and on SAVE
// (encode +inf->"Infinity"), so the in-memory document holds a real +inf double under that
// key and every other numeric key is untouched.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate_loop.hpp"  // E15/M0: CoolantFluidSpec (channels.fluid)
#include "cryo/types.hpp"

namespace cryo {

/// Result of opening a design file. When ok is false, `error` explains why and the document is
/// not usable.
struct DesignOpenResult {
  bool ok{false};
  std::string error;
};

/// Document-preserving design-file model.
class DesignFile {
 public:
  DesignFile() = default;

  /// Parse + sanitize `jsonText`. Returns {ok:false, error} on malformed input, wrong app tag,
  /// non-array nodes/edges, unsupported version, or an unknown node kind (error names it).
  /// On success the sanitized ordered_json document is held; typed views become available.
  DesignOpenResult open(const std::string& jsonText);

  /// Re-serialize the (patched) document as v5 design JSON (2-space indent, "Infinity"
  /// encoding for mediumFlowCapacity). Byte-idempotent: open(save())→save() reproduces the
  /// same text; untouched sections are byte-preserved.
  std::string save() const;

  // ---- typed views (read-only projections over the backing document) ----

  /// The `version` field as stored (writer will emit 5 regardless on save()).
  int version() const { return version_; }
  /// The `app` tag ("cryo-studio" or "cryobench").
  const std::string& app() const { return app_; }

  /// The plate section keys the native app models (material/hCoolant/TcoolantMode/
  /// TcoolantManual/wettedMode/floodLevel/floodVaporH/voxelSize/load/meshName), if a plate
  /// object was present. meshImport (v5) is app-layer state — the app patches/reads it via
  /// the document. Optional native plate.geometry is read at the app/standalone lowering seams;
  /// the core document preserves its geometry and unknown extensions without reifying meshes.
  struct PlateView {
    bool present{false};
    std::optional<PlateMaterial> material;
    std::optional<double> hCoolant;
    std::optional<std::string> tcoolantMode;
    std::optional<double> tcoolantManual;
    std::optional<WettedMode> wettedMode;
    std::optional<double> floodLevel;  ///< v5 (E4): floodedPool level fraction, 0..1.
    /// v5 amendment (E4/P2): vapor-space h above the level, W/(m²·K). Canonical-absent at
    /// 0 — absent/non-finite/negative parses to nullopt and ADOPTS AS 0.0 (unlike
    /// floodLevel's keep-session rule: absence here IS a v5 value, not a pre-schema file).
    std::optional<double> floodVaporH;
    std::optional<double> voxelSize;
    std::optional<DiscretizationSpec> discretization;
    std::optional<LoadMap> load;
    /// E8/α (D-E8-8): meshed-IHS slab — a MODELED plate-section field (absent ⇒ no slab).
    std::optional<IhsBlockSpec> ihsBlock;
    /// E13/P0 (D-E13-9): source bodies + interfaces — MODELED plate-section arrays (empty ⇒ none).
    std::vector<SourceBodySpec> sourceBodies;
    std::vector<InterfaceSpec> interfaces;
    /// D-V4-2: grid-cell cap override — a MODELED optional (absent ⇒ engine default 2.5M).
    std::optional<int64_t> maxTotalCells;
    /// D-V4-7: solid-cell cap override — a MODELED optional (absent ⇒ engine default 600k).
    std::optional<int64_t> maxSolidCells;
    std::optional<std::string> meshName;
  };
  const PlateView& plate() const { return plate_; }

  /// The sanitized PlateChannelsUI-shaped fields (design v3+), always populated to defaults
  /// when the file omitted or malformed them.
  struct ChannelsUIView {
    bool enabled{false};
    std::string source{"fromCycle"};                 // "fromCycle" | "manual"
    std::optional<std::string> refrigerantManual;    // null when unset
    double mdotManual{0.005};
    double inletPressureManual{2e5};
    double inletQualityManual{0.2};
    std::optional<PortRegion> inlet;                 // nullopt when unset
    std::optional<PortRegion> outlet;
    BoilingCorrelation correlation{BoilingCorrelation::GungorWinterton};
    // E7β single-phase waterblock keys (mirror sanitizeChannelsUI; absent phase ⇒ TwoPhase).
    ChannelPhase phase{ChannelPhase::TwoPhase};
    double inletTemperature{300.0};                  // K (single-phase subcooled inlet)
    // E7ε bath vapor-loop discriminant (mirror sanitizeChannelsUI; absent ⇒ Open).
    BathLoop bathLoop{BathLoop::Open};
    // E7δ bath UI keys (mirror sanitizeChannelsUI; defaults per defaultPlateChannelsUI).
    BathFamily bathFamily{BathFamily::NucleatePool};
    std::string bathFluid{"Nitrogen"};
    double bathPressure{101325};
    double bathTemp{194.7};
    std::string bathPouredBasis{"volume"};           // "volume" | "mass"
    double bathPouredValue{1e-5};
    std::optional<PortRegion> bathSeal;              // nullopt when unset
    // E15/M0 (D-E15-4): the single-phase coolant fluid; absent ⇒ the shipped Water path. Parsed
    // all-or-nothing (coolant_fluid_json.hpp); malformed ⇒ absent, the block otherwise loads.
    std::optional<CoolantFluidSpec> fluid;
  };
  const ChannelsUIView& channelsUI() const { return channelsUI_; }

  /// One extracted per-edge routed-line spec (v2+). Only edges that survived sanitization and
  /// carry a valid LineSpec appear here.
  struct EdgeLine {
    std::string edgeId;
    LineSpec line;
  };
  const std::vector<EdgeLine>& edgeLines() const { return edgeLines_; }

  /// Access the backing document (for tests / advanced patching). Patches here are preserved
  /// through save() except where they collide with the sanitizers on the next open().
  const nlohmann::ordered_json& document() const { return doc_; }
  nlohmann::ordered_json& mutableDocument() { return doc_; }

 private:
  nlohmann::ordered_json doc_;
  int version_{0};
  std::string app_;
  PlateView plate_;
  ChannelsUIView channelsUI_;
  std::vector<EdgeLine> edgeLines_;
};

// ---- sanitizer primitives (exposed for unit testing; mirror designFile.ts) -----------------
// Templated on the nlohmann json type so they accept both the document's ordered_json subtrees
// (from open()) and plain nlohmann::json (from unit tests) without a copy.

/// Rebuild a LineSpec from untrusted data: finite length>0, innerDiameter>0, bendCount>=0,
/// optional totalBendAngle/heatGain>=0. Returns nullopt (drop the whole line) on any
/// violation. Segments are validated via cleanLineSegments and dropped (scalars kept) when
/// malformed or aggregate-mismatched.
template <typename Json>
std::optional<LineSpec> cleanLineSpec(const Json& raw);

/// Validate LineSpec.segments (M11). Returns nullopt = "drop segments, keep lumped scalars"
/// when any segment is malformed OR aggregates disagree with the denormalized scalars beyond
/// 0.1% (length rel), exact (bendCount), or the angle tolerance.
template <typename Json>
std::optional<std::vector<LineSegment>> cleanLineSegments(const Json& raw, const LineSpec& line);

/// Sanitize a persisted PortRegion; malformed => nullopt (unset).
template <typename Json>
std::optional<PortRegion> sanitizePortRegion(const Json& v);

// Explicit-instantiation declarations for the two json flavors the codebase uses, so the
// definitions can live in design_file.cpp (linked from cryo_core) rather than the header.
extern template std::optional<LineSpec> cleanLineSpec<nlohmann::json>(const nlohmann::json&);
extern template std::optional<LineSpec> cleanLineSpec<nlohmann::ordered_json>(
    const nlohmann::ordered_json&);
extern template std::optional<std::vector<LineSegment>> cleanLineSegments<nlohmann::json>(
    const nlohmann::json&, const LineSpec&);
extern template std::optional<std::vector<LineSegment>> cleanLineSegments<nlohmann::ordered_json>(
    const nlohmann::ordered_json&, const LineSpec&);
extern template std::optional<PortRegion> sanitizePortRegion<nlohmann::json>(const nlohmann::json&);
extern template std::optional<PortRegion> sanitizePortRegion<nlohmann::ordered_json>(
    const nlohmann::ordered_json&);

}  // namespace cryo
