// ============================================================================================
// plate_document_patch.hpp — ownership-aware patching for the persisted plate section.
//
// The app state builds the canonical modeled section. This module applies it to an ordered JSON
// backing document without disturbing foreign extension members that the native model does not
// own.
// ============================================================================================
#pragma once

#include <nlohmann/json.hpp>

namespace cryo::app {

// Apply every modeled member in `desired` to `target`. Modeled optional members absent from
// `desired` are erased; unowned members at every supported object level are retained.
void patchPlateDocumentSection(nlohmann::ordered_json& target,
                               const nlohmann::ordered_json& desired);

}  // namespace cryo::app
