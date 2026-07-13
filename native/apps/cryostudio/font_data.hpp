// ============================================================================================
// font_data.hpp — accessor for the build-time-embedded UI font (DejaVu Sans 2.37).
//
// The TTF bytes are generated into ${CMAKE_CURRENT_BINARY_DIR}/generated/font_data.cpp at
// configure time from third_party/dejavu-fonts/DejaVuSans.ttf (hex read + configure_file — the
// same embed pattern as credits_manifest.hpp.in). Keeping the array in its own generated TU
// means window-shell edits never recompile the ~757 KB byte table.
// ============================================================================================
#pragma once

namespace cryostudio {

const unsigned char* dejaVuSansTTF();
int dejaVuSansTTFSize();

}  // namespace cryostudio
