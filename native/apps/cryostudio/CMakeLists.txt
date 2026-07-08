# N3.0 — Cryo Studio native application shell: GLFW + Vulkan + Dear ImGui (docking).
#
# Opens a window with a dockspace + placeholder panels and runs a FIFO-vsync frame loop.
# `--frames N` renders N frames headless then exits 0 (CI / executor verification path).
#
# GPU-only (needs Vulkan present); the parent guards add_subdirectory on CRYO_BUILD_GPU.
# Console kept (NOT WIN32) so printf diagnostics are visible.

# Embed the third-party manifest into the binary at build time so the Credits screen stays in
# lockstep with the shipped tree (design N3.2). Reconfigures when the manifest changes.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/third_party/MANIFEST.json")
file(READ "${CMAKE_SOURCE_DIR}/third_party/MANIFEST.json" CRYO_MANIFEST_JSON)
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/credits_manifest.hpp.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/credits_manifest.hpp"
  @ONLY)

# Embed the UI font (DejaVu Sans — third_party/dejavu-fonts) the same way: hex-read at configure
# time into a generated TU. Replaces ImGui's Latin-1-only ProggyClean default so the chrome /
# results glyphs (snowflake, carets, ellipsis, dashes, rho, degree…) render as real glyphs.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/third_party/dejavu-fonts/DejaVuSans.ttf")
file(READ "${CMAKE_SOURCE_DIR}/third_party/dejavu-fonts/DejaVuSans.ttf" CRYO_FONT_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," CRYO_FONT_TTF_BYTES "${CRYO_FONT_HEX}")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/font_data.cpp.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/font_data.cpp"
  @ONLY)

add_executable(cryostudio
  main.cpp
  gpu_window.cpp
  field_texture.cpp
  solver_thread.cpp
  render3d.cpp
  win32_dialog.cpp
  ui/top_bar.cpp
  ui/status_bar.cpp
  ui/results_view.cpp
  ui/ph_diagram.cpp
  ui/builder/part_icons.cpp
  ui/builder/builder_canvas.cpp
  ui/builder/builder_palette.cpp
  ui/builder/inspector.cpp
  ui/platelab/plate_panels.cpp
  ui/platelab/loadmap_editor.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/generated/font_data.cpp")

# Win32 native file dialogs (IFileOpenDialog / IFileSaveDialog) need the COM + shell libraries.
if(WIN32)
  target_link_libraries(cryostudio PRIVATE ole32 uuid shell32)
endif()
target_include_directories(cryostudio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# The generated font_data.cpp lives in the binary dir but includes the source-dir font_data.hpp.
target_include_directories(cryostudio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# json_adapters.hpp / design_file.hpp live in cryo_core's PRIVATE src dir (symbols compiled into
# libcryo_core.a; reached via this include path, exactly how the app/cycle tests reach them).
target_include_directories(cryostudio PRIVATE "${CMAKE_SOURCE_DIR}/libs/core/src")

# imgui PUBLIC-links glfw + volk + cryo_vulkan_headers, and carries the
# IMGUI_IMPL_VULKAN_USE_VOLK + VK_NO_PROTOTYPES compile defs. Linking it transitively brings
# the windowing + Vulkan stack; we name glfw/volk/cryo_vulkan_headers explicitly for clarity.
target_link_libraries(cryostudio PRIVATE
  imgui
  glfw
  volk
  cryo_vulkan_headers
  cryo_plate   # simulatePlate + viz helpers (COOLPROP-free E0/E1; brings cryo_conduction/core/cycle)
  cryo_app)    # N5.1: AppState + demos + compile (graph→SystemSpec); COOLPROP-free, ctest-able

# E1 in the app: when CoolProp is built, link the props lane so the app can build a saturation
# table (buildSatTable) for channels-enabled designs and run the coupled solve. Off by default —
# the app stays COOLPROP-free and rejects E1 designs with a clear message. cryo_cycle (solveSystem
# for the N5.1 headless cycle) arrives transitively via cryo_plate's PUBLIC link.
if(CRYO_BUILD_COOLPROP)
  target_link_libraries(cryostudio PRIVATE cryo_props)
  target_compile_definitions(cryostudio PRIVATE CRYO_HAVE_COOLPROP)
endif()

# --check-golden reuses the golden loaders + comparators (loadJsonFile, compareWarningSets) from
# cryo_test_support — a lightweight static lib (golden.cpp + cryo_core + nlohmann_json; NO GPU/
# CoolProp/ImGui baggage). Linked ONLY when tests AND CoolProp are on (the two demo cycle ctests
# need both); CRYO_HAVE_TEST_SUPPORT guards the flag's comparator so the shipping/non-test exe
# stays free of the test-only global check/fail state. The flags themselves (--load-demo/
# --run-cycle/--dump-results-json/--check-spec) are always available.
if(CRYO_BUILD_TESTS AND CRYO_BUILD_COOLPROP)
  target_link_libraries(cryostudio PRIVATE cryo_test_support)
  target_include_directories(cryostudio PRIVATE "${CMAKE_SOURCE_DIR}/tests/support")
  target_compile_definitions(cryostudio PRIVATE CRYO_HAVE_TEST_SUPPORT)
endif()

cryo_target_warnings(cryostudio)   # -Wall -Wextra -Werror  (our code, strict)
cryo_fp_strict(cryostudio)         # -ffp-contract=off / /fp:precise (determinism policy)

# Credits-integrity guard: `--credits` parses the build-time-embedded third_party manifest and
# exits 0 iff it is non-empty. Combined with the configure_file CONFIGURE_DEPENDS re-embed, the
# credits screen cannot silently drift from third_party/MANIFEST.json. Returns before any GLFW /
# Vulkan init, so it runs on headless CI too.
if(CRYO_BUILD_TESTS)
  add_test(NAME "cryostudio::credits" COMMAND cryostudio --credits)
  set_tests_properties("cryostudio::credits" PROPERTIES LABELS "app")

  # File > Save logic (headless): open the E0 design, save it both document-preserving and
  # fresh-build, re-open each, and confirm the plate scalars round-trip. Exits 0 iff both paths
  # match. Returns before any GLFW/Vulkan init.
  add_test(NAME "cryostudio::save_roundtrip"
           COMMAND cryostudio --save-roundtrip
                   "${CRYO_VALIDATION_DIR}/designs/plate-e0-sample-200w.design.json"
                   "${CMAKE_CURRENT_BINARY_DIR}/save_rt_out.json")
  set_tests_properties("cryostudio::save_roundtrip" PROPERTIES LABELS "app")

  # N6 Builder layout goldens: headless (no window/Vulkan) layoutGraph dump through the
  # embedded font atlas, byte-gated against the committed goldens (native self-goldens — they
  # trip on font/metric/port-math changes; regenerate + review via --dump-graph-layout).
  # EXISTS-guarded so the tree stays green until the goldens are generated at the N6 gate.
  foreach(_demo_pair "layout_demo1;r290-chiller-1kw;demo1" "layout_demo2;cascade-minus45-400w;demo2")
    list(GET _demo_pair 0 _lt_name)
    list(GET _demo_pair 1 _lt_id)
    list(GET _demo_pair 2 _lt_file)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/goldens/${_lt_file}-layout.json")
      add_test(NAME "cryostudio::${_lt_name}"
               COMMAND cryostudio --load-demo ${_lt_id}
                       --dump-graph-layout "${CMAKE_CURRENT_BINARY_DIR}/${_lt_file}_layout_out.json"
                       --check-layout "${CMAKE_CURRENT_SOURCE_DIR}/goldens/${_lt_file}-layout.json")
      set_tests_properties("cryostudio::${_lt_name}" PROPERTIES LABELS "app")
    endif()
  endforeach()

  # E4/P1 mesh-import gate of record: cpu-evap.stl through the REAL import pipeline (web
  # MeshPanel parity) — loadDesign(v5 fixture: loadFace -y, mounting frame hidden, centered) →
  # importPlateMesh → derived merged mesh asserted 66x66x79 mm → beginRunPlate ≡
  # lowerDesign(derived mesh) → E0 solve → canonical dump byte-deterministic across two runs +
  # submitPlateAuto == sync (all inside the driver/exe; see plate_e2e_import.cmake).
  # COOLPROP-free: the fixture solves E0 with wettedMode allExceptBase.
  add_test(NAME "cryostudio::plate_e2e_import"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/cpu-evap-import.design.json"
                   "-DSTL=${CRYO_VALIDATION_DIR}/meshes/cpu-evap.stl"
                   "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_import_1.json"
                   "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_import_2.json"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_import.cmake")
  set_tests_properties("cryostudio::plate_e2e_import" PROPERTIES
    LABELS "app"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # N5.1 cycle-in-app gates (COOLPROP-guarded): load a canned demo, compile its graph to a
  # SystemSpec, solve it SYNC and ASYNC (the exe asserts async==sync byte-identical internally),
  # dump the canonical async SystemResult, then gate it against the committed wasm-cpu golden with
  # the Gate C1 cycle tolerances (inside the exe via --check-golden, reusing cryo_test_support's
  # loaders + comparators). demo1 additionally asserts the COMPILED spec == the case file's
  # embedded `input` spec, field-for-field (--check-spec, the compile-parity clause). Both need
  # CoolProp AND tests (guarded above); env-exported CRYO_VALIDATION_DIR like the other suites.
  if(CRYO_BUILD_COOLPROP)
    add_test(NAME "cryostudio::cycle_demo1"
             COMMAND cryostudio --load-demo r290-chiller-1kw --run-cycle
                     --dump-results-json "${CMAKE_CURRENT_BINARY_DIR}/cycle_demo1_out.json"
                     --check-golden "${CRYO_VALIDATION_DIR}/golden/expected/wasm-cpu/demo1-system.json"
                     --check-spec "${CRYO_VALIDATION_DIR}/golden/cases/demo1-system.json")
    set_tests_properties("cryostudio::cycle_demo1" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    add_test(NAME "cryostudio::cycle_demo2"
             COMMAND cryostudio --load-demo cascade-minus45-400w --run-cycle
                     --dump-results-json "${CMAKE_CURRENT_BINARY_DIR}/cycle_demo2_out.json"
                     --check-golden "${CRYO_VALIDATION_DIR}/golden/expected/wasm-cpu/demo2-system.json")
    set_tests_properties("cryostudio::cycle_demo2" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    # N7 plate-lab parity gate of record: the E1 sample design through the NEW UI path
    # (loadDesign → beginRunPlate → shared channelsPrep → simulatePlate → finishRunPlate). The
    # driver (plate_e2e_ui.cmake) runs the exe TWICE + byte-compares the canonical dump
    # (determinism); the exe asserts --check-input-vs-lower (new-UI-path == lowerDesign, pre-prep)
    # and --plate-async (submitPlateAuto == sync, byte) internally via its exit code. COOLPROP-
    # guarded (the E1 solve needs a sat table); env CRYO_VALIDATION_DIR like the other suites.
    add_test(NAME "cryostudio::plate_e2e_ui"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-e1-sample-r134a.design.json"
                     "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_ui_1.json"
                     "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_ui_2.json"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_ui.cmake")
    set_tests_properties("cryostudio::plate_e2e_ui" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
  endif()
endif()
