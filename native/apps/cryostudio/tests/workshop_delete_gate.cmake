# E19 run window, lead ruling 26: the Workshop view's Delete and Backspace change nothing while a
# run is tracked (cryostudio::workshop_delete_gate). A text pin, not a behaviour test: no test
# target can compile workshop_view.cpp without the real window (it links the Vulkan workshop
# renderer), and window_app.cpp is compiled by no test. It pins two things:
#   1. ui/workshop/workshop_view.cpp has exactly one Delete/Backspace key check, and that check
#      is gated by !deps.documentKeysBlocked;
#   2. window_app.cpp feeds that field from buildUi's runTracked, the value that gates
#      Ctrl+N/O/Z/Y (st.runWindow.blocksDocumentKeys(currentRunKind(st))), and from nothing else.
# Usage:
#   cmake -DAPP_SRC_DIR=<apps/cryostudio> -P workshop_delete_gate.cmake
if(NOT APP_SRC_DIR)
  message(FATAL_ERROR "workshop_delete_gate: APP_SRC_DIR is not set")
endif()
set(bad "")

file(READ "${APP_SRC_DIR}/ui/workshop/workshop_view.cpp" view)
string(REGEX MATCHALL "ImGuiKey_Delete" deletes "${view}")
string(REGEX MATCHALL "ImGuiKey_Backspace" backspaces "${view}")
list(LENGTH deletes nDelete)
list(LENGTH backspaces nBackspace)
if(NOT nDelete EQUAL 1 OR NOT nBackspace EQUAL 1)
  list(APPEND bad "workshop_view.cpp: expected one ImGuiKey_Delete and one ImGuiKey_Backspace, found ${nDelete} and ${nBackspace}")
endif()
if(NOT view MATCHES "if \\(!deps\\.documentKeysBlocked &&[ \t\r\n]*\\(ImGui::IsKeyPressed\\(ImGuiKey_Delete\\) \\|\\| ImGui::IsKeyPressed\\(ImGuiKey_Backspace\\)\\)\\) {")
  list(APPEND bad "workshop_view.cpp: the Delete/Backspace check is not gated by !deps.documentKeysBlocked")
endif()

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

if(bad)
  string(REPLACE ";" "\n  " list "${bad}")
  message(FATAL_ERROR "workshop_delete_gate:\n  ${list}")
endif()
message(STATUS "workshop_delete_gate: Delete/Backspace gated by the run tracker's document-key block")
