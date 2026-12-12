# E19 run window, lead rulings 26 and 42(a): the Workshop view's and the Builder canvas's Delete
# and Backspace change nothing while a run is tracked (cryostudio::workshop_delete_gate). A text
# pin, not a behaviour test: no test target can compile workshop_view.cpp or builder_canvas.cpp
# without the real window (the first links the Vulkan workshop renderer, the second draws through
# a live ImGui frame), and window_app.cpp is compiled by no test. It pins:
#   1. ui/workshop/workshop_view.cpp has exactly one Delete/Backspace key check, and that check
#      is gated by !deps.documentKeysBlocked;
#   2. ui/builder/builder_canvas.cpp has exactly one Delete/Backspace key check, and that check
#      is gated by its parameter !documentKeysBlocked;
#   3. no other source of the app (window_app.cpp and ui/, tests excluded) reads Delete or
#      Backspace, so a new handler cannot skip the gate unnoticed;
#   4. window_app.cpp feeds both from buildUi's runTracked, the value that gates Ctrl+N/O/Z/Y
#      (st.runWindow.blocksDocumentKeys(currentRunKind(st))), and from nothing else.
# Usage:
#   cmake -DAPP_SRC_DIR=<apps/cryostudio> -P workshop_delete_gate.cmake
if(NOT APP_SRC_DIR)
  message(FATAL_ERROR "workshop_delete_gate: APP_SRC_DIR is not set")
endif()
set(bad "")

# One Delete and one Backspace in `file`, in the one check that matches `gate`.
function(check_one_gated_check file gate what)
  file(READ "${APP_SRC_DIR}/${file}" text)
  string(REGEX MATCHALL "ImGuiKey_Delete" deletes "${text}")
  string(REGEX MATCHALL "ImGuiKey_Backspace" backspaces "${text}")
  list(LENGTH deletes nDelete)
  list(LENGTH backspaces nBackspace)
  if(NOT nDelete EQUAL 1 OR NOT nBackspace EQUAL 1)
    list(APPEND bad "${file}: expected one ImGuiKey_Delete and one ImGuiKey_Backspace, found ${nDelete} and ${nBackspace}")
  endif()
  if(NOT text MATCHES "${gate}")
    list(APPEND bad "${file}: the Delete/Backspace check is not gated by ${what}")
  endif()
  set(bad "${bad}" PARENT_SCOPE)
endfunction()

check_one_gated_check("ui/workshop/workshop_view.cpp"
  "if \\(!deps\\.documentKeysBlocked &&[ \t\r\n]*\\(ImGui::IsKeyPressed\\(ImGuiKey_Delete\\) \\|\\| ImGui::IsKeyPressed\\(ImGuiKey_Backspace\\)\\)\\) {"
  "!deps.documentKeysBlocked")
check_one_gated_check("ui/builder/builder_canvas.cpp"
  "if \\(!documentKeysBlocked &&[ \t\r\n]*\\(ImGui::IsKeyPressed\\(ImGuiKey_Delete\\) \\|\\| ImGui::IsKeyPressed\\(ImGuiKey_Backspace\\)\\)\\) {[ \t\r\n]*ca::deleteKey\\(ui\\.canvas, app\\);"
  "!documentKeysBlocked")

file(READ "${APP_SRC_DIR}/ui/builder/builder_canvas.cpp" canvas)
if(NOT canvas MATCHES "void drawBuilderCanvas\\(cryo::app::AppState& app, BuilderUiState& ui, bool documentKeysBlocked\\) {")
  list(APPEND bad "builder_canvas.cpp: drawBuilderCanvas does not take bool documentKeysBlocked")
endif()
# The parameter is by value: an assignment to it (documentKeysBlocked = false;) would ungate the
# check above while every pattern still matched.
if(canvas MATCHES "documentKeysBlocked[ \t\r\n]*([-+*/|&^]?=[^=])")
  list(APPEND bad "builder_canvas.cpp: documentKeysBlocked is assigned; it must be the shell's value as passed")
endif()

file(GLOB_RECURSE sources RELATIVE "${APP_SRC_DIR}" "${APP_SRC_DIR}/ui/*.cpp" "${APP_SRC_DIR}/ui/*.hpp")
list(APPEND sources "window_app.cpp")
foreach(src IN LISTS sources)
  if(src STREQUAL "ui/workshop/workshop_view.cpp" OR src STREQUAL "ui/builder/builder_canvas.cpp")
    continue()
  endif()
  file(READ "${APP_SRC_DIR}/${src}" text)
  if(text MATCHES "ImGuiKey_Delete|ImGuiKey_Backspace")
    list(APPEND bad "${src}: reads Delete or Backspace outside the two gated checks")
  endif()
endforeach()

file(READ "${APP_SRC_DIR}/window_app.cpp" shell)
if(NOT shell MATCHES "const bool runTracked = st\\.runWindow\\.blocksDocumentKeys\\(currentRunKind\\(st\\)\\);")
  list(APPEND bad "window_app.cpp: runTracked is not st.runWindow.blocksDocumentKeys(currentRunKind(st))")
endif()
if(NOT shell MATCHES "!runTracked && ImGui::IsKeyPressed\\(ImGuiKey_N, false\\)")
  list(APPEND bad "window_app.cpp: runTracked no longer gates Ctrl+N")
endif()
if(NOT shell MATCHES "drawWorkshopWindow\\(st, runTracked\\);")
  list(APPEND bad "window_app.cpp: drawWorkshopWindow is not called with runTracked")
endif()
string(REGEX MATCHALL "documentKeysBlocked = [^;]*;" feeds "${shell}")
if(NOT feeds STREQUAL "documentKeysBlocked = documentKeysBlocked;")
  list(APPEND bad "window_app.cpp: WorkshopViewDeps::documentKeysBlocked must be fed only by drawWorkshopWindow's parameter; found: ${feeds}")
endif()
if(NOT shell MATCHES "drawBuilderWindow\\(st, runTracked\\);")
  list(APPEND bad "window_app.cpp: drawBuilderWindow is not called with runTracked")
endif()
string(REGEX MATCHALL "drawBuilderCanvas\\([^;]*;" canvasCalls "${shell}")
if(NOT canvasCalls STREQUAL "drawBuilderCanvas(st.app, st.builder, documentKeysBlocked);")
  list(APPEND bad "window_app.cpp: drawBuilderCanvas must be called once, with drawBuilderWindow's parameter; found: ${canvasCalls}")
endif()
if(NOT shell MATCHES "void drawBuilderWindow\\(ShellState& st, bool documentKeysBlocked\\) {")
  list(APPEND bad "window_app.cpp: drawBuilderWindow does not take bool documentKeysBlocked")
endif()

if(bad)
  string(REPLACE ";" "\n  " list "${bad}")
  message(FATAL_ERROR "workshop_delete_gate:\n  ${list}")
endif()
message(STATUS "workshop_delete_gate: Delete/Backspace in the Workshop and the Builder canvas gated by the run tracker's document-key block")
