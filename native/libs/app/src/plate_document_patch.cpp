// ============================================================================================
// plate_document_patch.cpp — document-preserving ownership patcher for `plate`.
// ============================================================================================
#include "plate_document_patch.hpp"

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/plate/cold_plate_generator.hpp"  // E18 2A.2: parseColdPlateSpec (plate.generator)

namespace cryo::app {

namespace {

using ojson = nlohmann::ordered_json;

// Patch a member only when its JSON value changes. ordered_json preserves the insertion order
// of an existing member on assignment, and leaving equal values alone keeps an untouched loaded
// document stable through the document-preserving writer.
void patchOwnedMember(ojson& object, const char* key, const ojson& desired) {
  const auto it = object.find(key);
  if (it == object.end() || *it != desired) object[key] = desired;
}

// Insert `key: value` immediately after `anchor` (front when hasAnchor is false), preserving
// every other member's relative order. ordered_json has no positional object insert, so rebuild.
void insertMemberAfterAnchor(ojson& object, bool hasAnchor, const std::string& anchor,
                             const char* key, const ojson& value) {
  ojson rebuilt = ojson::object();
  bool placed = false;
  if (!hasAnchor) {
    rebuilt[key] = value;
    placed = true;
  }
  for (auto it = object.begin(); it != object.end(); ++it) {
    rebuilt[it.key()] = it.value();
    if (!placed && it.key() == anchor) {
      rebuilt[key] = value;
      placed = true;
    }
  }
  if (!placed) rebuilt[key] = value;
  object = std::move(rebuilt);
}

using ObjectPatcher = void (*)(ojson&, const ojson&);

// Applies documented members in serializer order while preserving foreign members. An existing
// member is patched in place (it keeps its document position); a newly introduced modeled member
// is inserted at its canonical position — immediately after the nearest preceding modeled member
// present in the document — never appended behind foreign or later modeled keys. One instance
// must span a whole object's serializer sequence so the anchor tracks across members.
class OrderedPatch {
 public:
  explicit OrderedPatch(ojson& target) : target_(target) {}

  // Set one documented member from `desired`, or erase it when the model intentionally omits it.
  void member(const ojson& desired, const char* key) {
    const auto desiredIt = desired.find(key);
    if (desiredIt == desired.end()) {
      target_.erase(key);
      return;
    }
    place(key, *desiredIt);
  }

  void members(const ojson& desired, const char* const* keys, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) member(desired, keys[i]);
  }

  // Apply an object-specific ownership schema when both old and new values are objects. A
  // scalar, null, or malformed old value is replaced with the canonical modeled value; this
  // matches the prior serializer while avoiding a destructive replacement of a valid object
  // with extensions.
  void object(const ojson& desired, const char* key, ObjectPatcher patchObject) {
    const auto desiredIt = desired.find(key);
    if (desiredIt == desired.end()) {
      target_.erase(key);
      return;
    }
    if (!desiredIt->is_object() || !target_.contains(key) || !target_[key].is_object()) {
      place(key, *desiredIt);
      return;
    }
    ojson child = target_[key];
    patchObject(child, *desiredIt);
    place(key, child);
  }

 private:
  void place(const char* key, const ojson& value) {
    const auto it = target_.find(key);
    if (it != target_.end()) {
      if (*it != value) *it = value;  // in-place: the member keeps its document position
    } else {
      insertMemberAfterAnchor(target_, hasAnchor_, anchor_, key, value);
    }
    anchor_ = key;
    hasAnchor_ = true;
  }

  ojson& target_;
  std::string anchor_;
  bool hasAnchor_ = false;
};

void patchOwnedMembers(ojson& target, const ojson& desired, const char* const* keys,
                       std::size_t count) {
  OrderedPatch patch(target);
  patch.members(desired, keys, count);
}

void patchMaterial(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"name", "k", "density", "cp"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchMeshImport(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"loadFace", "center", "hiddenBodies"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

// E18 / spec 2A (2A.2): the `plate.generator` block. A block the model writes from a version-1
// spec owns the keys writeColdPlateSpec emits, in its order, so a foreign key a newer or
// hand-authored block carries survives an edit to that same block. Keeping foreign keys is for an
// edit, not for a replaced block: when the document's block cannot itself be read as version 1
// (a version-99 or malformed block the model has since replaced), it is replaced whole, so none
// of its keys is carried into an unrelated version-1 block. `firstPass` is owned whenever either
// side is a serpentine: the writer omits it for Parallel and the parser ignores it there, so a
// Parallel-to-Parallel save keeps a hand-authored firstPass, while a serpentine replaced by a
// Parallel block loses the old pass (patch.member erases what the model omits). Any other desired
// block (one the model keeps verbatim because it cannot be read as version 1) replaces the
// document's block whole, and only when it differs; it is the document's own text, so an
// unedited save leaves it byte for byte.
void patchGenerator(ojson& target, const ojson& desired) {
  const cryo::plate::ColdPlateSpecParse parsed = cryo::plate::parseColdPlateSpec(desired);
  const cryo::plate::ColdPlateSpecParse current = cryo::plate::parseColdPlateSpec(target);
  if (!parsed.spec.has_value() || !current.spec.has_value()) {
    if (target != desired) target = desired;
    return;
  }
  OrderedPatch patch(target);
  static constexpr const char* kKeys[] = {
      "kind", "version", "pattern", "lengthX", "widthY", "heightZ", "channelCount", "channelWidth",
      "channelDepth", "finThickness", "coverThickness", "endWall", "portDiameter", "inletEnd"};
  patch.members(desired, kKeys, std::size(kKeys));
  if (parsed.spec->pattern == cryo::plate::ColdPlatePattern::Serpentine ||
      current.spec->pattern == cryo::plate::ColdPlatePattern::Serpentine) {
    patch.member(desired, "firstPass");
  }
}

void patchGeometry(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"version", "imported", "sourceName", "positions",
                                         "componentNames", "unresolvedBindings"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchIhsBlock(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"x", "y", "w", "d", "thicknessMm"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchJetTarget(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"x", "y", "w", "d"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

// E12β (D-E12-3): the `plate.jet` block. The drive keys are EXCLUSIVE by construction — the
// serializer emits exactly one, and `member` ERASES the key the model omits, so switching the
// drive removes the stale one instead of leaving both behind (two present is the spec error that
// drops the credit). Foreign members of the block and of its target survive, as everywhere here.
//
// E12γ (R7): `fromCycle` is the third drive key and `circulationRatio` rides it. Both go through
// the same erase-what-the-model-omits rule, which is what makes switching AWAY from the from-cycle
// drive remove BOTH of them — a stale circulationRatio on a velocity-driven block is malformed to
// all three design-file readers, so leaving one behind would corrupt the document on save.
void patchJet(ojson& target, const ojson& desired) {
  OrderedPatch patch(target);
  static constexpr const char* kHeadKeys[] = {"jets", "nozzleDiameter", "pitch", "standoff"};
  patch.members(desired, kHeadKeys, std::size(kHeadKeys));
  patch.object(desired, "target", patchJetTarget);
  static constexpr const char* kTailKeys[] = {"nozzleVelocity", "volumetricFlow", "fromCycle",
                                              "circulationRatio", "chfMultiplier"};
  patch.members(desired, kTailKeys, std::size(kTailKeys));
}

void patchPortRegion(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"shape", "min", "max", "center", "radius"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchTecSpec(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {
      "qMax", "dtMax", "iMax", "vMax", "thRef", "current", "modules"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchBreakpoint(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"tS", "powerW"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

// A breakpoint's time is its identity: return `tS` when the entry at `index` carries one that is
// unique within `breakpoints`, mirroring uniqueSourceLabelAt for load sources.
std::optional<ojson> uniqueBreakpointTsAt(const ojson& breakpoints, std::size_t index) {
  if (index >= breakpoints.size() || !breakpoints[index].is_object() ||
      !breakpoints[index].contains("tS") || !breakpoints[index]["tS"].is_number()) {
    return std::nullopt;
  }
  const ojson& ts = breakpoints[index]["tS"];
  std::size_t matches = 0;
  for (const ojson& breakpoint : breakpoints) {
    if (breakpoint.is_object() && breakpoint.contains("tS") && breakpoint["tS"].is_number() &&
        breakpoint["tS"] == ts) {
      ++matches;
    }
  }
  if (matches == 1) return ts;
  return std::nullopt;
}

// Match breakpoints by unique `tS` so an insert, delete, or reorder never attaches a foreign
// extension to the wrong breakpoint. The positional fallback applies only when NEITHER side has
// a determinable identity at that index (legacy/degenerate documents): donating a time-keyed
// node positionally is exactly the misattribution this matcher exists to prevent.
void patchBreakpoints(ojson& target, const ojson& desired) {
  std::vector<uint8_t> used(target.size(), 0);
  ojson patched = ojson::array();
  for (std::size_t i = 0; i < desired.size(); ++i) {
    std::optional<std::size_t> matched;
    const std::optional<ojson> ts = uniqueBreakpointTsAt(desired, i);
    if (ts.has_value()) {
      for (std::size_t j = 0; j < target.size(); ++j) {
        const std::optional<ojson> currentTs = uniqueBreakpointTsAt(target, j);
        if (!used[j] && currentTs.has_value() && *currentTs == *ts) {
          matched = j;
          break;
        }
      }
    } else if (i < target.size() && !used[i] && !uniqueBreakpointTsAt(target, i).has_value()) {
      matched = i;
    }

    if (matched.has_value()) used[*matched] = 1;
    if (matched.has_value() && target[*matched].is_object() && desired[i].is_object()) {
      ojson breakpoint = target[*matched];
      patchBreakpoint(breakpoint, desired[i]);
      patched.push_back(std::move(breakpoint));
    } else {
      patched.push_back(desired[i]);
    }
  }
  target = std::move(patched);
}

void patchPowerProfile(ojson& target, const ojson& desired) {
  const auto it = desired.find("breakpoints");
  if (it == desired.end()) {
    target.erase("breakpoints");
  } else if (!it->is_array() || !target.contains("breakpoints") ||
             !target["breakpoints"].is_array()) {
    patchOwnedMember(target, "breakpoints", *it);
  } else {
    ojson breakpoints = target["breakpoints"];
    patchBreakpoints(breakpoints, *it);
    patchOwnedMember(target, "breakpoints", breakpoints);
  }
}

// The state owns only the documented HeatSourceRect fields. Keep every other source member
// verbatim: extensions from a newer file or a future native feature have no typed owner here
// and must survive an edit to a modeled field.
void patchLoadSource(ojson& target, const ojson& desired) {
  // Keep the exact load-map / transient-profile append order for newly added sources.
  OrderedPatch patch(target);
  static constexpr const char* kPrefixKeys[] = {
      "x", "y", "w", "d", "power", "label", "contactResistance"};
  patch.members(desired, kPrefixKeys, std::size(kPrefixKeys));
  patch.object(desired, "tec", patchTecSpec);
  static constexpr const char* kTimKeys[] = {"tim1R", "tim2R"};
  patch.members(desired, kTimKeys, std::size(kTimKeys));
  patch.member(desired, "face");
  patch.object(desired, "powerProfile", patchPowerProfile);
}

std::optional<std::string> uniqueSourceLabelAt(const ojson& sources, std::size_t index) {
  if (index >= sources.size() || !sources[index].is_object() ||
      !sources[index].contains("label") || !sources[index]["label"].is_string()) {
    return std::nullopt;
  }
  const std::string label = sources[index]["label"].get<std::string>();
  std::size_t matches = 0;
  for (const ojson& source : sources) {
    if (source.is_object() && source.contains("label") && source["label"].is_string() &&
        source["label"].get<std::string>() == label) {
      ++matches;
    }
  }
  if (matches == 1) return label;
  return std::nullopt;
}

// The load object currently owns only its ordered `sources` array. A unique label tracks an
// extension through a deletion/reorder. The positional fallback applies only when NEITHER side
// has a determinable unique label at that index: a desired source with a fresh label is NEW (its
// slot's old occupant may be a deleted neighbor whose extensions must not migrate onto it), and
// a labeled document node whose label vanished from the model was deleted (its extensions must
// not be donated to whatever now sits at its position). Unknown siblings of `load` are
// deliberately never touched.
void patchLoad(ojson& target, const ojson& desired) {
  const ojson& desiredSources = desired.at("sources");
  if (!target.contains("sources") || !target["sources"].is_array()) {
    patchOwnedMember(target, "sources", desiredSources);
    return;
  }

  const ojson& currentSources = target["sources"];
  std::vector<uint8_t> used(currentSources.size(), 0);
  ojson patched = ojson::array();
  for (std::size_t i = 0; i < desiredSources.size(); ++i) {
    std::optional<std::size_t> matched;
    const std::optional<std::string> label = uniqueSourceLabelAt(desiredSources, i);
    if (label.has_value()) {
      for (std::size_t j = 0; j < currentSources.size(); ++j) {
        const std::optional<std::string> currentLabel = uniqueSourceLabelAt(currentSources, j);
        if (!used[j] && currentLabel.has_value() && *currentLabel == *label) {
          matched = j;
          break;
        }
      }
    } else if (i < currentSources.size() && !used[i] &&
               !uniqueSourceLabelAt(currentSources, i).has_value()) {
      matched = i;
    }

    const ojson& desiredSource = desiredSources[i];
    if (matched.has_value()) used[*matched] = 1;
    if (matched.has_value() && currentSources[*matched].is_object() &&
        desiredSource.is_object()) {
      ojson source = currentSources[*matched];
      patchLoadSource(source, desiredSource);
      patched.push_back(std::move(source));
    } else {
      patched.push_back(desiredSource);
    }
  }
  patchOwnedMember(target, "sources", patched);
}

void patchTransientStep(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"dtMaxS", "refineAfterBreakpoint", "maxSteps"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchTransientFrames(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"budgetBytes", "keyframeStride", "keepPeak"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchTransientPool(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"posture", "macroStepK"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchTransientGamma(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {
      "enabled", "tauPulldownS", "tauCondenserS", "evapWallJK", "loopVaporVolM3",
      "rewetFraction"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchTransient(ojson& target, const ojson& desired) {
  // Follow the serializer's emission order. This matters when a valid old object receives a
  // newly modeled member: ordered_json then remains deterministic without rewriting unknowns.
  OrderedPatch patch(target);
  patch.member(desired, "durationS");
  patch.object(desired, "step", patchTransientStep);
  patch.object(desired, "frames", patchTransientFrames);
  patch.member(desired, "junctionLimitK");
  patch.member(desired, "maxStepCellProduct");
  patch.object(desired, "pool", patchTransientPool);
  patch.object(desired, "gamma", patchTransientGamma);
}

// E13/P2 (D-E13-17): the loop block. Same OrderedPatch discipline as `transient` — follow the
// serializer's emission order so a newly modeled member is INSERTED at its anchor rather than
// appended behind the unknown keys a foreign author may have left in the block.
void patchLoopInlet(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"source",   "fluid",    "phase",  "mdotTotal",
                                          "pressure", "quality", "temperature"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

// E15/M1 (D-E15-11): the four secondary sub-objects, owned members in the serializer's key order.
void patchCoolantFluid(ojson& target, const ojson& desired);  // defined below (E15/M0)
void patchSecondaryLine(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"length",   "innerDiameter", "bendCount", "totalBendAngle",
                                          "heatGain", "uaAmbient",     "tAmbient"};
  // E15 swarm review (9): the writer omits a zero bendCount (the model's default); an AUTHORED
  // `"bendCount": 0` is the same model value, so an unedited save keeps it byte for byte.
  ojson d = desired;
  if (!d.contains("bendCount") && target.contains("bendCount") &&
      target["bendCount"].is_number() && target["bendCount"].get<double>() == 0.0) {
    d["bendCount"] = target["bendCount"];
  }
  patchOwnedMembers(target, d, kKeys, std::size(kKeys));
}
void patchSecondaryLines(ojson& target, const ojson& desired) {
  OrderedPatch patch(target);
  patch.object(desired, "supply", patchSecondaryLine);
  patch.object(desired, "return", patchSecondaryLine);
}
void patchLoopPump(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"kind", "mdot", "volumeFlow", "a0",
                                          "a1",   "a2",   "efficiency", "heatToFluid"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}
void patchLoopSink(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"kind", "supplyT", "UA", "Tsat"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchLoop(ojson& target, const ojson& desired) {
  OrderedPatch patch(target);
  static constexpr const char* kShapeKeys[] = {"enabled", "branches", "stationsPerBranch"};
  patch.members(desired, kShapeKeys, std::size(kShapeKeys));
  patch.object(desired, "inlet", patchLoopInlet);
  // E15/M1 (D-E15-11): the secondary sub-objects sit between `inlet` and `e0Reference` — the
  // serializer's slot, so a newly authored sink is INSERTED there (the OrderedPatch anchor rule).
  patch.object(desired, "fluid", patchCoolantFluid);
  patch.object(desired, "lines", patchSecondaryLines);
  patch.object(desired, "pump", patchLoopPump);
  patch.object(desired, "sink", patchLoopSink);
  patch.member(desired, "e0Reference");
  patch.member(desired, "powerScales");
}

// E15/M0 (D-E15-4/11): the `channels.fluid` object — owned members in the serializer's key order
// so a foreign member inside the block survives and a newly authored member lands at its anchor.
void patchCoolantFluid(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"kind", "name", "massFraction", "T0", "rho0", "rhoSlope",
                                          "cp0", "cpSlope", "k0", "kSlope", "mu0", "muLogSlope",
                                          "freezeT", "label"};
  // E15 swarm review (9): a custom fluid authored WITHOUT `name` parses to the display default
  // "custom", which the writer always emits; an unedited save must not add the key.
  ojson d = desired;
  if (!target.contains("name") && d.contains("kind") && d["kind"] == "custom" &&
      d.contains("name") && d["name"] == "custom") {
    d.erase("name");
  }
  patchOwnedMembers(target, d, kKeys, std::size(kKeys));
}

void patchChannels(ojson& target, const ojson& desired) {
  OrderedPatch patch(target);
  static constexpr const char* kPrefixKeys[] = {
      "enabled", "source", "refrigerantManual", "mdotManual", "inletPressureManual",
      "inletQualityManual"};
  patch.members(desired, kPrefixKeys, std::size(kPrefixKeys));
  patch.object(desired, "inlet", patchPortRegion);
  patch.object(desired, "outlet", patchPortRegion);
  patch.member(desired, "correlation");
  patch.member(desired, "phase");
  patch.member(desired, "inletTemperature");
  patch.object(desired, "fluid", patchCoolantFluid);  // E15/M0: after inletTemperature
  static constexpr const char* kBathKeys[] = {
      "bathFamily", "bathFluid", "bathPressure", "bathTemp", "bathPouredBasis",
      "bathPouredValue", "bathLoop"};
  patch.members(desired, kBathKeys, std::size(kBathKeys));
  patch.object(desired, "bathSeal", patchPortRegion);
}

void patchAdaptivePolicy(ojson& target, const ojson& desired) {
  OrderedPatch patch(target);
  static constexpr const char* keys[] = {"minCellSize", "maxCellSize", "maxCells",
                                        "maxRefinementPasses", "temperatureTolerance",
                                        "markingFraction"};
  patch.members(desired, keys, std::size(keys));
}
void patchDiscretization(ojson& target, const ojson& desired) {
  OrderedPatch patch(target);
  patch.member(desired, "version");
  patch.member(desired, "mode");
  patch.object(desired, "adaptive", patchAdaptivePolicy);
}

}  // namespace

void patchPlateDocumentSection(ojson& target, const ojson& desired) {
  // Keep the same key order as the modeled serializer whenever a member is newly introduced.
  OrderedPatch patch(target);
  patch.object(desired, "material", patchMaterial);
  static constexpr const char* kPlateInputKeys[] = {
      "hCoolant", "TcoolantMode", "TcoolantManual", "wettedMode", "floodLevel",
      "floodVaporH"};
  patch.members(desired, kPlateInputKeys, std::size(kPlateInputKeys));
  // E12β (D-E12-3): the jet block keeps the serializer's pool-key position (after floodVaporH,
  // before voxelSize) so a newly authored jet is INSERTED there rather than appended behind later
  // keys — the OrderedPatch anchor rule.
  patch.object(desired, "jet", patchJet);
  patch.member(desired, "voxelSize");
  patch.object(desired, "discretization", patchDiscretization);
  // `load` needs label-aware source matching but occupies its normal serializer position, so it
  // runs through the same anchor chain as its neighbors.
  patch.object(desired, "load", patchLoad);
  patch.object(desired, "ihsBlock", patchIhsBlock);
  // E13/P0 (D-E13-9): bodies + interfaces are whole-value array members in the serializer slot
  // after ihsBlock — replaced wholesale when present, erased when the model omits them (empty).
  patch.member(desired, "sourceBodies");
  patch.member(desired, "interfaces");
  // E13/P2 (D-E13-17): the loop block sits between `interfaces` and `transient` — the
  // serializer's slot, so a newly authored loop is INSERTED there (the OrderedPatch anchor rule).
  patch.object(desired, "loop", patchLoop);
  patch.object(desired, "transient", patchTransient);
  patch.member(desired, "maxTotalCells");
  patch.member(desired, "maxSolidCells");
  patch.member(desired, "meshName");
  patch.object(desired, "meshImport", patchMeshImport);
  // E18 / spec 2A: the generator block sits between meshImport and geometry, present IFF the
  // model has one (member erase-on-absence: a plate replaced or detached drops the block).
  patch.object(desired, "generator", patchGenerator);
  patch.object(desired, "geometry", patchGeometry);
  patch.object(desired, "channels", patchChannels);
}

}  // namespace cryo::app
