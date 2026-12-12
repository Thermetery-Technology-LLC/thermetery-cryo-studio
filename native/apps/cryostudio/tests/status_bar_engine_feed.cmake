# E19 run window, lead ruling 42(b): while a cancelled run stops, the status bar's engine segment
# says "Cancelling…" and not "engine ready" (cryostudio::status_bar_engine_feed). The decision is
# RunWindowTracker::engineStatusOverride, tested in cryostudio::run_window_model. This text pin
# covers the two files no test compiles (status_bar.cpp draws through a live ImGui frame,
# window_app.cpp is compiled by no test):
#   1. window_app.cpp calls drawStatusBar once, with st.runWindow.engineStatusOverride();
#   2. status_bar.cpp draws the given text in place of the worker's label, with the busy dot,
#      and reads the worker's label nowhere else.
# Usage:
#   cmake -DAPP_SRC_DIR=<apps/cryostudio> -P status_bar_engine_feed.cmake
if(NOT APP_SRC_DIR)
  message(FATAL_ERROR "status_bar_engine_feed: APP_SRC_DIR is not set")
endif()
set(bad "")

file(READ "${APP_SRC_DIR}/window_app.cpp" shell)
string(REGEX MATCHALL "drawStatusBar\\([^;]*;" calls "${shell}")
if(NOT calls STREQUAL "drawStatusBar(st.app, st.chrome, st.runWindow.engineStatusOverride());")
  list(APPEND bad "window_app.cpp: drawStatusBar must be called once, with st.runWindow.engineStatusOverride(); found: ${calls}")
endif()

file(READ "${APP_SRC_DIR}/ui/status_bar.cpp" bar)
if(NOT bar MATCHES "const cryo::app::WorkerStatus dotStatus =[ \t\r\n]*engineText\\.has_value\\(\\) \\? cryo::app::WorkerStatus::Busy : workerStatus;")
  list(APPEND bad "status_bar.cpp: the dot is not the busy one while an engine text is given")
endif()
if(NOT bar MATCHES "const std::string engineLabel =[ \t\r\n]*engineText\\.has_value\\(\\) \\? \\*engineText : std::string\\(statusLabel\\(workerStatus\\)\\);")
  list(APPEND bad "status_bar.cpp: engineLabel is not the given engine text, else the worker's label")
endif()
if(NOT bar MATCHES "drawStatusDot\\(dotStatus\\);[ \t\r\n]*ImGui::SameLine\\(0\\.0f, 7\\.0f \\* uiScale\\(\\)\\);[ \t\r\n]*ImGui::TextUnformatted\\(engineLabel\\.c_str\\(\\)\\);")
  list(APPEND bad "status_bar.cpp: the engine segment does not draw dotStatus and engineLabel")
endif()
# Every statusLabel( call, whatever its argument: its definition and the engineLabel line only.
string(REGEX MATCHALL "statusLabel[ \t\r\n]*\\(" labelReads "${bar}")
list(LENGTH labelReads nLabelReads)
if(NOT nLabelReads EQUAL 2)
  list(APPEND bad "status_bar.cpp: statusLabel( appears ${nLabelReads} times; only its definition and engineLabel may name it")
endif()
if(NOT bar MATCHES "hoverTooltip\\(!workerError\\.empty\\(\\) \\? workerError : engineLabel\\);")
  list(APPEND bad "status_bar.cpp: the engine segment's tooltip is not the worker's error, else engineLabel")
endif()

if(bad)
  string(REPLACE ";" "\n  " list "${bad}")
  message(FATAL_ERROR "status_bar_engine_feed:\n  ${list}")
endif()
message(STATUS "status_bar_engine_feed: the engine segment draws the run window's Cancelling text while a run stops")
