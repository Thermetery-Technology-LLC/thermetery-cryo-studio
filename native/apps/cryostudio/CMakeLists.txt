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
  cli_options.cpp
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
  ui/workshop/workshop_view.cpp   # N8 U1b (stub until the lane lands)
  workshop_renderer.cpp           # N8 V1 (stub until the lane lands)
  workshop_cli.cpp                # N8 gate infra (stub until the lane lands)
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

# N8 V1: the workshop renderer loads its committed SPIR-V exactly like cryo_conduction does —
# $CRYO_SPV_DIR env wins at runtime, else this build-baked default (conduction CMakeLists:42-44
# mirrored; only those two targets consume committed .spv today).
target_compile_definitions(cryostudio PRIVATE
  "CRYO_SPV_DIR_DEFAULT=\"${CMAKE_SOURCE_DIR}/shaders/compiled\"")

# Credits-integrity guard: `--credits` parses the build-time-embedded third_party manifest and
# exits 0 iff it is non-empty. Combined with the configure_file CONFIGURE_DEPENDS re-embed, the
# credits screen cannot silently drift from third_party/MANIFEST.json. Returns before any GLFW /
# Vulkan init, so it runs on headless CI too.
if(CRYO_BUILD_TESTS)
  # The argv contract is independent of the Vulkan shell. Keep every composable validation flag
  # directly testable so adding another headless mode does not grow unverified parsing in main().
  add_executable(cryostudio_cli_options_test
    tests/cli_options_test.cpp
    cli_options.cpp)
  target_include_directories(cryostudio_cli_options_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  cryo_target_warnings(cryostudio_cli_options_test)
  cryo_fp_strict(cryostudio_cli_options_test)
  add_test(NAME "cryostudio::cli_options" COMMAND cryostudio_cli_options_test)
  set_tests_properties("cryostudio::cli_options" PROPERTIES LABELS "cpu;app")

  add_test(NAME "cryostudio::credits" COMMAND cryostudio --credits)
  set_tests_properties("cryostudio::credits" PROPERTIES LABELS "app")

  # N8 V1 renderer smoke (the first graphics-pipeline gate): surfaceless device → offscreen
  # instanced-Lambert render of a hardcoded one-box DisplayList, TWICE into fresh targets,
  # readback + byte-compare (determinism tripwire). Exit 125 = no Vulkan device (SKIPPED on
  # GPU-less CI, the conduction gpu:: model); nothing written to disk.
  add_test(NAME "gpu::workshop_renderer" COMMAND cryostudio --ws-smoke)
  set_tests_properties("gpu::workshop_renderer" PROPERTIES
    LABELS "gpu"
    SKIP_RETURN_CODE 125)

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

  # N8 Workshop scene-JSON goldens (native self-goldens, the layout-golden lineage): headless
  # --dump-workshop per (demo × camera preset), byte-gated against the committed goldens.
  # EXISTS-guarded so the tree stays green until the goldens land at the N8 gate ([F] one-time
  # byte audit attributes every emitted value on first commit).
  foreach(_ws_tuple
      "workshop_demo1_default;r290-chiller-1kw;demo1;default"
      "workshop_demo1_top;r290-chiller-1kw;demo1;top"
      "workshop_demo2_default;cascade-minus45-400w;demo2;default"
      "workshop_demo2_top;cascade-minus45-400w;demo2;top")
    list(GET _ws_tuple 0 _ws_name)
    list(GET _ws_tuple 1 _ws_id)
    list(GET _ws_tuple 2 _ws_file)
    list(GET _ws_tuple 3 _ws_cam)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/goldens/${_ws_file}-workshop-${_ws_cam}.json")
      add_test(NAME "cryostudio::${_ws_name}"
               COMMAND cryostudio --load-demo ${_ws_id} --ws-camera ${_ws_cam}
                       --dump-workshop "${CMAKE_CURRENT_BINARY_DIR}/${_ws_file}_workshop_${_ws_cam}_out.json"
                       --check-workshop "${CMAKE_CURRENT_SOURCE_DIR}/goldens/${_ws_file}-workshop-${_ws_cam}.json")
      set_tests_properties("cryostudio::${_ws_name}" PROPERTIES LABELS "app")
    endif()
  endforeach()

  # N8 e2e gesture gate: the pinned --ws-e2e-dump script (real interaction machine) must
  # reproduce the COMMITTED fixture byte-for-byte, twice (determinism), and the fixture must
  # round-trip through the document-preserving save path. EXISTS-guarded on the fixture.
  if(EXISTS "${CRYO_VALIDATION_DIR}/designs/native-workshop-edited.design.json")
    add_test(NAME "cryostudio::workshop_e2e"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/native-workshop-edited.design.json"
                     "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/ws_e2e_1.json"
                     "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/ws_e2e_2.json"
                     "-DRT=${CMAKE_CURRENT_BINARY_DIR}/ws_e2e_rt.json"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/workshop_e2e.cmake")
    set_tests_properties("cryostudio::workshop_e2e" PROPERTIES
      LABELS "app"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
  endif()

  # N8 GPU BMP tripwire: --ws-image renders TWICE on fresh surfaceless devices and
  # byte-compares in-process (exit 1 on divergence, 125 when no Vulkan device). The BMP is a
  # review artifact only — never committed (cross-driver variance).
  add_test(NAME "gpu::workshop_bmp"
           COMMAND cryostudio --load-demo r290-chiller-1kw
                   --ws-image "${CMAKE_CURRENT_BINARY_DIR}/ws_tripwire.bmp")
  set_tests_properties("gpu::workshop_bmp" PROPERTIES
    LABELS "gpu"
    SKIP_RETURN_CODE 125)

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

    # N8 workshop_route_cycle gate of record: demo1 auto-routed by the NATIVE workshop
    # (syncToGraph + routeSync + writeback), spec-gated against the WEB-generated golden case
    # (--check-route-spec, [F] tolerances) and result-gated against the web expected under
    # the Gate C1 cycle tolerances incl. the lineDrops ±0.1% comparator (--check-golden).
    add_test(NAME "cryostudio::workshop_route_cycle"
             COMMAND cryostudio --load-demo r290-chiller-1kw --auto-route --run-cycle
                     --check-route-spec "${CRYO_VALIDATION_DIR}/golden/cases/demo1-workshop-routed.json"
                     --dump-results-json "${CMAKE_CURRENT_BINARY_DIR}/ws_route_cycle_out.json"
                     --check-golden "${CRYO_VALIDATION_DIR}/golden/expected/wasm-cpu/demo1-workshop-routed.json")
    set_tests_properties("cryostudio::workshop_route_cycle" PROPERTIES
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

    # App-side GPU wiring gate: the SAME plate-async byte compare with --plate-backend gpu.
    # ONE GPU backend is shared by the sync solve and the SolverThread async solve (injected —
    # single Vulkan context), so async==sync stays a same-engine byte compare (GPU reruns are
    # byte-deterministic per gpu::cg_determinism). No shaderFloat64 device ⇒ the exe exits 125
    # and ctest SKIPs — a degraded CPU-vs-CPU pass must never let the gpu report claim GPU
    # coverage (run-gpu-gates.ps1 maps skips honestly). gpu-labeled so CI (-LE gpu) skips it.
    add_test(NAME "gpu::plate_async_gpu"
             COMMAND cryostudio --open "${CRYO_VALIDATION_DIR}/designs/plate-e1-sample-r134a.design.json"
                     --plate-use-sample --run-plate --plate-async --plate-backend gpu)
    set_tests_properties("gpu::plate_async_gpu" PROPERTIES
      LABELS "app;gpu;coolprop"
      SKIP_RETURN_CODE 125
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
  endif()
endif()
