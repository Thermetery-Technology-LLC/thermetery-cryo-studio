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

// Set one documented member from `desired`, or erase it when the model intentionally omits it.
// Callers use this in serializer order so newly introduced members keep the canonical order.
void patchOwnedMemberFromDesired(ojson& target, const ojson& desired, const char* key) {
  const auto desiredIt = desired.find(key);
  if (desiredIt != desired.end()) patchOwnedMember(target, key, *desiredIt);
  else target.erase(key);
}

// Set each documented member from `desired` and erase it only when the model intentionally
// omits it. Members not named by the caller are foreign extensions and are never touched.
void patchOwnedMembers(ojson& target, const ojson& desired, const char* const* keys,
                       std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    patchOwnedMemberFromDesired(target, desired, keys[i]);
  }
}

using ObjectPatcher = void (*)(ojson&, const ojson&);

// Apply an object-specific ownership schema when both old and new values are objects. A scalar,
// null, or malformed old value is replaced with the canonical modeled value; this matches the
// prior serializer while avoiding a destructive replacement of a valid object with extensions.
void patchOwnedObjectMember(ojson& target, const char* key, const ojson& desired,
                            ObjectPatcher patchObject) {
  const auto desiredIt = desired.find(key);
  if (desiredIt == desired.end()) {
    target.erase(key);
    return;
  }
  if (!desiredIt->is_object() || !target.contains(key) || !target[key].is_object()) {
    patchOwnedMember(target, key, *desiredIt);
    return;
  }
  ojson child = target[key];
  patchObject(child, *desiredIt);
  patchOwnedMember(target, key, child);
}

void patchMaterial(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"name", "k", "density", "cp"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchMeshImport(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"loadFace", "center", "hiddenBodies"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
}

void patchIhsBlock(ojson& target, const ojson& desired) {
  static constexpr const char* kKeys[] = {"x", "y", "w", "d", "thicknessMm"};
  patchOwnedMembers(target, desired, kKeys, std::size(kKeys));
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

void patchBreakpoints(ojson& target, const ojson& desired) {
  ojson patched = ojson::array();
  for (std::size_t i = 0; i < desired.size(); ++i) {
    if (i < target.size() && target[i].is_object() && desired[i].is_object()) {
      ojson breakpoint = target[i];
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
  static constexpr const char* kPrefixKeys[] = {
      "x", "y", "w", "d", "power", "label", "contactResistance"};
  patchOwnedMembers(target, desired, kPrefixKeys, std::size(kPrefixKeys));
  patchOwnedObjectMember(target, "tec", desired, patchTecSpec);
  static constexpr const char* kTimKeys[] = {"tim1R", "tim2R"};
  patchOwnedMembers(target, desired, kTimKeys, std::size(kTimKeys));
  patchOwnedObjectMember(target, "powerProfile", desired, patchPowerProfile);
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
// extension through a deletion/reorder. Duplicate or missing labels retain the conservative,
// deterministic positional association, but only while that original slot is still unused.
// Unknown siblings of `load` are deliberately never touched.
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
    if (const std::optional<std::string> label = uniqueSourceLabelAt(desiredSources, i);
        label.has_value()) {
      for (std::size_t j = 0; j < currentSources.size(); ++j) {
        const std::optional<std::string> currentLabel = uniqueSourceLabelAt(currentSources, j);
        if (!used[j] && currentLabel.has_value() && *currentLabel == *label) {
          matched = j;
          break;
        }
      }
    }
    if (!matched.has_value() && i < currentSources.size() && !used[i]) matched = i;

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
  patchOwnedMemberFromDesired(target, desired, "durationS");
  patchOwnedObjectMember(target, "step", desired, patchTransientStep);
  patchOwnedObjectMember(target, "frames", desired, patchTransientFrames);
  patchOwnedMemberFromDesired(target, desired, "junctionLimitK");
  patchOwnedMemberFromDesired(target, desired, "maxStepCellProduct");
  patchOwnedObjectMember(target, "pool", desired, patchTransientPool);
  patchOwnedObjectMember(target, "gamma", desired, patchTransientGamma);
}

void patchChannels(ojson& target, const ojson& desired) {
  static constexpr const char* kPrefixKeys[] = {
      "enabled", "source", "refrigerantManual", "mdotManual", "inletPressureManual",
      "inletQualityManual"};
  patchOwnedMembers(target, desired, kPrefixKeys, std::size(kPrefixKeys));
  patchOwnedObjectMember(target, "inlet", desired, patchPortRegion);
  patchOwnedObjectMember(target, "outlet", desired, patchPortRegion);
  patchOwnedMemberFromDesired(target, desired, "correlation");
  patchOwnedMemberFromDesired(target, desired, "phase");
  patchOwnedMemberFromDesired(target, desired, "inletTemperature");
  static constexpr const char* kBathKeys[] = {
      "bathFamily", "bathFluid", "bathPressure", "bathTemp", "bathPouredBasis",
      "bathPouredValue", "bathLoop"};
  patchOwnedMembers(target, desired, kBathKeys, std::size(kBathKeys));
  patchOwnedObjectMember(target, "bathSeal", desired, patchPortRegion);
}

}  // namespace

void patchPlateDocumentSection(ojson& target, const ojson& desired) {
  // Keep the same key order as the modeled serializer whenever a member is newly introduced.
  patchOwnedObjectMember(target, "material", desired, patchMaterial);
  static constexpr const char* kPlateInputKeys[] = {
      "hCoolant", "TcoolantMode", "TcoolantManual", "wettedMode", "floodLevel",
      "floodVaporH", "voxelSize"};
  patchOwnedMembers(target, desired, kPlateInputKeys, std::size(kPlateInputKeys));

  // `load` needs label-aware source matching, but occupies its normal serializer position.
  const ojson& desiredLoad = desired.at("load");
  if (!target.contains("load") || !target["load"].is_object()) {
    patchOwnedMember(target, "load", desiredLoad);
  } else {
    ojson load = target["load"];
    patchLoad(load, desiredLoad);
    patchOwnedMember(target, "load", load);
  }

  patchOwnedObjectMember(target, "ihsBlock", desired, patchIhsBlock);
  patchOwnedObjectMember(target, "transient", desired, patchTransient);
  patchOwnedMemberFromDesired(target, desired, "maxTotalCells");
  patchOwnedMemberFromDesired(target, desired, "maxSolidCells");
  patchOwnedMemberFromDesired(target, desired, "meshName");
  patchOwnedObjectMember(target, "meshImport", desired, patchMeshImport);
  patchOwnedObjectMember(target, "channels", desired, patchChannels);
}

}  // namespace cryo::app
