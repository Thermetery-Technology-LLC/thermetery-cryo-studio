# Cryo Studio native application: headless validation commands plus the GLFW/Vulkan/ImGui UI.
# `--frames N` renders N frames then exits 0 (window-lifecycle verification path).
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
  build_info.cpp
  builder_layout_cli.cpp
  cli_options.cpp
  crash_handler.cpp
  credits.cpp
  document_session.cpp
  cycle_cli.cpp
  headless_app_source.cpp
  headless_dispatch.cpp
  headless_runner.cpp
  legacy_plate_cli.cpp
  plate_import.cpp
  plate_cli_json.cpp
  plate_e2e_cli.cpp
  export_stamp.cpp
  export_tables.cpp
  export_field_vtk.cpp
  png_write.cpp
  export_write.cpp   # E17 1C.7: the atomic write of every export file
  submission_fingerprint.cpp
  run_fingerprint.cpp
  run_history_session.cpp
  run_progress.cpp   # E19 run window: the measured fraction of a conduction solve
  transient_cli.cpp
  transient_pool_context.cpp
  slhx_check_cli.cpp
  coolant_table_cli.cpp
  plate_visualization.cpp
  plate_surface_scene.cpp
  plate_preview_benchmark.cpp
  gpu_window.cpp
  field_texture.cpp
  solver_thread.cpp
  render3d.cpp
  save_roundtrip_cli.cpp
  win32_dialog.cpp
  ui/top_bar.cpp
  ui/export_menu_model.cpp
  ui/status_bar.cpp
  ui/run_window_model.cpp   # E19 run window: texts, bar rules, tracker (ImGui-free)
  ui/run_window.cpp         # E19 run window: the ImGui modal
  ui/results_view.cpp
  ui/run_history_panel.cpp
  ui/run_history_panel_model.cpp
  ui/sweep_panel.cpp
  ui/sweep_panel_model.cpp
  ui/ph_diagram.cpp
  ui/builder/part_icons.cpp
  ui/builder/builder_view_model.cpp
  ui/builder/builder_canvas.cpp
  ui/builder/builder_palette.cpp
  ui/builder/inspector.cpp
  ui/platelab/number_field_model.cpp
  ui/platelab/plate_panel_model.cpp
  ui/platelab/results_panel_model.cpp
  ui/platelab/plate_lab_view_model.cpp
  ui/platelab/plate_panel_widgets.cpp
  ui/platelab/plate_model_tree.cpp
  ui/platelab/geometry_panel.cpp
  ui/platelab/controls_panel.cpp
  ui/platelab/results_panel.cpp
  ui/platelab/loadmap_editor.cpp
  ui/platelab/plate_viewport_model.cpp
  ui/platelab/plate_viewport.cpp
  ui/platelab/plate_camera_controls.cpp
  ui/platelab/die_handle_model.cpp
  ui/platelab/die_handle_overlay.cpp
  ui/platelab/plate_frame_selection.cpp
  ui/platelab/viewport_edit_model.cpp
  ui/platelab/ruler_model.cpp
  ui/platelab/ruler_overlay.cpp
  ui/platelab/viewport_image_draw.cpp
  ui/platelab/slice_heightfield.cpp
  ui/platelab/streamlines.cpp
  ui/platelab/cad_plan.cpp
  ui/platelab/port_placement_model.cpp
  ui/transient/transient_view_model.cpp
  ui/transient/transient_results_model.cpp
  ui/transient/tj_chart_model.cpp
  ui/transient/profile_editor.cpp
  ui/transient/transient_panel.cpp
  ui/transient/tj_chart.cpp
  ui/transient/transient_scrubber.cpp
  ui/transient/transient_results.cpp
  ui/transient/transient_view.cpp
  ui/ui_font.cpp
  ui/view_registry.cpp
  ui/help_links.cpp
  ui/workshop/tube_inspector_model.cpp
  ui/workshop/workshop_panel_widgets.cpp
  ui/workshop/tube_inspector.cpp
  ui/workshop/workshop_view.cpp
  workshop_renderer.cpp
  vk_buffers.cpp
  workshop_cli.cpp
  workshop_command.cpp
  sweep_runner.cpp
  sweep_cli.cpp
  window_async_controller.cpp
  window_frame_renderer.cpp
  window_startup.cpp
  window_staging.cpp
  window_view_transition.cpp
  window_app.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/generated/font_data.cpp")

# E13/P2 (WP-A0): lane files, EXISTS-guarded so each lane drops files without editing this list
# (the libs/app skeleton idiom). loop_panel_model is ImGui-free (its own ctest below).
foreach(_p2 ui/platelab/loop_panel_model.cpp ui/platelab/loop_panel.cpp
            ui/platelab/coolant_fluid_editor_model.cpp
            ui/platelab/pick3d_model.cpp ui/platelab/region_editor_model.cpp)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_p2}")
    target_sources(cryostudio PRIVATE "${_p2}")
  endif()
endforeach()
# E14/M6: region_editor_model.cpp asks cryo_conduction's own findLoadedCellsOnFace (faces.hpp, a
# PRIVATE src header; the symbols come through libcryo_plate) which cells a load charges. Scoped to
# that one source, so no other app file sees the conduction internals; the region_editor_model
# ctest compiles the same source in this directory and inherits the property.
set_source_files_properties(ui/platelab/region_editor_model.cpp PROPERTIES
  INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/libs/conduction/src")

# TEMPORARY WP-B link stub — deleted at the WP-A merge (delete plate_loop_stub.cpp; this guard
# then skips itself and nothing else needs editing).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plate_loop_stub.cpp")
  target_sources(cryostudio PRIVATE plate_loop_stub.cpp)
endif()

# E17 1C.1 (D-E17-7): the compiled build identity. native/CMakeLists.txt computes CRYO_GIT_SHA and
# the CRYO_APP_VERSION cache variable before this directory; they are defined on build_info.cpp
# only (a source property of this directory), so every target here that compiles it — cryostudio
# and the export_stamp test — gets the same identity without recompiling the rest of the app
# when the commit changes.
set_source_files_properties(build_info.cpp PROPERTIES COMPILE_DEFINITIONS
  "CRYO_APP_VERSION=\"${CRYO_APP_VERSION}\";CRYO_GIT_SHA=\"${CRYO_GIT_SHA}\"")

# Win32 native file dialogs (IFileOpenDialog / IFileSaveDialog) need the COM + shell libraries.
if(WIN32)
  target_link_libraries(cryostudio PRIVATE ole32 uuid shell32 winmm)  # winmm: --plate-cancel-probe's 1 ms timer
endif()
target_include_directories(cryostudio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
# The generated font_data.cpp lives in the binary dir but includes the source-dir font_data.hpp.
target_include_directories(cryostudio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# json_adapters.hpp / design_file.hpp live in cryo_core's PRIVATE src dir (symbols compiled into
# libcryo_core.a; reached via this include path, exactly how the app/cycle tests reach them).
target_include_directories(cryostudio PRIVATE "${CMAKE_SOURCE_DIR}/libs/core/src")
# E7ε: bath_fluids.hpp (bathPressureFloorVerdict/label/floor — the pressure-floor advisory single
# source) lives in cryo_plate's PRIVATE src dir; symbols are compiled into libcryo_plate.a and
# reached via this include path (the same idiom as cryo_core/src above; no solver code is edited).
target_include_directories(cryostudio PRIVATE "${CMAKE_SOURCE_DIR}/libs/plate/src")

# imgui PUBLIC-links glfw + volk + cryo_vulkan_headers, and carries the
# IMGUI_IMPL_VULKAN_USE_VOLK + VK_NO_PROTOTYPES compile defs. Linking it transitively brings
# the windowing + Vulkan stack; we name glfw/volk/cryo_vulkan_headers explicitly for clarity.
target_link_libraries(cryostudio PRIVATE
  imgui
  glfw
  volk
  cryo_vulkan_headers
  cryo_plate   # simulatePlate + viz helpers (COOLPROP-free E0/E1; brings cryo_conduction/core/cycle)
  cryo_coolant # E15/M0: the CoolProp-free coolant registry + custom/library tables (selector, --check-coolant-table)
  cryo_app)    # N5.1: AppState + demos + compile (graph→SystemSpec); COOLPROP-free, ctest-able

# E1 in the app: when CoolProp is built, link the props lane so the app can build a saturation
# table (buildSatTable) for channels-enabled designs and run the coupled solve. Off by default —
# the app stays COOLPROP-free and rejects E1 designs with a clear message. cryo_cycle (solveSystem
# for the N5.1 headless cycle) arrives transitively via cryo_plate's PUBLIC link.
if(CRYO_BUILD_COOLPROP)
  target_link_libraries(cryostudio PRIVATE cryo_props)
  # v0.5 (D-V5-1): the coupled solve-for-power module (SolverThread doCoupled + the CLI
  # --plate-coupled path) re-solves the cycle at each candidate load, so it needs the CoolProp
  # lane. cryo_coupled PUBLIC-links cryo_cycle + cryo_plate + cryo_props.
  target_link_libraries(cryostudio PRIVATE cryo_coupled)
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

# E17 1C.6: the vendored stb_image_write (png_write.cpp is its one implementation unit). A SYSTEM
# include directory keeps the vendored header's warnings out of the strict set below (the
# cryo_props idiom for CoolProp's headers); png_write.cpp's own code stays under -Werror.
target_include_directories(cryostudio SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/stb")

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
  # Explicitly invoked eta measurement harness; never a timed correctness ctest.
  add_executable(cryostudio_e16_benchmark tests/e16_benchmark.cpp plate_cli_json.cpp)
  target_include_directories(cryostudio_e16_benchmark PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_e16_benchmark PRIVATE cryo_app cryo_plate)
  if(WIN32)
    target_link_libraries(cryostudio_e16_benchmark PRIVATE psapi)
  endif()
  cryo_target_warnings(cryostudio_e16_benchmark)
  cryo_fp_strict(cryostudio_e16_benchmark)

  # The argv contract is independent of the Vulkan shell. Keep every composable validation flag
  # directly testable so adding another headless mode does not grow an unverified shell contract.
  add_executable(cryostudio_cli_options_test
    tests/cli_options_test.cpp
    cli_options.cpp)
  target_include_directories(cryostudio_cli_options_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  cryo_target_warnings(cryostudio_cli_options_test)
  cryo_fp_strict(cryostudio_cli_options_test)
  add_test(NAME "cryostudio::cli_options" COMMAND cryostudio_cli_options_test)
  set_tests_properties("cryostudio::cli_options" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_headless_dispatch_test
    tests/headless_dispatch_test.cpp
    headless_dispatch.cpp)
  target_include_directories(cryostudio_headless_dispatch_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  cryo_target_warnings(cryostudio_headless_dispatch_test)
  cryo_fp_strict(cryostudio_headless_dispatch_test)
  add_test(NAME "cryostudio::headless_dispatch" COMMAND cryostudio_headless_dispatch_test)
  set_tests_properties("cryostudio::headless_dispatch" PROPERTIES LABELS "cpu;app")

  add_test(NAME "cryostudio::headless_dispatch_e2e"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DINVALID_DESIGN=${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt"
                   "-DUNUSED_OUT=${CMAKE_CURRENT_BINARY_DIR}/dispatch_unused.json"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/headless_dispatch_e2e.cmake")
  set_tests_properties("cryostudio::headless_dispatch_e2e" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_headless_app_source_test
    tests/headless_app_source_test.cpp
    headless_app_source.cpp)
  target_include_directories(cryostudio_headless_app_source_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_headless_app_source_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_headless_app_source_test)
  cryo_fp_strict(cryostudio_headless_app_source_test)
  add_test(NAME "cryostudio::headless_app_source" COMMAND cryostudio_headless_app_source_test)
  set_tests_properties("cryostudio::headless_app_source" PROPERTIES LABELS "cpu;app")

  add_test(NAME "cryostudio::legacy_plate_cli"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}"
                   "-DTRANSFORMED_DESIGN=${CRYO_VALIDATION_DIR}/designs/cpu-evap-import.design.json"
                   "-DTRANSFORMED_MESH=${CRYO_VALIDATION_DIR}/meshes/cpu-evap.stl"
                   # D-E14-19 (Q1): a design with an explicit identity meshImport block ("-z"/
                   # false/[]) vs the byte-identical design with that block removed entirely (no
                   # stored meshImport -- a "fresh" landing). Native-owned fixtures (a small
                   # hand-authored box STL, not the fail-closed golden ledger) so this gate does
                   # not depend on CRYO_VALIDATION_DIR contents.
                   "-DIDENTITY_IMPORT_DESIGN=${CMAKE_CURRENT_SOURCE_DIR}/../../tests/fixtures/modules/legacy_cli/fresh-import-identity.design.json"
                   "-DFRESH_IMPORT_DESIGN=${CMAKE_CURRENT_SOURCE_DIR}/../../tests/fixtures/modules/legacy_cli/fresh-import-no-meshimport.design.json"
                   "-DBOX_PLATE_MESH=${CMAKE_CURRENT_SOURCE_DIR}/../../tests/fixtures/modules/legacy_cli/box-plate.stl"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/legacy_plate_cli_e2e.cmake")
  set_tests_properties("cryostudio::legacy_plate_cli" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_visualization_test
    tests/plate_visualization_test.cpp
    plate_visualization.cpp)
  target_include_directories(cryostudio_plate_visualization_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_plate_visualization_test PRIVATE cryo_plate cryo_app)
  cryo_target_warnings(cryostudio_plate_visualization_test)
  cryo_fp_strict(cryostudio_plate_visualization_test)
  add_test(NAME "cryostudio::plate_visualization" COMMAND cryostudio_plate_visualization_test)
  set_tests_properties("cryostudio::plate_visualization" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_viewport_model_test
    tests/plate_viewport_model_test.cpp
    ui/platelab/plate_viewport_model.cpp)
  target_include_directories(cryostudio_plate_viewport_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  # cryo/types.hpp (TriangleMesh) — the render key moved into the model layer (P2 viz MAJOR-1).
  target_link_libraries(cryostudio_plate_viewport_model_test PRIVATE cryo_core cryo_app)
  cryo_target_warnings(cryostudio_plate_viewport_model_test)
  cryo_fp_strict(cryostudio_plate_viewport_model_test)
  add_test(NAME "cryostudio::plate_viewport_model" COMMAND cryostudio_plate_viewport_model_test)
  set_tests_properties("cryostudio::plate_viewport_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_frame_selection_test
    tests/plate_frame_selection_test.cpp
    ui/platelab/plate_frame_selection.cpp
    ui/platelab/die_handle_model.cpp
    ui/platelab/viewport_edit_model.cpp)
  target_include_directories(cryostudio_plate_frame_selection_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_plate_frame_selection_test PRIVATE cryo_plate cryo_app)
  cryo_target_warnings(cryostudio_plate_frame_selection_test)
  cryo_fp_strict(cryostudio_plate_frame_selection_test)
  add_test(NAME "cryostudio::plate_frame_selection" COMMAND cryostudio_plate_frame_selection_test)
  set_tests_properties("cryostudio::plate_frame_selection" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_camera_controls_test
    tests/plate_camera_controls_test.cpp ui/platelab/plate_camera_controls.cpp
    ui/platelab/plate_viewport_model.cpp render3d.cpp)
  target_include_directories(cryostudio_plate_camera_controls_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_plate_camera_controls_test PRIVATE cryo_app cryo_plate imgui)
  cryo_target_warnings(cryostudio_plate_camera_controls_test)
  cryo_fp_strict(cryostudio_plate_camera_controls_test)
  add_test(NAME "cryostudio::plate_camera_controls" COMMAND cryostudio_plate_camera_controls_test)
  set_tests_properties("cryostudio::plate_camera_controls" PROPERTIES LABELS "cpu;app")

  # D-V4-9 mechanism guard (0.4.2 review MINOR-1): the nearest-sampler AddCallback pair probed on
  # a real context-free ImDrawList — links imgui core (no device, no window, no backend init).
  add_executable(cryostudio_viewport_image_draw_test
    tests/viewport_image_draw_test.cpp
    ui/platelab/viewport_image_draw.cpp)
  target_include_directories(cryostudio_viewport_image_draw_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  # cryo_core for cryo/types.hpp via plate_viewport_model.hpp (ViewportSampler); imgui for
  # ImDrawList/ImDrawListSharedData.
  target_link_libraries(cryostudio_viewport_image_draw_test PRIVATE cryo_core cryo_app imgui)
  cryo_target_warnings(cryostudio_viewport_image_draw_test)
  cryo_fp_strict(cryostudio_viewport_image_draw_test)
  add_test(NAME "cryostudio::viewport_image_draw" COMMAND cryostudio_viewport_image_draw_test)
  set_tests_properties("cryostudio::viewport_image_draw" PROPERTIES LABELS "cpu;app")

  # Section heightfield (native-only 3D relief of the 2D section): the pure mesh math — stride /
  # downsampling, height + color normalization, vertex placement, camera framing, NaN void
  # exclusion — plus a raster smoke gate on the shared render3d projection. Links cryo_plate for
  # viz::tempColor + PlateSimResult, exactly like render3d_test; no ImGui, no window.
  add_executable(cryostudio_slice_heightfield_test
    tests/slice_heightfield_test.cpp
    ui/platelab/slice_heightfield.cpp
    ui/platelab/plate_viewport_model.cpp
    render3d.cpp)
  target_include_directories(cryostudio_slice_heightfield_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_slice_heightfield_test PRIVATE cryo_plate cryo_app)
  cryo_target_warnings(cryostudio_slice_heightfield_test)
  cryo_fp_strict(cryostudio_slice_heightfield_test)
  add_test(NAME "cryostudio::slice_heightfield" COMMAND cryostudio_slice_heightfield_test)
  set_tests_properties("cryostudio::slice_heightfield" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_streamlines_test
    tests/streamlines_test.cpp
    ui/platelab/streamlines.cpp)
  target_include_directories(cryostudio_streamlines_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  # cryo/types.hpp via plate_viewport_model.hpp (PlateSliceData) — pure module, no cryo symbols used.
  target_link_libraries(cryostudio_streamlines_test PRIVATE cryo_core cryo_app)
  cryo_target_warnings(cryostudio_streamlines_test)
  cryo_fp_strict(cryostudio_streamlines_test)
  add_test(NAME "cryostudio::streamlines" COMMAND cryostudio_streamlines_test)
  set_tests_properties("cryostudio::streamlines" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_surface_scene_test
    tests/plate_surface_scene_test.cpp plate_surface_scene.cpp render3d.cpp
    ui/platelab/slice_heightfield.cpp ui/platelab/plate_viewport_model.cpp)
  target_include_directories(cryostudio_plate_surface_scene_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_plate_surface_scene_test PRIVATE cryo_plate cryo_app)
  cryo_target_warnings(cryostudio_plate_surface_scene_test)
  cryo_fp_strict(cryostudio_plate_surface_scene_test)
  add_test(NAME "cryostudio::plate_surface_scene" COMMAND cryostudio_plate_surface_scene_test)
  set_tests_properties("cryostudio::plate_surface_scene" PROPERTIES LABELS "cpu;app")

  add_test(NAME "gpu::plate_surface_renderer" COMMAND cryostudio --surface-smoke)
  set_tests_properties("gpu::plate_surface_renderer" PROPERTIES LABELS "gpu;app" SKIP_RETURN_CODE 125)
  add_test(NAME "gpu::plate_preview_residency" COMMAND cryostudio --plate-preview-benchmark)
  set_tests_properties("gpu::plate_preview_residency" PROPERTIES LABELS "gpu;app" SKIP_RETURN_CODE 125 TIMEOUT 180)

  # Section-slice + streamlines exact-value gate (section-slice review math MINOR-3 / ui MINOR-2):
  # rebuilds the grid of the native-owned reference native/tests/fixtures/sliceStreamlines.json
  # and exact-compares every extracted slice value, world coordinate, range, and streamline
  # vertex. The numbers were first generated from the web modules; E17 W2 copied the file from
  # the frozen web fixture on 2026-11-24, and a deliberate change to the native slice or
  # streamline mathematics re-baselines the native copy. Nothing here reads src/. The ctest
  # keeps its historical name.
  add_executable(cryostudio_slice_streamlines_parity_test
    tests/slice_streamlines_parity_test.cpp
    ui/platelab/plate_viewport_model.cpp
    ui/platelab/streamlines.cpp)
  target_include_directories(cryostudio_slice_streamlines_parity_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_slice_streamlines_parity_test PRIVATE cryo_core cryo_app nlohmann_json)
  cryo_target_warnings(cryostudio_slice_streamlines_parity_test)
  cryo_fp_strict(cryostudio_slice_streamlines_parity_test)
  add_test(NAME "cryostudio::slice_streamlines_parity"
           COMMAND cryostudio_slice_streamlines_parity_test)
  set_tests_properties("cryostudio::slice_streamlines_parity" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_SLICE_PARITY_FIXTURE=${CRYO_NATIVE_FIXTURES_DIR}/sliceStreamlines.json")

  # E7ζ Plate-Lab CAD viz: buildCadPlan selection parity + the shared orbit camera (below-plate
  # view) + the translucent CAD raster (pre-solve preview / post-solve overlay). Links cryo_plate
  # for viz::extractSurfaceVoxels + PlateSimResult; no ImGui/window.
  add_executable(cryostudio_render3d_test
    tests/render3d_test.cpp
    render3d.cpp
    ui/platelab/cad_plan.cpp)
  target_include_directories(cryostudio_render3d_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_render3d_test PRIVATE cryo_plate)
  cryo_target_warnings(cryostudio_render3d_test)
  cryo_fp_strict(cryostudio_render3d_test)
  add_test(NAME "cryostudio::render3d" COMMAND cryostudio_render3d_test)
  set_tests_properties("cryostudio::render3d" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_ruler_model_test
    tests/ruler_model_test.cpp ui/platelab/ruler_model.cpp)
  target_include_directories(cryostudio_ruler_model_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  cryo_target_warnings(cryostudio_ruler_model_test)
  cryo_fp_strict(cryostudio_ruler_model_test)
  add_test(NAME "cryostudio::ruler_model" COMMAND cryostudio_ruler_model_test)
  set_tests_properties("cryostudio::ruler_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_die_handle_model_test
    tests/die_handle_model_test.cpp ui/platelab/die_handle_model.cpp)
  target_include_directories(cryostudio_die_handle_model_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_die_handle_model_test PRIVATE cryo_plate)
  cryo_target_warnings(cryostudio_die_handle_model_test)
  cryo_fp_strict(cryostudio_die_handle_model_test)
  add_test(NAME "cryostudio::die_handle_model" COMMAND cryostudio_die_handle_model_test)
  set_tests_properties("cryostudio::die_handle_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_die_handle_overlay_test
    tests/die_handle_overlay_test.cpp ui/platelab/die_handle_overlay.cpp
    ui/platelab/die_handle_model.cpp render3d.cpp)
  target_include_directories(cryostudio_die_handle_overlay_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_die_handle_overlay_test PRIVATE cryo_plate cryo_app imgui)
  cryo_target_warnings(cryostudio_die_handle_overlay_test)
  cryo_fp_strict(cryostudio_die_handle_overlay_test)
  add_test(NAME "cryostudio::die_handle_overlay" COMMAND cryostudio_die_handle_overlay_test)
  set_tests_properties("cryostudio::die_handle_overlay" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_viewport_edit_model_test
    tests/viewport_edit_model_test.cpp ui/platelab/viewport_edit_model.cpp ui/platelab/die_handle_model.cpp)
  target_include_directories(cryostudio_viewport_edit_model_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_viewport_edit_model_test PRIVATE cryo_plate)
  cryo_target_warnings(cryostudio_viewport_edit_model_test)
  cryo_fp_strict(cryostudio_viewport_edit_model_test)
  add_test(NAME "cryostudio::viewport_edit_model" COMMAND cryostudio_viewport_edit_model_test)
  set_tests_properties("cryostudio::viewport_edit_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_import_test tests/plate_import_test.cpp plate_import.cpp export_write.cpp)
  target_include_directories(cryostudio_plate_import_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_plate_import_test PRIVATE cryo_app cryo_plate cryo_test_support nlohmann_json)
  cryo_target_warnings(cryostudio_plate_import_test)
  cryo_fp_strict(cryostudio_plate_import_test)
  add_test(NAME "cryostudio::plate_import" COMMAND cryostudio_plate_import_test)
  set_tests_properties("cryostudio::plate_import" PROPERTIES LABELS "cpu;app")

  # E14/M5: the pre-solve 3-D pick model (ray-triangle over CadSurfaceRef, owner attribution, the
  # plate-local u/v readout, the z-cutoff refusal). ImGui-free; links cryo_plate for the STL
  # parser the hover-budget measurement needs and cryo_app for the shared fmtMm formatter.
  # EXISTS-guarded (the WP-A0 slot idiom) so the lane drops files without breaking a bisect.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/pick3d_model_test.cpp")
    add_executable(cryostudio_pick3d_model_test
      tests/pick3d_model_test.cpp
      ui/platelab/pick3d_model.cpp
      ui/platelab/cad_plan.cpp
      render3d.cpp)
    target_include_directories(cryostudio_pick3d_model_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(cryostudio_pick3d_model_test PRIVATE cryo_plate cryo_app)
    cryo_target_warnings(cryostudio_pick3d_model_test)
    cryo_fp_strict(cryostudio_pick3d_model_test)
    add_test(NAME "cryostudio::pick3d_model" COMMAND cryostudio_pick3d_model_test)
    set_tests_properties("cryostudio::pick3d_model" PROPERTIES
      LABELS "cpu;app"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
  endif()

  add_executable(cryostudio_number_field_model_test
    tests/number_field_model_test.cpp
    ui/platelab/number_field_model.cpp)

  # results_panel_model + plate_panel_model: the placement-row "See:" codes are matched against
  # the real engine's message text (testRealEnginePlacementRows), so the presenter runs here.
  add_executable(cryostudio_region_editor_model_test
    tests/region_editor_model_test.cpp ui/platelab/region_editor_model.cpp
    ui/platelab/pick3d_model.cpp ui/platelab/cad_plan.cpp render3d.cpp
    ui/platelab/results_panel_model.cpp ui/platelab/plate_panel_model.cpp)
  target_include_directories(cryostudio_region_editor_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/plate/src")
  target_link_libraries(cryostudio_region_editor_model_test PRIVATE cryo_plate cryo_app cryo_coolant)  # E15/M0: plate_panel_model.cpp → coolantLibrary()
  cryo_target_warnings(cryostudio_region_editor_model_test)
  cryo_fp_strict(cryostudio_region_editor_model_test)
  add_test(NAME "cryostudio::region_editor_model" COMMAND cryostudio_region_editor_model_test)
  set_tests_properties("cryostudio::region_editor_model" PROPERTIES LABELS "cpu;app")

  # E18 2B: the port tools' model (refusals, commit, the store write through the document
  # transaction, the wireframe). ImGui-free; the CAD plan and pick sources come along so the IHS
  # and probe cases run through the real pick, and cryo_plate supplies generateWaterblockMesh.
  add_executable(cryostudio_port_placement_model_test
    tests/port_placement_model_test.cpp ui/platelab/port_placement_model.cpp
    ui/platelab/region_editor_model.cpp ui/platelab/pick3d_model.cpp ui/platelab/cad_plan.cpp
    render3d.cpp)
  target_include_directories(cryostudio_port_placement_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/plate/src")
  target_link_libraries(cryostudio_port_placement_model_test PRIVATE cryo_plate cryo_app)
  cryo_target_warnings(cryostudio_port_placement_model_test)
  cryo_fp_strict(cryostudio_port_placement_model_test)
  add_test(NAME "cryostudio::port_placement_model" COMMAND cryostudio_port_placement_model_test)
  set_tests_properties("cryostudio::port_placement_model" PROPERTIES LABELS "cpu;app")

  target_include_directories(cryostudio_number_field_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_number_field_model_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_number_field_model_test)
  cryo_fp_strict(cryostudio_number_field_model_test)
  add_test(NAME "cryostudio::number_field_model" COMMAND cryostudio_number_field_model_test)
  set_tests_properties("cryostudio::number_field_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_panel_model_test
    tests/plate_panel_model_test.cpp
    ui/platelab/plate_panel_model.cpp)
  target_include_directories(cryostudio_plate_panel_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/plate/src")
  target_link_libraries(cryostudio_plate_panel_model_test PRIVATE cryo_app cryo_plate cryo_coolant)
  cryo_target_warnings(cryostudio_plate_panel_model_test)
  cryo_fp_strict(cryostudio_plate_panel_model_test)
  add_test(NAME "cryostudio::plate_panel_model" COMMAND cryostudio_plate_panel_model_test)
  set_tests_properties("cryostudio::plate_panel_model" PROPERTIES LABELS "cpu;app")

  # E13/P2 (D-E13-17, WP-D): the Loop card's pure model (topology label, inlet readout, cost
  # note, results presentation) — ImGui-free, links cryo_app only. EXISTS-guarded (WP-A0 slot).
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/loop_panel_model_test.cpp")
    # E18 2F.6: presentEvaporatorApplyStatus reuses presentPlateApplyStatus for a refusal, so the
    # results presenter (and the plate_panel_model it single-sources its bath title from, with
    # cryo_plate and libs/plate/src, the results_panel_model_test link line) is linked here too.
    add_executable(cryostudio_loop_panel_model_test
      tests/loop_panel_model_test.cpp
      ui/platelab/loop_panel_model.cpp
      # E18 2F.8: loopFieldShownText formats with the plate field's formatNumberFieldValue.
      ui/platelab/number_field_model.cpp
      ui/platelab/results_panel_model.cpp
      ui/platelab/plate_panel_model.cpp)
    # E18 2F.2: the chiller-loop panel adds cryo_coolant (coolantLibrary(), CoolProp-free) and
    # cryo_core's private src headers (coolant_fluid_json / secondary_loop_json: the setters
    # refuse a value the design-file parser would drop; test 6 reads the CLI fixture).
    target_include_directories(cryostudio_loop_panel_model_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/core/src"
      "${CMAKE_SOURCE_DIR}/libs/plate/src")
    target_link_libraries(cryostudio_loop_panel_model_test PRIVATE cryo_plate cryo_app cryo_coolant)
    target_compile_definitions(cryostudio_loop_panel_model_test PRIVATE
      "CRYO_LOOP_SETPOINT_FIXTURE=\"${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-loop-secondary-setpoint.design.json\"")
    cryo_target_warnings(cryostudio_loop_panel_model_test)
    cryo_fp_strict(cryostudio_loop_panel_model_test)
    add_test(NAME "cryostudio::loop_panel_model" COMMAND cryostudio_loop_panel_model_test)
    set_tests_properties("cryostudio::loop_panel_model" PROPERTIES LABELS "cpu;app")
  endif()

  # E18 2F.4 (spec 2F, acceptance test 7): the custom-fluid editor's pure model (draft, verdict,
  # ceiling, commit). CoolProp-free: cryo_coolant's buildCustomCoolantTable/customCoolantCeiling
  # and cryo_core's private coolant_fluid_json.hpp (header-only). EXISTS-guarded (WP-A0 slot).
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/coolant_fluid_editor_model_test.cpp")
    add_executable(cryostudio_coolant_fluid_editor_model_test
      tests/coolant_fluid_editor_model_test.cpp
      ui/platelab/coolant_fluid_editor_model.cpp)
    target_include_directories(cryostudio_coolant_fluid_editor_model_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/core/src")
    target_link_libraries(cryostudio_coolant_fluid_editor_model_test PRIVATE cryo_app cryo_coolant)
    target_compile_definitions(cryostudio_coolant_fluid_editor_model_test PRIVATE
      "CRYO_COOLANT_CUSTOM_CONST_FIXTURE=\"${CMAKE_SOURCE_DIR}/tests/fixtures/coolant-custom-const.fluid.json\"")
    cryo_target_warnings(cryostudio_coolant_fluid_editor_model_test)
    cryo_fp_strict(cryostudio_coolant_fluid_editor_model_test)
    add_test(NAME "cryostudio::coolant_fluid_editor_model"
             COMMAND cryostudio_coolant_fluid_editor_model_test)
    set_tests_properties("cryostudio::coolant_fluid_editor_model" PROPERTIES LABELS "cpu;app")
  endif()

  add_executable(cryostudio_results_panel_model_test
    tests/results_panel_model_test.cpp
    ui/platelab/results_panel_model.cpp
    # E7ε: the bath result title single-sources from bathSelectionLabel (plate_panel_model), which
    # also pulls the bath_fluids.hpp floor helpers — hence the plate/src include below.
    ui/platelab/plate_panel_model.cpp)
  target_include_directories(cryostudio_results_panel_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/plate/src")
  # cryo_plate for the public cryo/plate/bath_outputs.hpp CHF tone constants (ui F1). Header-only,
  # but the include dir arrives with the link (cryo_app PRIVATE-links cryo_plate, so it does not
  # propagate the include path to this consumer).
  target_link_libraries(cryostudio_results_panel_model_test PRIVATE cryo_app cryo_plate cryo_coolant)  # E15/M0: plate_panel_model.cpp → coolantLibrary()
  cryo_target_warnings(cryostudio_results_panel_model_test)
  cryo_fp_strict(cryostudio_results_panel_model_test)
  add_test(NAME "cryostudio::results_panel_model" COMMAND cryostudio_results_panel_model_test)
  set_tests_properties("cryostudio::results_panel_model" PROPERTIES LABELS "cpu;app")

  # E7δ design presets: void-classification invariant + seeding + the dry-ice natural-convection
  # solve. Links cryo_plate for voxelize/classifyVoidsSealed/simulatePlate (COOLPROP-free).
  add_executable(cryostudio_design_presets_test
    tests/design_presets_test.cpp)
  target_include_directories(cryostudio_design_presets_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/tests/support")
  target_link_libraries(cryostudio_design_presets_test PRIVATE cryo_app cryo_plate cryo_test_support)
  cryo_target_warnings(cryostudio_design_presets_test)
  cryo_fp_strict(cryostudio_design_presets_test)
  add_test(NAME "cryostudio::design_presets" COMMAND cryostudio_design_presets_test)
  set_tests_properties("cryostudio::design_presets" PROPERTIES LABELS "cpu;app;plate")

  add_executable(cryostudio_plate_lab_view_model_test
    tests/plate_lab_view_model_test.cpp
    ui/platelab/plate_lab_view_model.cpp)
  target_include_directories(cryostudio_plate_lab_view_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_plate_lab_view_model_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_plate_lab_view_model_test)
  cryo_fp_strict(cryostudio_plate_lab_view_model_test)
  add_test(NAME "cryostudio::plate_lab_view_model" COMMAND cryostudio_plate_lab_view_model_test)
  set_tests_properties("cryostudio::plate_lab_view_model" PROPERTIES LABELS "cpu;app")

  # E9/α native-only transient UI view-models (D-E9-13 view-model ctests): PWL table invariants,
  # preset compile parameters, spec clamp/gate/estimate, scrubber step→keyframe resolution;
  # results-section formatting; Tj-chart bounds/ticks/peak. cryo_app carries cryo/types.hpp
  # (via plate_viewport_model.hpp) + cryo/app/units.hpp.
  add_executable(cryostudio_transient_view_model_test
    tests/transient_view_model_test.cpp
    ui/transient/transient_view_model.cpp)
  target_include_directories(cryostudio_transient_view_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_transient_view_model_test PRIVATE cryo_app cryo_plate)  # E19: hostMemoryStageARefusal
  cryo_target_warnings(cryostudio_transient_view_model_test)
  cryo_fp_strict(cryostudio_transient_view_model_test)
  add_test(NAME "cryostudio::transient_view_model" COMMAND cryostudio_transient_view_model_test)
  set_tests_properties("cryostudio::transient_view_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_transient_results_model_test
    tests/transient_results_model_test.cpp
    ui/transient/transient_results_model.cpp)
  target_include_directories(cryostudio_transient_results_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_transient_results_model_test PRIVATE cryo_app cryo_plate)  # E17 1C.2: transientCsvColumns reads TransientResult
  cryo_target_warnings(cryostudio_transient_results_model_test)
  cryo_fp_strict(cryostudio_transient_results_model_test)
  add_test(NAME "cryostudio::transient_results_model" COMMAND cryostudio_transient_results_model_test)
  set_tests_properties("cryostudio::transient_results_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_tj_chart_model_test
    tests/tj_chart_model_test.cpp
    ui/transient/tj_chart_model.cpp)
  target_include_directories(cryostudio_tj_chart_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_tj_chart_model_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_tj_chart_model_test)
  cryo_fp_strict(cryostudio_tj_chart_model_test)
  add_test(NAME "cryostudio::tj_chart_model" COMMAND cryostudio_tj_chart_model_test)
  set_tests_properties("cryostudio::tj_chart_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_builder_view_model_test
    tests/builder_view_model_test.cpp
    ui/builder/builder_view_model.cpp)
  target_include_directories(cryostudio_builder_view_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_builder_view_model_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_builder_view_model_test)
  cryo_fp_strict(cryostudio_builder_view_model_test)
  add_test(NAME "cryostudio::builder_view_model" COMMAND cryostudio_builder_view_model_test)
  set_tests_properties("cryostudio::builder_view_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_workshop_view_state_test
    tests/workshop_view_state_test.cpp)
  target_include_directories(cryostudio_workshop_view_state_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  cryo_target_warnings(cryostudio_workshop_view_state_test)
  cryo_fp_strict(cryostudio_workshop_view_state_test)
  add_test(NAME "cryostudio::workshop_view_state" COMMAND cryostudio_workshop_view_state_test)
  set_tests_properties("cryostudio::workshop_view_state" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_tube_inspector_model_test
    tests/tube_inspector_model_test.cpp
    ui/workshop/tube_inspector_model.cpp)
  target_include_directories(cryostudio_tube_inspector_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_tube_inspector_model_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_tube_inspector_model_test)
  cryo_fp_strict(cryostudio_tube_inspector_model_test)
  add_test(NAME "cryostudio::tube_inspector_model" COMMAND cryostudio_tube_inspector_model_test)
  set_tests_properties("cryostudio::tube_inspector_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_window_run_policy_test
    tests/window_run_policy_test.cpp)
  target_include_directories(cryostudio_window_run_policy_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_window_run_policy_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_window_run_policy_test)
  cryo_fp_strict(cryostudio_window_run_policy_test)
  add_test(NAME "cryostudio::window_run_policy" COMMAND cryostudio_window_run_policy_test)
  set_tests_properties("cryostudio::window_run_policy" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_window_async_controller_test
    tests/window_async_controller_test.cpp
    window_async_controller.cpp
    sweep_runner.cpp             # E18 2E.5: the controller owns the live sweep
    export_stamp.cpp             # E18 2E.5: a sweep point keeps engineStamp(result), not the result
    build_info.cpp               # the identity definitions export_stamp.cpp calls
    submission_fingerprint.cpp   # E17 1C.1: the run ledger fingerprints at admission
    plate_cli_json.cpp)
  target_include_directories(cryostudio_window_async_controller_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_window_async_controller_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_window_async_controller_test)
  cryo_fp_strict(cryostudio_window_async_controller_test)
  add_test(NAME "cryostudio::window_async_controller"
           COMMAND cryostudio_window_async_controller_test)
  set_tests_properties("cryostudio::window_async_controller" PROPERTIES LABELS "cpu;app")

  # E18 2E.5 (spec 2E test 5): sweep patches equal the manual edit, applicability and spacing.
  # plate_cli_json for canonicalPlateInputJson, libs/core/src for to_json(SystemSpec),
  # export_stamp + build_info for the engineStamp a completed point keeps, and cryo_test_support
  # for the validation/designs fixtures.
  add_executable(cryostudio_sweep_runner_test
    tests/sweep_runner_test.cpp
    sweep_runner.cpp
    export_stamp.cpp
    build_info.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_sweep_runner_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_sweep_runner_test PRIVATE cryo_app cryo_plate
                        cryo_test_support nlohmann_json)
  cryo_target_warnings(cryostudio_sweep_runner_test)
  cryo_fp_strict(cryostudio_sweep_runner_test)
  add_test(NAME "cryostudio::sweep_runner" COMMAND cryostudio_sweep_runner_test)
  set_tests_properties("cryostudio::sweep_runner" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # E18 [F] ruling 38 (a) to (c): the headless sweep's poll bound, the --run-plate gate's three
  # conditions and the one verdict its per-point line and summary share (header-only pieces of
  # sweep_cli.hpp; no worker runs).
  add_executable(cryostudio_sweep_cli_test tests/sweep_cli_test.cpp)
  target_include_directories(cryostudio_sweep_cli_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_sweep_cli_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_sweep_cli_test)
  cryo_fp_strict(cryostudio_sweep_cli_test)
  add_test(NAME "cryostudio::sweep_cli" COMMAND cryostudio_sweep_cli_test)
  set_tests_properties("cryostudio::sweep_cli" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_window_view_transition_test
    tests/window_view_transition_test.cpp
    ui/top_bar.cpp
    ui/view_registry.cpp
    window_view_transition.cpp)
  target_include_directories(cryostudio_window_view_transition_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_window_view_transition_test PRIVATE cryo_app imgui)
  cryo_target_warnings(cryostudio_window_view_transition_test)
  cryo_fp_strict(cryostudio_window_view_transition_test)
  add_test(NAME "cryostudio::window_view_transition"
           COMMAND cryostudio_window_view_transition_test)
  set_tests_properties("cryostudio::window_view_transition" PROPERTIES LABELS "cpu;app")

  # E19 run window (P5): the model's texts, bar rules and tracker (ImGui-free; needs only the
  # SolveProgress struct of run_progress.hpp, whose header pulls cryo/conduction.hpp via cryo_plate),
  # then the ImGui adapter in a headless context.
  add_executable(cryostudio_run_window_model_test
    tests/run_window_model_test.cpp
    ui/run_window_model.cpp)
  target_include_directories(cryostudio_run_window_model_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/app/include")  # EngineJobToken (header-only)
  target_link_libraries(cryostudio_run_window_model_test PRIVATE cryo_plate)
  cryo_target_warnings(cryostudio_run_window_model_test)
  cryo_fp_strict(cryostudio_run_window_model_test)
  add_test(NAME "cryostudio::run_window_model" COMMAND cryostudio_run_window_model_test)
  set_tests_properties("cryostudio::run_window_model" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_run_window_test
    tests/run_window_test.cpp
    ui/run_window.cpp
    ui/run_window_model.cpp)
  target_include_directories(cryostudio_run_window_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/app/include")  # EngineJobToken (header-only)
  target_link_libraries(cryostudio_run_window_test PRIVATE cryo_plate imgui)
  cryo_target_warnings(cryostudio_run_window_test)
  cryo_fp_strict(cryostudio_run_window_test)
  add_test(NAME "cryostudio::run_window" COMMAND cryostudio_run_window_test)
  set_tests_properties("cryostudio::run_window" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_window_frame_renderer_test
    tests/window_frame_renderer_test.cpp)
  target_include_directories(cryostudio_window_frame_renderer_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  cryo_target_warnings(cryostudio_window_frame_renderer_test)
  cryo_fp_strict(cryostudio_window_frame_renderer_test)
  add_test(NAME "cryostudio::window_frame_renderer"
           COMMAND cryostudio_window_frame_renderer_test)
  set_tests_properties("cryostudio::window_frame_renderer" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_window_startup_test tests/window_startup_test.cpp window_startup.cpp)
  target_include_directories(cryostudio_window_startup_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_window_startup_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_window_startup_test)
  cryo_fp_strict(cryostudio_window_startup_test)
  add_test(NAME "cryostudio::window_startup" COMMAND cryostudio_window_startup_test)
  set_tests_properties("cryostudio::window_startup" PROPERTIES LABELS "cpu;app")

  # E17 1A.2–4: ImGui-free document policy, recent files, autosave and recovery (spec 1A tests 6,
  # 7 and 8). E17 1A.4: window_startup, plate_import and export_write are linked so test 8
  # recovers a real design with its imported mesh (validation/designs/cpu-evap-import.design.json
  # with validation/meshes/cpu-evap.stl) and logs the serializeDesignCopy timing on it; cryo_plate
  # brings the STL import and, through cryo_conduction, the thread library the writer needs.
  add_executable(cryostudio_document_session_test
    tests/document_session_test.cpp
    document_session.cpp
    window_startup.cpp
    plate_import.cpp
    export_write.cpp)
  target_include_directories(cryostudio_document_session_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_document_session_test PRIVATE cryo_app cryo_plate nlohmann_json)
  cryo_target_warnings(cryostudio_document_session_test)
  cryo_fp_strict(cryostudio_document_session_test)
  add_test(NAME "cryostudio::document_session" COMMAND cryostudio_document_session_test)
  set_tests_properties("cryostudio::document_session" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # E17 1A.10 ([F] ruling 66): the crash dump holds no design data. The dump type and the
  # reading of a minidump's bytes are checked on every platform; on Windows the executable is
  # also its own crashing child and searches the dumps it leaves (other platforms report those
  # cases as skipped).
  add_executable(cryostudio_crash_dump_test
    tests/crash_dump_test.cpp
    crash_handler.cpp
    minidump_reader.cpp)
  target_include_directories(cryostudio_crash_dump_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  cryo_target_warnings(cryostudio_crash_dump_test)
  cryo_fp_strict(cryostudio_crash_dump_test)
  add_test(NAME "cryostudio::crash_dump" COMMAND cryostudio_crash_dump_test)
  set_tests_properties("cryostudio::crash_dump" PROPERTIES LABELS "cpu;app")

  # E18 2E.3: the run history session and its 1A hook handlers (spec 2E test 7). The controller
  # and what it compiles are here for the sweep that beforeDocumentReplace cancels.
  add_executable(cryostudio_run_history_session_test
    tests/run_history_session_test.cpp
    run_history_session.cpp
    document_session.cpp
    window_async_controller.cpp
    sweep_runner.cpp
    export_stamp.cpp
    build_info.cpp
    submission_fingerprint.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_run_history_session_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_run_history_session_test PRIVATE cryo_app cryo_plate
    nlohmann_json)
  cryo_target_warnings(cryostudio_run_history_session_test)
  cryo_fp_strict(cryostudio_run_history_session_test)
  add_test(NAME "cryostudio::run_history_session" COMMAND cryostudio_run_history_session_test)
  set_tests_properties("cryostudio::run_history_session" PROPERTIES LABELS "cpu;app")

  # E18 2E.4: the run-history panel model (rows, chips, deltas and units, stale cause, actions).
  # Statuses come from run_fingerprint over real fixtures, so it links what that test links.
  add_executable(cryostudio_run_history_panel_model_test
    tests/run_history_panel_model_test.cpp
    ui/run_history_panel_model.cpp
    run_history_session.cpp
    document_session.cpp
    run_fingerprint.cpp
    window_async_controller.cpp
    sweep_runner.cpp
    export_stamp.cpp
    build_info.cpp
    submission_fingerprint.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_run_history_panel_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_run_history_panel_model_test PRIVATE cryo_app cryo_plate
                        cryo_test_support nlohmann_json)
  cryo_target_warnings(cryostudio_run_history_panel_model_test)
  cryo_fp_strict(cryostudio_run_history_panel_model_test)
  add_test(NAME "cryostudio::run_history_panel_model"
           COMMAND cryostudio_run_history_panel_model_test)
  set_tests_properties("cryostudio::run_history_panel_model" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # E18 2E.6: the Sweep window's model (form validity and units, applicability through
  # sweep_runner's refusals, Run's void-check text through beginSweep, status and Cancel wording,
  # table, plot and the screen-unit CSV with 1C's stamp). The controller is linked for beginSweep.
  add_executable(cryostudio_sweep_panel_model_test
    tests/sweep_panel_model_test.cpp
    ui/sweep_panel_model.cpp
    ui/run_history_panel_model.cpp
    ui/transient/tj_chart_model.cpp
    run_history_session.cpp
    document_session.cpp
    run_fingerprint.cpp
    window_async_controller.cpp
    sweep_runner.cpp
    export_stamp.cpp
    build_info.cpp
    submission_fingerprint.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_sweep_panel_model_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_sweep_panel_model_test PRIVATE cryo_app cryo_plate
                        cryo_test_support nlohmann_json)
  cryo_target_warnings(cryostudio_sweep_panel_model_test)
  cryo_fp_strict(cryostudio_sweep_panel_model_test)
  add_test(NAME "cryostudio::sweep_panel_model" COMMAND cryostudio_sweep_panel_model_test)
  set_tests_properties("cryostudio::sweep_panel_model" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  add_executable(cryostudio_window_staging_test
    tests/window_staging_test.cpp
    window_staging.cpp
    window_startup.cpp
    export_write.cpp
    plate_import.cpp)
  target_include_directories(cryostudio_window_staging_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_window_staging_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_window_staging_test)
  cryo_fp_strict(cryostudio_window_staging_test)
  add_test(NAME "cryostudio::window_staging" COMMAND cryostudio_window_staging_test)
  set_tests_properties("cryostudio::window_staging" PROPERTIES LABELS "cpu;app")

  add_executable(cryostudio_plate_cli_json_test
    tests/plate_cli_json_test.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_plate_cli_json_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_plate_cli_json_test PRIVATE cryo_plate)
  cryo_target_warnings(cryostudio_plate_cli_json_test)
  cryo_fp_strict(cryostudio_plate_cli_json_test)
  add_test(NAME "cryostudio::plate_cli_json" COMMAND cryostudio_plate_cli_json_test)
  set_tests_properties("cryostudio::plate_cli_json" PROPERTIES LABELS "cpu;app")

  # E19 run window (round 2, P9): a cancel predicate inside a Uniform plate preparation; never
  # true, the canonical result dump is byte-identical; true at a poll, simulatePlate throws.
  add_executable(cryostudio_prep_cancel_test
    tests/prep_cancel_test.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_prep_cancel_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_prep_cancel_test PRIVATE cryo_plate)
  cryo_target_warnings(cryostudio_prep_cancel_test)
  cryo_fp_strict(cryostudio_prep_cancel_test)
  add_test(NAME "cryostudio::prep_cancel" COMMAND cryostudio_prep_cancel_test)
  set_tests_properties("cryostudio::prep_cancel" PROPERTIES LABELS "cpu;app")

  # E17 1C.1: the export stamp — FNV vectors, the submission envelope hash, MeshEncoding, mesh
  # descriptors, the compiled build identity (build_info.cpp carries the two definitions), the
  # engineStamp/ResultProvenance member-count pin and knownEngineVersions. cryo_plate brings the
  # libs/plate and (PUBLIC) libs/cycle headers the version constants live in.
  add_executable(cryostudio_export_stamp_test
    tests/export_stamp_test.cpp
    export_stamp.cpp
    build_info.cpp
    submission_fingerprint.cpp
    run_fingerprint.cpp          # E18 2E.2: plate and cycle inputs_current by fingerprint
    plate_cli_json.cpp)
  target_include_directories(cryostudio_export_stamp_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_export_stamp_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_export_stamp_test)
  cryo_fp_strict(cryostudio_export_stamp_test)
  add_test(NAME "cryostudio::export_stamp" COMMAND cryostudio_export_stamp_test)
  set_tests_properties("cryostudio::export_stamp" PROPERTIES LABELS "cpu;app")

  # E17 1D.2 (spec 1D test 1): the Help table, target resolution, the release name and the About
  # release line, plus what openExternal may open (planOpenExternal, pure) and the Linux act run
  # with a recording script instead of xdg-open. help_links.cpp and win32_dialog.cpp are the real
  # sources; build_info.cpp carries the version definitions (1C.1) so releaseLine() compiles here.
  # argv[1] is the repository root for the docs/user and .github/ISSUE_TEMPLATE checks.
  add_executable(cryostudio_help_docs_test
    tests/help_docs_test.cpp
    ui/help_links.cpp
    win32_dialog.cpp
    build_info.cpp)
  target_include_directories(cryostudio_help_docs_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_help_docs_test PRIVATE cryo_test_support nlohmann_json)
  if(WIN32)
    target_link_libraries(cryostudio_help_docs_test PRIVATE ole32 uuid shell32)
  endif()
  cryo_target_warnings(cryostudio_help_docs_test)
  cryo_fp_strict(cryostudio_help_docs_test)
  add_test(NAME "cryostudio::help_docs" COMMAND cryostudio_help_docs_test "${CMAKE_SOURCE_DIR}/..")
  set_tests_properties("cryostudio::help_docs" PROPERTIES LABELS "cpu;app")

  # Source check of ui/platelab/controls_panel.cpp (argv[1]): the voxel-size field is unbounded and
  # keeps its error message, and the From-cycle jet-drive entry is wired to the policy. The panel
  # is an ImGui renderer no headless test can drive; these checks replaced two web-side reads of
  # the same file on 2026-11-24 (web freeze step W2).
  add_executable(cryostudio_controls_panel_wiring_test tests/controls_panel_wiring_test.cpp)
  target_link_libraries(cryostudio_controls_panel_wiring_test PRIVATE cryo_test_support)
  cryo_target_warnings(cryostudio_controls_panel_wiring_test)
  cryo_fp_strict(cryostudio_controls_panel_wiring_test)
  add_test(NAME "cryostudio::controls_panel_wiring"
           COMMAND cryostudio_controls_panel_wiring_test
                   "${CMAKE_CURRENT_SOURCE_DIR}/ui/platelab/controls_panel.cpp")
  set_tests_properties("cryostudio::controls_panel_wiring" PROPERTIES LABELS "cpu;app")

  # E19 run window (P3): the pure fraction and tracker of a conduction solve's reports. ImGui-free;
  # the test solves a small plate on the CPU backend for the real residual history.
  add_executable(cryostudio_run_progress_test
    tests/run_progress_test.cpp
    run_progress.cpp)
  target_include_directories(cryostudio_run_progress_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_run_progress_test PRIVATE cryo_plate cryo_test_support)
  cryo_target_warnings(cryostudio_run_progress_test)
  cryo_fp_strict(cryostudio_run_progress_test)
  add_test(NAME "cryostudio::run_progress" COMMAND cryostudio_run_progress_test)
  set_tests_properties("cryostudio::run_progress" PROPERTIES LABELS "cpu;app")

  # E18 2E.2 (spec 2E test 4): the current-state fingerprint equals the ledger fingerprint of the
  # beginPlateRun token on three fixtures, moves with the inputs it covers, and agrees with
  # inputs_current after undo and redo; the engine-updated check. The controller (and the sweep
  # runner and export stamp it links) supplies the ledger; cryo_test_support the fixtures.
  add_executable(cryostudio_run_fingerprint_test
    tests/run_fingerprint_test.cpp
    run_fingerprint.cpp
    window_async_controller.cpp
    sweep_runner.cpp
    export_stamp.cpp
    build_info.cpp
    submission_fingerprint.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_run_fingerprint_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_run_fingerprint_test PRIVATE cryo_app cryo_plate
                        cryo_test_support nlohmann_json)
  cryo_target_warnings(cryostudio_run_fingerprint_test)
  cryo_fp_strict(cryostudio_run_fingerprint_test)
  add_test(NAME "cryostudio::run_fingerprint" COMMAND cryostudio_run_fingerprint_test)
  set_tests_properties("cryostudio::run_fingerprint" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  # E17 1C.2 (test 5): the five File > Export CSV builders. Copies the results_panel_model target
  # (the panel's sensible-phase helper and bath title live in results_panel_model.cpp and
  # plate_panel_model.cpp; cryo_plate/cryo_coolant for their headers and symbols) plus the stamp
  # the builders write: export_stamp.cpp calls build_info(), whose two definitions are the source
  # property above, so build_info.cpp is compiled here too. E17 1C.5 adds the File > Export
  # view-model (ui/export_menu_model.cpp: items, enable rules, tooltips, default names and the
  # cycle and plate stamps) and its checks, a block at the end of the test; the model reads an
  # AppState (cryo_app) and the stamp sources above, and nothing from ImGui or the window.
  # E18 2E.2b: exportStampFor reads the fingerprint rule, so run_fingerprint.cpp and what it
  # hashes with (submission_fingerprint.cpp, plate_cli_json.cpp; libs/core/src for the JSON
  # adapters) are compiled here, as in the export_stamp target.
  add_executable(cryostudio_export_tables_test
    tests/export_tables_test.cpp
    export_tables.cpp
    export_stamp.cpp
    build_info.cpp
    run_fingerprint.cpp
    submission_fingerprint.cpp
    plate_cli_json.cpp
    ui/export_menu_model.cpp
    ui/platelab/results_panel_model.cpp
    ui/platelab/plate_panel_model.cpp)
  target_include_directories(cryostudio_export_tables_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/plate/src"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_export_tables_test PRIVATE cryo_app cryo_plate cryo_coolant)
  cryo_target_warnings(cryostudio_export_tables_test)
  cryo_fp_strict(cryostudio_export_tables_test)
  add_test(NAME "cryostudio::export_tables" COMMAND cryostudio_export_tables_test)
  set_tests_properties("cryostudio::export_tables" PROPERTIES LABELS "cpu;app")

  # E17 1C.4 (test 7): the legacy-VTK field writer. Pure (result + stamp in, bytes out), so no
  # solver and no CoolProp: it reads two stamp fields (inputHash, and since 1C.5 inputsCurrent, which
  # adds a token to the title of a stale result) and releaseLine(), hence export_stamp.cpp and
  # build_info.cpp (the identity definitions) as in the export_stamp target. cryo_app brings
  # cryo/app/units.hpp (toC); cryo_plate the types and version headers.
  add_executable(cryostudio_export_field_vtk_test
    tests/export_field_vtk_test.cpp
    export_field_vtk.cpp
    export_stamp.cpp
    build_info.cpp)
  target_include_directories(cryostudio_export_field_vtk_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_export_field_vtk_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_export_field_vtk_test)
  cryo_fp_strict(cryostudio_export_field_vtk_test)
  add_test(NAME "cryostudio::export_field_vtk" COMMAND cryostudio_export_field_vtk_test)
  set_tests_properties("cryostudio::export_field_vtk" PROPERTIES LABELS "cpu;app")

  # E17 1C.7 (review finding X2): the atomic export write (export_write.cpp over libs/app's
  # writeProjectFileAtomic): a missing directory, an overwrite, and two failing overwrites that
  # must keep the earlier bytes and leave no temporary file.
  add_executable(cryostudio_export_write_test
    tests/export_write_test.cpp
    export_write.cpp)
  target_include_directories(cryostudio_export_write_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(cryostudio_export_write_test PRIVATE cryo_app)
  cryo_target_warnings(cryostudio_export_write_test)
  cryo_fp_strict(cryostudio_export_write_test)
  add_test(NAME "cryostudio::export_write" COMMAND cryostudio_export_write_test)
  set_tests_properties("cryostudio::export_write" PROPERTIES LABELS "cpu;app")

  # E17 1C.7 (review note X5): the POSIX save dialog's zenity argv and default-extension rule.
  add_executable(cryostudio_file_dialog_test
    tests/file_dialog_test.cpp
    win32_dialog.cpp)
  target_include_directories(cryostudio_file_dialog_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  if(WIN32)
    target_link_libraries(cryostudio_file_dialog_test PRIVATE ole32 uuid shell32)
  endif()
  cryo_target_warnings(cryostudio_file_dialog_test)
  cryo_fp_strict(cryostudio_file_dialog_test)
  add_test(NAME "cryostudio::file_dialog" COMMAND cryostudio_file_dialog_test)
  set_tests_properties("cryostudio::file_dialog" PROPERTIES LABELS "cpu;app")

  # E17 1C.6 (test 8): the PNG crop and encode on synthetic swapchain buffers, every format
  # cropToRgb reads, decoded by the test's own inflate and pinned by hash. Pure: no window, no
  # device. volk brings the Vulkan format enum (headers only; no entry point is called);
  # fnv1a64.hpp is header-only. stb comes in as a SYSTEM include, as in the app.
  add_executable(cryostudio_png_write_test
    tests/png_write_test.cpp
    png_write.cpp)
  target_include_directories(cryostudio_png_write_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_include_directories(cryostudio_png_write_test SYSTEM PRIVATE
    "${CMAKE_SOURCE_DIR}/third_party/stb")
  target_link_libraries(cryostudio_png_write_test PRIVATE volk)
  cryo_target_warnings(cryostudio_png_write_test)
  cryo_fp_strict(cryostudio_png_write_test)
  add_test(NAME "cryostudio::png_write" COMMAND cryostudio_png_write_test)
  set_tests_properties("cryostudio::png_write" PROPERTIES LABELS "cpu;app")

  # E7δ persist#1 / regress#2: the bath spec re-derives identically on the interactive app path
  # and the standalone design-lowering path (input-only --check-input-vs-lower parity; CoolProp-
  # free, no solve). cryo_app supplies AppState; cryo_plate supplies lowerDesign; plate_cli_json.cpp
  # supplies the canonical input serializer both paths are compared through.
  add_executable(cryostudio_design_lower_bath_test
    tests/design_lower_bath_test.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_design_lower_bath_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_design_lower_bath_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_design_lower_bath_test)
  cryo_fp_strict(cryostudio_design_lower_bath_test)
  add_test(NAME "cryostudio::design_lower_bath" COMMAND cryostudio_design_lower_bath_test)
  set_tests_properties("cryostudio::design_lower_bath" PROPERTIES LABELS "cpu;app")

  # E12β fence exception (a): the app-owned `plate.jet` block survives the standalone lowering, so
  # a saved jet design solves the same problem on the CLI as in the app (before the carry it
  # silently solved jet-ABSENT). Same shape as design_lower_bath above — input-only parity through
  # the canonical serializer, CoolProp-free, no solve.
  add_executable(cryostudio_design_lower_jet_test
    tests/design_lower_jet_test.cpp
    plate_cli_json.cpp)
  target_include_directories(cryostudio_design_lower_jet_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/libs/core/src")
  target_link_libraries(cryostudio_design_lower_jet_test PRIVATE cryo_app cryo_plate)
  cryo_target_warnings(cryostudio_design_lower_jet_test)
  cryo_fp_strict(cryostudio_design_lower_jet_test)
  add_test(NAME "cryostudio::design_lower_jet" COMMAND cryostudio_design_lower_jet_test)
  set_tests_properties("cryostudio::design_lower_jet" PROPERTIES LABELS "cpu;app")

  # Determinism grep-guard over the platelab UI sources (section-slice review math MINOR-3):
  # the pure models here (plate_viewport_model, streamlines) are exact-value gated against the
  # native-owned reference tests/fixtures/sliceStreamlines.json, so a stray chrono/rand/hardware_concurrency would
  # poison that gate exactly like a solver source. Reuses libs/plate/cmake/DeterminismGuard.cmake
  # (a directory scan); the whole ui/platelab dir — ImGui adapters included — is currently clean
  # of every forbidden token, so all of it is guarded. If an adapter ever legitimately needs a
  # time primitive, split this into a pure-module file list instead of weakening the token set.
  add_test(NAME "cryostudio::determinism_guard"
           COMMAND "${CMAKE_COMMAND}"
                   -DPLATE_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/ui/platelab
                   -P "${CMAKE_SOURCE_DIR}/libs/plate/cmake/DeterminismGuard.cmake")
  set_tests_properties("cryostudio::determinism_guard" PROPERTIES LABELS "determinism;app")
  # E19 run window: no ProgressBar in the app reads a clock or draws ImGui's cycling bar (a
  # negative fraction); every bar shows a measured fraction (tests/progress_bar_guard.cmake).
  add_test(NAME "cryostudio::progress_bar_guard"
           COMMAND "${CMAKE_COMMAND}" -DAPP_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/progress_bar_guard.cmake")
  set_tests_properties("cryostudio::progress_bar_guard" PROPERTIES LABELS "app")
  # E19 run window, rulings 26 and 42(a): the Workshop's and the Builder canvas's Delete/Backspace
  # are gated by the same value as Ctrl+N/O/Z/Y while a run is tracked (a text pin:
  # tests/workshop_delete_gate.cmake).
  add_test(NAME "cryostudio::workshop_delete_gate"
           COMMAND "${CMAKE_COMMAND}" -DAPP_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/workshop_delete_gate.cmake")
  set_tests_properties("cryostudio::workshop_delete_gate" PROPERTIES LABELS "app")
  # E19 run window, ruling 42(b): the status bar's engine segment is fed the run window's
  # "Cancelling…" while a cancelled run stops (a text pin: tests/status_bar_engine_feed.cmake).
  add_test(NAME "cryostudio::status_bar_engine_feed"
           COMMAND "${CMAKE_COMMAND}" -DAPP_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/status_bar_engine_feed.cmake")
  set_tests_properties("cryostudio::status_bar_engine_feed" PROPERTIES LABELS "app")

  if(CRYO_BUILD_COOLPROP)
    add_executable(cryostudio_e16_defaults_test tests/e16_defaults_test.cpp solver_thread.cpp run_progress.cpp crash_handler.cpp transient_pool_context.cpp)
    target_include_directories(cryostudio_e16_defaults_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/plate/src")
    target_link_libraries(cryostudio_e16_defaults_test PRIVATE cryo_plate cryo_app cryo_props cryo_coupled)
    target_compile_definitions(cryostudio_e16_defaults_test PRIVATE CRYO_HAVE_COOLPROP)
    if(WIN32)
      target_link_libraries(cryostudio_e16_defaults_test PRIVATE psapi)
    endif()
    cryo_target_warnings(cryostudio_e16_defaults_test)
    cryo_fp_strict(cryostudio_e16_defaults_test)
    add_test(NAME "cryostudio::e16_defaults" COMMAND cryostudio_e16_defaults_test)
    set_tests_properties("cryostudio::e16_defaults" PROPERTIES LABELS "cpu;app;adaptive;coolprop" TIMEOUT 900)

    # E18 2F.5 (spec 2F acceptance test 8, modelled on e16_defaults): previewCoolant against
    # preparePlateLoopRun, the replay check, the preview mailbox through a real SolverThread, and
    # the window's poll sequence over an AppState (a preview is not a run and not an edit).
    # loop_panel_model / plate_lab_view_model supply the request, the identity rules and the
    # presenter (loop_panel_model needs cryo_coolant and cryo_core's private src headers).
    # E18 2F.6: loop_panel_model's presentEvaporatorApplyStatus reuses presentPlateApplyStatus,
    # so the results presenter (with the plate_panel_model it reads its bath title from) links too.
    add_executable(cryostudio_coolant_preview_test tests/coolant_preview_test.cpp solver_thread.cpp run_progress.cpp
      crash_handler.cpp transient_pool_context.cpp ui/platelab/loop_panel_model.cpp
      ui/platelab/number_field_model.cpp
      ui/platelab/plate_lab_view_model.cpp ui/platelab/results_panel_model.cpp
      ui/platelab/plate_panel_model.cpp)
    target_include_directories(cryostudio_coolant_preview_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
      "${CMAKE_SOURCE_DIR}/libs/plate/src" "${CMAKE_SOURCE_DIR}/libs/core/src")
    target_link_libraries(cryostudio_coolant_preview_test PRIVATE cryo_plate cryo_app cryo_props
      cryo_coupled cryo_coolant)
    target_compile_definitions(cryostudio_coolant_preview_test PRIVATE CRYO_HAVE_COOLPROP)
    cryo_target_warnings(cryostudio_coolant_preview_test)
    cryo_fp_strict(cryostudio_coolant_preview_test)
    add_test(NAME "cryostudio::coolant_preview" COMMAND cryostudio_coolant_preview_test)
    set_tests_properties("cryostudio::coolant_preview" PROPERTIES LABELS "cpu;app;coolprop" TIMEOUT 600)
  endif()

  add_executable(cryostudio_solver_thread_test
    tests/solver_thread_test.cpp
    solver_thread.cpp
    run_progress.cpp              # E19 run window: the worker's SolveTracker
    crash_handler.cpp             # solver_thread.cpp publishes crash-report breadcrumbs
    transient_pool_context.cpp   # E9/β: the worker's dynamic-pool run-context builder
    plate_cli_json.cpp)          # E19 run window (P7): the canonical dumps the lanes are compared by
  # TEMPORARY WP-B link stub — deleted at the WP-A merge (solver_thread.cpp's loop mailbox
  # references cryo::coupled::runPlateLoop, which has no definition until WP-A lands).
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plate_loop_stub.cpp")
    target_sources(cryostudio_solver_thread_test PRIVATE plate_loop_stub.cpp)
  endif()
  target_include_directories(cryostudio_solver_thread_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs/plate/src"  # bath_fluids.hpp (prepareBathRun)
    "${CMAKE_SOURCE_DIR}/libs/core/src")  # json_adapters.hpp and the loop writers (plate_cli_json.cpp)
  # E18 2F.5: cryo_coolant for the CoolProp-free preview route (previewCoolantWithoutProps).
  target_link_libraries(cryostudio_solver_thread_test PRIVATE cryo_plate cryo_app cryo_coolant)
  if(CRYO_BUILD_COOLPROP)
    # v0.5 (D-V5-1): the coupled mailbox (submitPlateCoupled) references cryo::coupled::runCoupledPlate.
    target_link_libraries(cryostudio_solver_thread_test PRIVATE cryo_props cryo_coupled)
    target_compile_definitions(cryostudio_solver_thread_test PRIVATE CRYO_HAVE_COOLPROP)
  endif()
  cryo_target_warnings(cryostudio_solver_thread_test)
  cryo_fp_strict(cryostudio_solver_thread_test)
  add_test(NAME "cryostudio::solver_thread" COMMAND cryostudio_solver_thread_test)
  set_tests_properties("cryostudio::solver_thread" PROPERTIES LABELS "cpu;app")
  # E19 run window: the worker's own GPU backend (makeConductionBackend(Gpu), no injection)
  # cancelled mid-solve stops at a chunk boundary with no CPU fallback, releases, and the next
  # job equals a fresh backend's bytes. Exit 125 = no Vulkan device (SKIPPED).
  add_test(NAME "gpu::solver_thread_cancel" COMMAND cryostudio_solver_thread_test --gpu-cancel)
  set_tests_properties("gpu::solver_thread_cancel" PROPERTIES LABELS "gpu;app" SKIP_RETURN_CODE 125)

  add_test(NAME "cryostudio::credits" COMMAND cryostudio --credits)

  # E15/M0: --check-coolant-table on the CoolProp-FREE kinds (every build): the custom constant
  # fluid and the library IPA table. Both verdict lines are pinned.
  add_test(NAME "cryostudio::coolant_table_custom"
           COMMAND cryostudio --check-coolant-table
                   "${CMAKE_SOURCE_DIR}/tests/fixtures/coolant-custom-const.fluid.json"
                   "${CMAKE_CURRENT_BINARY_DIR}/coolant_table_custom.json")
  set_tests_properties("cryostudio::coolant_table_custom" PROPERTIES
    LABELS "app"
    PASS_REGULAR_EXPRESSION "coolant-table: ok=1 fluid=const-4000 n=64 Tsat=inf freezeT=none warnings=0")
  add_test(NAME "cryostudio::coolant_table_ipa"
           COMMAND cryostudio --check-coolant-table
                   "${CMAKE_SOURCE_DIR}/tests/fixtures/coolant-ipa.fluid.json"
                   "${CMAKE_CURRENT_BINARY_DIR}/coolant_table_ipa.json")
  set_tests_properties("cryostudio::coolant_table_ipa" PROPERTIES
    LABELS "app"
    PASS_REGULAR_EXPRESSION "coolant-table: ok=1 fluid=IPA n=8 Tsat=300 freezeT=184.000000 warnings=0")
  set_tests_properties("cryostudio::credits" PROPERTIES LABELS "app")

  # Real window/device lifetime gate: basic loop, Workshop mount/unmount, interactive GPU-request
  # rejection (the live window must stay CPU), active-worker close, and post-init failure cleanup.
  add_test(NAME "gpu::window_lifecycle"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DOPEN_DESIGN=${CRYO_VALIDATION_DIR}/designs/cpu-evap-import.design.json"
                   "-DOPEN_MESH=${CRYO_VALIDATION_DIR}/meshes/cpu-evap.stl"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/window_lifecycle_e2e.cmake")
  set_tests_properties("gpu::window_lifecycle" PROPERTIES
    LABELS "app;gpu"
    # 15 cases, 112 frames in all (E17 1A.9 added crash_recovery_off, 2 frames): twice
    # (112 x 0.5 s + 15 x 2 s = 86 s) is 172 s, rounded up to a multiple of 30: 180 s.
    TIMEOUT 180)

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

  # E9/α transient CLI smoke + byte-replay gate: march the sample plate with a flag spec, dump the
  # canonical result, and require byte-identical output across thread counts (D-N5). COOLPROP-free
  # (the sample rig is E0). Exit 0 iff byte-replay matches.
  #
  # The design MUST be transient-capable. This gate originally pointed at
  # plate-e0-sample-200w.design.json, whose material is `{"name":"copper","k":390}` with no
  # density/cp — nothing back-fills it (`--plate-use-sample` swaps only the mesh, and
  # plateMaterialForKind is UI-only), so buildMarchContext refused TRANSIENT_MATERIAL_INCAPABLE
  # before preparePlate, threadCount was never consumed, and the "byte-replay across thread counts"
  # assertion compared two IDENTICAL REFUSALS — true by construction, marching nothing. That was
  # correct when written (runTransient was a not-implemented stub, so a refusal WAS the expected
  # outcome) and silently expired when the march landed; the stale "While runTransient is Lane B's
  # STUB" comment is why nobody re-asked. plate-e9-transient-gpu.design.json carries
  # density 8960 / cp 385 and was already committed for the gpu-tier twin below — on a box with no
  # shaderFloat64 device that twin SKIPs, so before this change zero tests marched through this CLI.
  add_test(NAME "cryostudio::transient_cli"
           COMMAND cryostudio --open
                   "${CRYO_VALIDATION_DIR}/designs/plate-e9-transient-gpu.design.json"
                   --plate-use-sample --run-transient --transient-duration 5 --transient-dtmax 1
                   --dump-transient-json "${CMAKE_CURRENT_BINARY_DIR}/transient_cli_out.json")
  # Require the march to have actually SUCCEEDED with at least one step. `transient_cli.cpp`
  # deliberately returns 0 on a well-formed refusal, and a wrong-runner fallthrough (e.g. PlateE2e
  # winning the selector, which this command line also satisfies via --plate-use-sample) exits 0
  # without writing a transient dump — so exit code alone cannot distinguish "marched" from
  # "refused" or "never ran". `steps=[1-9]` is what makes this gate non-vacuous.
  set_tests_properties("cryostudio::transient_cli" PROPERTIES
    LABELS "app"
    PASS_REGULAR_EXPRESSION "transient: ok=1 cancelled=0 steps=[1-9][0-9]*.*byte-replay\\(threads 1 vs 4\\)=MATCH")

  # E9/β N-5 discharge (local-only gpu tier, run-gpu-gates.ps1): the SAME CLI gate on the GPU
  # backend additionally byte-verifies GPU ring-keyframes against a GPU re-march from the seed
  # (ring vs GPU-re-march — the α review's recorded CPU-only byte-gate gap). No shaderFloat64
  # device ⇒ SKIP (exit 125), never a spurious fail.
  add_test(NAME "cryostudio::transient_cli_gpu"
           COMMAND cryostudio --open
                   "${CRYO_VALIDATION_DIR}/designs/plate-e9-transient-gpu.design.json"
                   --plate-use-sample --run-transient --transient-duration 5 --transient-dtmax 1
                   --plate-backend gpu
                   --dump-transient-json "${CMAKE_CURRENT_BINARY_DIR}/transient_cli_gpu_out.json")
  set_tests_properties("cryostudio::transient_cli_gpu" PROPERTIES
    LABELS "gpu;app"
    SKIP_RETURN_CODE 125)

  # E9/α plate-e9-* golden family (D-E9-13 row 4): march every case the ownership ledger
  # delegates to this gate and BYTE-compare the committed native-transient canonical dumps
  # (native self-goldens — the N6 layout-golden precedent); the constant-profile case
  # additionally tie-backs its marched final field against the wasm-cpu steady fixture.
  # Regenerate deliberately via --gen-transient-goldens (writes MISSING expected only).
  #
  # REQUIRES CoolProp: the family stopped being COOLPROP-free when E9β/γ added the two
  # floodedPool cases (plate-e9-dynpool-pulse, plate-e9-gamma-film), whose pool seed needs a
  # satTable — and the gate's fixture loaders live in cryo_test_support, linked only under
  # CRYO_BUILD_TESTS AND CRYO_BUILD_COOLPROP. Registered unguarded it went red on the
  # COOLPROP-off preset the moment that preset compiled again (D-E3-5).
  if(CRYO_BUILD_COOLPROP)
    add_test(NAME "cryostudio::transient_golden" COMMAND cryostudio --check-transient-goldens)
    set_tests_properties("cryostudio::transient_golden" PROPERTIES LABELS "app;plate;coolprop")

    # E10β: the fail-closed SLHX validation gate (D-E10-4). CoolProp-live recompute of the
    # Wolf & Pate Example-5/6 anchors, the Figure-61 shape checks, the shipped eps-NTU chain
    # bounds, and the Domanski & Didion sign structure — see slhx_check_cli.cpp for every band
    # + pin rationale. PASS_REGULAR_EXPRESSION makes the gate non-vacuous against a
    # wrong-runner fallthrough (the transient_cli precedent): exit 0 without the verdict line
    # still fails.
    add_test(NAME "cryostudio::slhx_validation" COMMAND cryostudio --check-slhx-validation)
    # PASS_REGULAR_EXPRESSION makes ctest ignore the exit code, so the FAIL regex is the
    # defense-in-depth half: a future printf that happens to contain the pass phrase inside a
    # failing run still fails on the verdict line (review finding, 2026-07-28).
    set_tests_properties("cryostudio::slhx_validation" PROPERTIES
      LABELS "app;cycle;coolprop"
      TIMEOUT 120
      PASS_REGULAR_EXPRESSION "SLHX VALIDATION: ALL CHECKS PASSED"
      FAIL_REGULAR_EXPRESSION "SLHX VALIDATION: FAILED")
    # D-E9beta-libm strict tier. The two floodedPool cases fall back to a numeric-tolerance compare
    # (field hashes skipped) unless CRYO_GOLDEN_BYTE_REFERENCE is set, because their CoolProp/Cooper
    # pool seed is OS-CRT-transcendental-dependent and drifts ~1 ULP across Windows builds. The
    # decision of record promises that "the seeding box keeps the strict 1-ULP regression gate" —
    # but that variable had a READER (transient_cli.cpp) and prose (validation-tiering.md) and NO
    # SETTER anywhere in the tree, and it is unset in every env scope on the box CLAUDE.md names as
    # the gate of record. So the strict half was armed by no lane at all, and any sub-1e-6 FP-ordering
    # drift in those two cases would have taken the fallback and PASSED.
    #
    # Default OFF, and that default is EMPIRICAL, not a preference. Arming the tier on this box
    # (2026-07-25) fails `plate-e9-dynpool-pulse` at byte 30:
    #     committed 285.89935514952253  vs  actual 285.899355149522
    # a ~1e-12 relative difference — textbook OS-CRT transcendental drift, i.e. THIS box is not the
    # machine that seeded that fixture. (Curiously `plate-e9-gamma-film`, the other floodedPool
    # case, DOES byte-match here.) So the D-E9beta-libm tolerance fallback is load-bearing on the
    # box CLAUDE.md calls the gate of record, and defaulting the strict tier ON would simply paint
    # the local battery red.
    #
    # What this fixes is therefore the MECHANISM, not the default: the strict tier is now armable by
    # a lane (`-DCRYO_GOLDEN_BYTE_REFERENCE=ON`, or `release.ps1 -ByteReference`) instead of being a
    # promise with no setter. Turn it on only on a box that actually byte-matches all five cases.
    # NOTE `option()` is CACHED: once configured, re-running cmake will NOT pick up a changed
    # default. To turn it back off pass -DCRYO_GOLDEN_BYTE_REFERENCE=OFF explicitly (or delete the
    # build dir) — the same stickiness that bites CRYO_TOOLCHAIN_ROOT.
    option(CRYO_GOLDEN_BYTE_REFERENCE
           "This box is the byte-reference for the native transient goldens (strict 1-ULP tier)" OFF)
    if(CRYO_GOLDEN_BYTE_REFERENCE)
      set_tests_properties("cryostudio::transient_golden" PROPERTIES
        ENVIRONMENT "CRYO_GOLDEN_BYTE_REFERENCE=1")
    endif()
  endif()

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
  if(EXISTS "${PROJECT_SOURCE_DIR}/tests/fixtures/native-workshop-edited-precision.design.json")
    add_test(NAME "cryostudio::workshop_e2e"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${PROJECT_SOURCE_DIR}/tests/fixtures/native-workshop-edited-precision.design.json"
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

  # E18 spec 2C acceptance test 9: the thin-fin design and STL through --import-stl and --run-plate,
  # twice. The 0.4 mm fin at 1 mm voxels raises THIN_FEATURE_LOST (a Warning, so exit 0) naming the
  # 0.2 mm recommendation, and the two canonical dumps are byte-identical (plate_e2e_thin.cmake).
  # COOLPROP-free: the fixture solves E0 with wettedMode allExceptBase.
  add_test(NAME "cryostudio::plate_e2e_thin"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-2c-thin-fin.design.json"
                   "-DSTL=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-2c-thin-fin.stl"
                   "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_thin_1.json"
                   "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_thin_2.json"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_thin.cmake")
  set_tests_properties("cryostudio::plate_e2e_thin" PROPERTIES LABELS "app")

  # E18 spec 2A acceptance test 8 (step 2A.6): the generated serpentine fixture (a generator block,
  # no embedded geometry, Uniform 0.5 mm, single-phase water) through the headless CLI. One driver
  # (plate_e2e_generator.cmake) for both. The mesh test is COOLPROP-free: open (the plate is
  # regenerated from its parameters), save, check the block, the geometry and the 80 x 60 x 10 mm
  # extents, reopen and save byte-identically, and match the pinned SHA-256 of the save. The solve
  # test (CoolProp: single-phase water) also checks the extents and input-vs-lower in the exe,
  # solves the fixture and its reopened save to byte-identical dumps with no CHANNEL_PORT_LEAK, and
  # matches both pins. The pins are per-environment; see the driver's header.
  set(_generator_pins "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-generated-serpentine.sha256")
  if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$")
    set(_generator_pins "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-generated-serpentine.windows-x86_64.sha256")
  endif()
  add_test(NAME "cryostudio::plate_e2e_generator_mesh"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-generated-serpentine.design.json"
                   "-DEXPECTED=${_generator_pins}"
                   "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_generator_mesh_1.json"
                   "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_generator_mesh_2.json"
                   "-DSOLVE=OFF"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_generator.cmake")
  set_tests_properties("cryostudio::plate_e2e_generator_mesh" PROPERTIES LABELS "cpu;app;plate")
  if(CRYO_BUILD_COOLPROP)
    add_test(NAME "cryostudio::plate_e2e_generator"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-generated-serpentine.design.json"
                     "-DEXPECTED=${_generator_pins}"
                     "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_generator_1.json"
                     "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_generator_2.json"
                     "-DSOLVE=ON"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_generator.cmake")
    set_tests_properties("cryostudio::plate_e2e_generator" PROPERTIES LABELS "app;plate;coolprop")
  endif()

  # E19 cap amendment (docs/PLAN-v2.md, 2026-12-08): the run-to-run byte repeat test above 600,000
  # solid cells. The die-region fixture at 0.25 mm (1,607,680 solid cells, no cap key, so no cell
  # cap applies) is solved 5 times at one thread and 5 at the machine's width; every dump must have
  # one SHA-256, with no tolerance. A proof run first shows the same design is refused under a
  # 600,000 solid-cell cap. CRYO_REPEAT_RUNS=10 asks for 10 per width (evidence
  # runs); the timeout covers that on the slower machine. Registered outside CRYO_BUILD_COOLPROP:
  # the fixture solves E0 (manual coolant temperature, channels off). See plate_e2e_repeat.cmake.
  add_test(NAME "cryostudio::plate_repeat_large"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-die-region.design.json"
                   "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/plate_repeat_large"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_repeat.cmake")
  set_tests_properties("cryostudio::plate_repeat_large" PROPERTIES
    LABELS "cpu;app;plate"
    RUN_SERIAL TRUE
    TIMEOUT 900)

  # E18 spec 2E test 8: the headless one-input sweep on the E0 sample, heat load 100 to 300 W in
  # 5 points, through the window's sweep controller against a live SolverThread. The driver
  # (sweep_e2e.cmake) byte-compares the SI CSV across two runs and 1 / 4 threads, solves every
  # row's hand-edited design with a plain --run-plate and requires the same numbers and input
  # hash, checks the failure and refusal arms, and that no .cryoruns sidecar was written.
  # COOLPROP-free: E0.
  add_test(NAME "cryostudio::sweep_plate_e0"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DMODE=plate"
                   "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-e0-sample-200w.design.json"
                   "-DOUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/sweep_e2e_plate"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/sweep_e2e.cmake")
  set_tests_properties("cryostudio::sweep_plate_e0" PROPERTIES LABELS "cpu;app")

  add_test(NAME "cryostudio::component_authoring_input"
    COMMAND cryostudio --open "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-authoring.design.json"
      --import-stl "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-assembly.stl"
      --accept-legacy-bindings --check-input-vs-lower)
  set_tests_properties("cryostudio::component_authoring_input" PROPERTIES LABELS "cpu;app")

  # E14/M4 assembly gate: the same design + STL solved at 1 and 64 CPU threads (byte-compared),
  # with the documented numbers pinned off the dump — 800 component cells carrying all 100 W, the
  # 60 W region and the 30 W +z load on 100 cells each, 130 W total, no SOURCE_BODY_* or
  # POWER_DROPPED warning. A mis-bound or unresolved component is only a warning, so the input
  # parity above cannot see it (see component_authoring_e2e.cmake). COOLPROP-free.
  add_test(NAME "cryostudio::component_authoring_e2e"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-authoring.design.json"
                   "-DSTL=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-assembly.stl"
                   "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/component_authoring_1.json"
                   "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/component_authoring_2.json"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/component_authoring_e2e.cmake")
  set_tests_properties("cryostudio::component_authoring_e2e" PROPERTIES LABELS "cpu;app")

  # E14 (D-E14-18, refuse loudly): the same assembly with its plate component hidden, so the one
  # visible component is the tagged die and NO plate geometry remains although an STL is loaded.
  # The run must name that state, never "no mesh ... pass --plate-use-sample". The exit code is 1
  # either way, so PASS_REGULAR_EXPRESSION (which ignores it) carries the gate.
  add_test(NAME "cryostudio::component_no_plate_refusal"
    COMMAND cryostudio --open "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-no-plate.design.json"
      --import-stl "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-assembly.stl"
      --accept-legacy-bindings --run-plate)
  set_tests_properties("cryostudio::component_no_plate_refusal" PROPERTIES
    LABELS "cpu;app"
    PASS_REGULAR_EXPRESSION "hidden or tagged as a source body, so no plate geometry remains"
    FAIL_REGULAR_EXPRESSION "pass --plate-use-sample")

  # E19 no-cap (S5): --run-plate under CRYO_HOST_MEMORY_BYTES = 1 MiB, a budget no run fits. The
  # CLI reads the budget, refuses at the app boundary, prints the result's own error ('Not enough
  # memory for this run', never the generic 'no mesh or engine busy' line) and exits 1
  # (run_plate_host_memory.cmake). COOLPROP-free.
  add_test(NAME "cryostudio::run_plate_host_memory"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-six-faces.design.json"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/run_plate_host_memory.cmake")
  set_tests_properties("cryostudio::run_plate_host_memory" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_HOST_MEMORY_BYTES=1048576")
  # The same through --run-transient: transient_cli reads the budget and prints the refused
  # claim's own error (its own copy of the branch; the "transient:" prefix shows which ran).
  add_test(NAME "cryostudio::run_transient_host_memory"
    COMMAND cryostudio --open "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-six-faces.design.json"
      --plate-use-sample --run-transient --transient-duration 5 --transient-dtmax 1)
  set_tests_properties("cryostudio::run_transient_host_memory" PROPERTIES
    LABELS "cpu;app"
    ENVIRONMENT "CRYO_HOST_MEMORY_BYTES=1048576"
    PASS_REGULAR_EXPRESSION "transient: beginRunPlate returned nullopt: Not enough memory for this run")

  # E19 no-cap (S9): a GPU solve that falls back to the CPU during the run (here the Uniform GPU
  # buffer guard: a 256 MiB budget admits the ~74 MB CPU run but leaves less than the GPU path's
  # 512 MiB + 128 B/unknown) SKIPs after the solve with exit 125, and its dump equals the cpu
  # dump (plate_gpu_fallback_skip.cmake). Without a GPU the script reports SKIPPED-NO-GPU.
  add_test(NAME "gpu::plate_gpu_fallback_skip"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-six-faces.design.json"
                   "-DOUT=${CMAKE_CURRENT_BINARY_DIR}"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_gpu_fallback_skip.cmake")
  set_tests_properties("gpu::plate_gpu_fallback_skip" PROPERTIES
    LABELS "gpu;app"
    SKIP_REGULAR_EXPRESSION "plate_gpu_fallback_skip: SKIPPED-NO-GPU"
    ENVIRONMENT "CRYO_HOST_MEMORY_BYTES=268435456")

  # E19 run window (lead ruling 30): the headless cancel probe of --run-plate. The die-region
  # fixture at 0.25 mm (written by plate_cancel_probe.cmake) goes to the worker's own backend as a
  # tokened plate-auto job; at 30 % of its solve the probe cancels it and requires the stop
  # (plateJobLive false) with nothing published, and requires that the job did not go on solving
  # after the cancel (at most one progress update after the request). No time is asserted. The
  # GPU case cancels at 1 % (after the first fine chunks), so chunks are left for a job that
  # ignored the cancel to report. The no-trigger case asks
  # for a fraction that can never be reached: the job finishes and the probe exits 1. The GPU
  # case runs the same on the GPU (six chunk boundaries at this size) and SKIPs without a usable
  # device or after a CPU fallback (exit 125, mapped to the skip regex by the script). The
  # fallback case forces that fallback with a 768 MiB budget (it admits the CPU run and leaves
  # less than the GPU path needs, as in gpu::plate_gpu_fallback_skip) and requires the stop and
  # then exit 125. E0 (manual coolant temperature, channels off), so registered outside
  # CRYO_BUILD_COOLPROP.
  foreach(_probe "cpu;cryostudio::plate_cancel_probe;fraction:0.3;stopped"
                 "cpu;cryostudio::plate_cancel_probe_no_trigger;fraction:2;finished"
                 "gpu;gpu::plate_cancel_probe;fraction:0.01;stopped"
                 "gpu;gpu::plate_cancel_probe_fallback;fraction:0.3;fallback")
    list(GET _probe 0 _probe_backend)
    list(GET _probe 1 _probe_name)
    list(GET _probe 2 _probe_trigger)
    list(GET _probe 3 _probe_expect)
    string(REPLACE "::" "_" _probe_dir "${_probe_name}")
    add_test(NAME "${_probe_name}"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-die-region.design.json"
                     "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/${_probe_dir}"
                     "-DVOXEL=0.00025"
                     "-DTRIGGER=${_probe_trigger}"
                     "-DEXPECT=${_probe_expect}"
                     "-DBACKEND=${_probe_backend}"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_cancel_probe.cmake")
    if(_probe_expect STREQUAL "fallback")
      set_tests_properties("${_probe_name}" PROPERTIES
        LABELS "gpu;app"
        SKIP_REGULAR_EXPRESSION "plate_cancel_probe: SKIPPED-NO-GPU"
        ENVIRONMENT "CRYO_HOST_MEMORY_BYTES=805306368")
    elseif(_probe_backend STREQUAL "gpu")
      set_tests_properties("${_probe_name}" PROPERTIES
        LABELS "gpu;app"
        SKIP_RETURN_CODE 125
        SKIP_REGULAR_EXPRESSION "plate_cancel_probe: SKIPPED-NO-GPU")
    else()
      set_tests_properties("${_probe_name}" PROPERTIES LABELS "cpu;app;plate")
    endif()
  endforeach()

  # E19 run window (lead ruling 41): the cancel probe on the transient lane (--run-transient, the
  # transient_cli march: the sample plate, 5 s in 1 s steps). The march goes to the worker's own
  # backend as the window submits it, and the probe cancels it with requestTransientCancel. A
  # cancelled march publishes its completed steps, so the probe requires "published=1
  # cancelled=1 steps=K". fraction:0.3 fires inside the seed's solve (K is 0: the set-up shape);
  # the _step case gives the copy a power step at t = 0, so every step solve works, and fires on
  # the note of step 1: the march is stopped in a later step and keeps at least the seed and step
  # 1 (K is 2 to 5 of the march's 6 rows). No time is asserted. The gpu:: case SKIPs without a usable device or after a CPU
  # fallback. E0 (manual coolant temperature, channels off), so registered outside
  # CRYO_BUILD_COOLPROP.
  foreach(_probe "cpu|cryostudio::plate_cancel_probe_transient|fraction:0.3||"
                 "gpu|gpu::plate_cancel_probe_transient|fraction:0.3||"
                 "cpu|cryostudio::plate_cancel_probe_transient_step|note:t = 1 s|1|[2-5]")
    string(REPLACE "|" ";" _probe "${_probe}")
    list(GET _probe 0 _probe_backend)
    list(GET _probe 1 _probe_name)
    list(GET _probe 2 _probe_trigger)
    list(GET _probe 3 _probe_step_profile)
    list(GET _probe 4 _probe_steps)
    string(REPLACE "::" "_" _probe_dir "${_probe_name}")
    add_test(NAME "${_probe_name}"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-e9-transient-gpu.design.json"
                     "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/${_probe_dir}"
                     "-DRUN=transient"
                     "-DNOTE=marching transient"
                     "-DTRIGGER=${_probe_trigger}"
                     "-DSTEP_PROFILE=${_probe_step_profile}"
                     "-DSTEPS=${_probe_steps}"
                     "-DEXPECT=stopped"
                     "-DBACKEND=${_probe_backend}"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_cancel_probe.cmake")
    if(_probe_backend STREQUAL "gpu")
      set_tests_properties("${_probe_name}" PROPERTIES
        LABELS "gpu;app"
        SKIP_RETURN_CODE 125
        SKIP_REGULAR_EXPRESSION "plate_cancel_probe: SKIPPED-NO-GPU")
    else()
      set_tests_properties("${_probe_name}" PROPERTIES LABELS "cpu;app;plate")
    endif()
  endforeach()
  # A trigger on the last step's note: the march completes before the cancel can stop it, so
  # the probe fails it (exit 1: published uncancelled, or finished before the cancel). At 0.5 mm
  # the march's end outlasts the probe's poll, so the first form is the one seen here.
  add_test(NAME "cryostudio::plate_cancel_probe_transient_late"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-e9-transient-gpu.design.json"
                   "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/cryostudio_plate_cancel_probe_transient_late"
                   "-DVOXEL=0.0005"
                   "-DRUN=transient"
                   "-DTRIGGER=note:t = 5 s"
                   "-DEXPECT=late"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_cancel_probe.cmake")
  set_tests_properties("cryostudio::plate_cancel_probe_transient_late" PROPERTIES LABELS "cpu;app;plate")

  # E19 no-cap (ruling 18): the same for --run-transient. 768 MiB admits the march of this design
  # (on the GB10 the smallest admitted budget measured 611992576 bytes: the grid, its 48 B per cell
  # and the default 512 MiB keyframe budget) and leaves less than the GPU path's need (the GPU ran
  # from 1156165056 bytes on, unified), so every step falls back; the control at 2 GiB runs on the
  # GPU. MODE=dumpfail: a dump FAIL after a fallback exits 1, not 125.
  add_test(NAME "gpu::transient_gpu_fallback_skip"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-e9-transient-gpu.design.json"
                   "-DOUT=${CMAKE_CURRENT_BINARY_DIR}"
                   "-DCONTROL_BUDGET=2147483648"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/transient_gpu_fallback_skip.cmake")
  set_tests_properties("gpu::transient_gpu_fallback_skip" PROPERTIES
    LABELS "gpu;app"
    SKIP_REGULAR_EXPRESSION "transient_gpu_fallback_skip: SKIPPED-NO-GPU"
    ENVIRONMENT "CRYO_HOST_MEMORY_BYTES=805306368")
  add_test(NAME "gpu::transient_gpu_fallback_dumpfail"
           COMMAND "${CMAKE_COMMAND}"
                   "-DEXE=$<TARGET_FILE:cryostudio>"
                   "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-e9-transient-gpu.design.json"
                   "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/transient_gpu_fallback_dumpfail"
                   -DMODE=dumpfail
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/transient_gpu_fallback_skip.cmake")
  set_tests_properties("gpu::transient_gpu_fallback_dumpfail" PROPERTIES
    LABELS "gpu;app"
    SKIP_REGULAR_EXPRESSION "transient_gpu_fallback_skip: SKIPPED-NO-GPU"
    ENVIRONMENT "CRYO_HOST_MEMORY_BYTES=805306368")

  # The same refusal through the transient entry point (its own copy of the branch). The
  # "transient:" prefix in the pass pattern also proves the transient runner, not plate-e2e, ran.
  add_test(NAME "cryostudio::component_no_plate_refusal_transient"
    COMMAND cryostudio --open "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-no-plate.design.json"
      --import-stl "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e14-component-assembly.stl"
      --accept-legacy-bindings --run-transient --transient-duration 5 --transient-dtmax 1)
  set_tests_properties("cryostudio::component_no_plate_refusal_transient" PROPERTIES
    LABELS "cpu;app"
    PASS_REGULAR_EXPRESSION "transient: beginRunPlate returned nullopt: Every visible imported component is hidden or tagged as a source body, so no plate geometry remains"
    FAIL_REGULAR_EXPRESSION "pass --plate-use-sample")

  # N5.1 cycle-in-app gates (COOLPROP-guarded): load a canned demo, compile its graph to a
  # SystemSpec, solve it SYNC and ASYNC (the exe asserts async==sync byte-identical internally),
  # dump the canonical async SystemResult, then gate it against the committed wasm-cpu golden with
  # the Gate C1 cycle tolerances (inside the exe via --check-golden, reusing cryo_test_support's
  # loaders + comparators). demo1 additionally asserts the COMPILED spec == the case file's
  # embedded `input` spec, field-for-field (--check-spec, the compile-parity clause). Both need
  # CoolProp AND tests (guarded above); env-exported CRYO_VALIDATION_DIR like the other suites.
  if(CRYO_BUILD_COOLPROP)
    add_test(NAME "cryostudio::legacy_plate_cli_e1"
             COMMAND cryostudio --solve-async
                     --open "${CRYO_VALIDATION_DIR}/designs/plate-e1-sample-r134a.design.json")
    set_tests_properties("cryostudio::legacy_plate_cli_e1" PROPERTIES
      LABELS "app;coolprop")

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

    # E18 spec 2E test 9: the headless cycle sweep, demo1's condenser inlet 288.15 to 308.15 K in
    # 5 points; every row is checked against a plain --run-cycle of the hand-edited design
    # (sweep_e2e.cmake, MODE=cycle).
    add_test(NAME "cryostudio::sweep_cycle_demo1"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DMODE=cycle"
                     "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/demo1-r290-chiller.json"
                     "-DNODE=demo1-cond"
                     "-DOUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/sweep_e2e_cycle"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/sweep_e2e.cmake")
    set_tests_properties("cryostudio::sweep_cycle_demo1" PROPERTIES
      LABELS "app;coolprop")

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

    add_test(NAME "cryostudio::plate_e2e_cycle_power"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/demo2-cascade.json"
                     "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_cycle_power"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_cycle_power.cmake")
    set_tests_properties("cryostudio::plate_e2e_cycle_power" PROPERTIES LABELS "app;coolprop")

    # E17 1C.3 (spec 1C tests 10 and 11): the headless twin of File > Export. One driver
    # (export_e2e.cmake, CMake commands only) for both; each test has its own output root because
    # gates.sh runs ctest in parallel. The plate test also checks temperature_field.vtk (step 1C.4,
    # [F] ruling 3): written in all three directories, byte-equal across the two e1 runs, line 4
    # 'DATASET STRUCTURED_POINTS', and line 2 ending with the CSV input_hash and ' units=m,C'.
    add_test(NAME "cryostudio::export_e2e_plate"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DMODE=plate"
                     "-DFIXTURE_E1=${CRYO_VALIDATION_DIR}/designs/plate-e1-sample-r134a.design.json"
                     "-DFIXTURE_E0=${CRYO_VALIDATION_DIR}/designs/plate-e0-sample-200w.design.json"
                     "-DOUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/export_e2e_plate"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/export_e2e.cmake")
    set_tests_properties("cryostudio::export_e2e_plate" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    add_test(NAME "cryostudio::export_e2e_cycle"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DMODE=cycle"
                     "-DFIXTURE_CYCLE=${CRYO_VALIDATION_DIR}/designs/demo2-cascade.json"
                     "-DOUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/export_e2e_cycle"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/export_e2e.cmake")
    set_tests_properties("cryostudio::export_e2e_cycle" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    add_test(NAME "cryostudio::plate_e2e_flooded"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-flooded.design.json"
                     "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_flooded_1.json"
                     "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_flooded_2.json"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_ui.cmake")
    set_tests_properties("cryostudio::plate_e2e_flooded" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    # E13/P2 (D-E13-17, WP-B): the loop-of-plates CLI path through the NEW store path
    # (loadDesign → beginRunPlateLoop → preparePlateLoopRun → runPlateLoop → finishRunPlateLoop).
    # The driver (plate_e2e_loop.cmake) runs the exe TWICE + byte-compares the canonical loop dump
    # (determinism). Fixtures are native-owned (native/tests/fixtures — ${CMAKE_SOURCE_DIR} is
    # native/). EXISTS-guarded (WP-A0 slot).
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop.cmake")
      add_test(NAME "cryostudio::plate_e2e_loop_parallel"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e13-loop-2x1.design.json"
                       "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_parallel_1.json"
                       "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_parallel_2.json"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop.cmake")
      set_tests_properties("cryostudio::plate_e2e_loop_parallel" PROPERTIES
        LABELS "app;coolprop"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

      add_test(NAME "cryostudio::plate_e2e_loop_series"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e13-loop-series-e0.design.json"
                       "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_series_1.json"
                       "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_series_2.json"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop.cmake")
      set_tests_properties("cryostudio::plate_e2e_loop_series" PROPERTIES
        LABELS "app;coolprop"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

      # E19 no-cap: a --run-plate --plate-backend gpu run that falls back (the same budget as
      # gpu::plate_gpu_fallback_skip) and ends degraded (the flooded design at 20 kW: a Critical
      # CHF warning) exits 1 with the degraded-solve FAIL, not 125: the FAIL gate outranks the
      # SKIP (plate_gpu_fallback_skip.cmake, MODE=degraded).
      add_test(NAME "gpu::plate_gpu_fallback_degraded"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CRYO_VALIDATION_DIR}/designs/plate-flooded.design.json"
                       "-DOUT=${CMAKE_CURRENT_BINARY_DIR}"
                       "-DMODE=degraded"
                       "-DPOWER=20000"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_gpu_fallback_skip.cmake")
      set_tests_properties("gpu::plate_gpu_fallback_degraded" PROPERTIES
        LABELS "gpu;app;coolprop"
        SKIP_REGULAR_EXPRESSION "plate_gpu_fallback_skip: SKIPPED-NO-GPU"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR};CRYO_HOST_MEMORY_BYTES=268435456")
      # The same through --run-plate-loop: the 2x1 loop at 20 kW ends with a Critical warning.
      add_test(NAME "gpu::plate_loop_gpu_fallback_degraded"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e13-loop-2x1.design.json"
                       "-DOUT=${CMAKE_CURRENT_BINARY_DIR}"
                       "-DMODE=degraded-loop"
                       "-DPOWER=20000"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_gpu_fallback_skip.cmake")
      set_tests_properties("gpu::plate_loop_gpu_fallback_degraded" PROPERTIES
        LABELS "gpu;app;coolprop"
        SKIP_REGULAR_EXPRESSION "plate_gpu_fallback_skip: SKIPPED-NO-GPU"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR};CRYO_HOST_MEMORY_BYTES=268435456")

      # E19 no-cap (S9): the post-solve SKIP of --run-plate-loop --plate-backend gpu, as
      # gpu::plate_gpu_fallback_skip does for --run-plate (the same script, MODE=loop).
      add_test(NAME "gpu::plate_loop_gpu_fallback_skip"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e13-loop-2x1.design.json"
                       "-DOUT=${CMAKE_CURRENT_BINARY_DIR}"
                       "-DMODE=loop"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_gpu_fallback_skip.cmake")
      set_tests_properties("gpu::plate_loop_gpu_fallback_skip" PROPERTIES
        LABELS "gpu;app;coolprop"
        SKIP_REGULAR_EXPRESSION "plate_gpu_fallback_skip: SKIPPED-NO-GPU"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR};CRYO_HOST_MEMORY_BYTES=268435456")
    endif()

    # E19 run window (lead ruling 41): the cancel probe on the loop lane (--run-plate-loop, the
    # series E0 loop at 0.5 mm) and on the coupled lane (--run-plate --plate-solve-for on the
    # demo2 cascade, as plate_e2e_cycle_power runs it, at 0.5 mm). Each run goes to the worker's
    # own backend as the window submits it; the trigger fires inside a station or probe solve
    # and the probe requires the stop with nothing published (plate_cancel_probe.cmake, RUN).
    # No time is asserted. The gpu:: cases SKIP without a usable device or after a CPU fallback.
    # NOTE is a stage note only that lane reports (a loop station; the coupled module's cycle
    # search), so a probe that sent the run to another lane fails.
    set(_loop_fixture "${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e13-loop-series-e0.design.json")
    set(_coupled_fixture "${CRYO_VALIDATION_DIR}/designs/demo2-cascade.json")
    set(_coupled_note "finding the refrigeration cycle")
    foreach(_probe "cpu|cryostudio::plate_cancel_probe_loop|loop|${_loop_fixture}|station b1s1"
                   "gpu|gpu::plate_cancel_probe_loop|loop|${_loop_fixture}|station b1s1"
                   "cpu|cryostudio::plate_cancel_probe_coupled|coupled|${_coupled_fixture}|${_coupled_note}"
                   "gpu|gpu::plate_cancel_probe_coupled|coupled|${_coupled_fixture}|${_coupled_note}")
      string(REPLACE "|" ";" _probe "${_probe}")
      list(GET _probe 0 _probe_backend)
      list(GET _probe 1 _probe_name)
      list(GET _probe 2 _probe_run)
      list(GET _probe 3 _probe_fixture)
      list(GET _probe 4 _probe_note)
      string(REPLACE "::" "_" _probe_dir "${_probe_name}")
      add_test(NAME "${_probe_name}"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${_probe_fixture}"
                       "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/${_probe_dir}"
                       "-DVOXEL=0.0005"
                       "-DRUN=${_probe_run}"
                       "-DNOTE=${_probe_note}"
                       "-DTRIGGER=fraction:0.3"
                       "-DEXPECT=stopped"
                       "-DBACKEND=${_probe_backend}"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_cancel_probe.cmake")
      if(_probe_backend STREQUAL "gpu")
        set_tests_properties("${_probe_name}" PROPERTIES
          LABELS "gpu;app;coolprop"
          SKIP_RETURN_CODE 125
          SKIP_REGULAR_EXPRESSION "plate_cancel_probe: SKIPPED-NO-GPU"
          ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
      else()
        set_tests_properties("${_probe_name}" PROPERTIES
          LABELS "cpu;app;coolprop"
          ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
      endif()
    endforeach()

    # E15/M1 (D-E15-16): the secondary-loop CLI gate — the MEG-30 % setpoint-sink fixture through
    # the store path with the loop's own fluid, thread byte-replay 1 vs 4 and the dump shape
    # (plate_e2e_loop_secondary.cmake).
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary.cmake")
      add_test(NAME "cryostudio::plate_e2e_loop_secondary_setpoint"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-loop-secondary-setpoint.design.json"
                       "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_t1.json"
                       "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_t4.json"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary.cmake")
      set_tests_properties("cryostudio::plate_e2e_loop_secondary_setpoint" PROPERTIES
        LABELS "app;coolprop"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
    endif()

    # E15/M2 (D-E15-7(b)/9): the evaporator-UA CLI gate — the same MCA-28 % brine loop with a 1.2 kW/K
    # evaporator at -22 C through the store path, the closure's iteration count pinned `==`
    # (EXPECT_ITER, a realized value read on the gating box), thread byte-replay 1 vs 4, the
    # dump shape, and the UA → 0 refusal arm (plate_e2e_loop_secondary_ua.cmake).
    # EXPECT_ITER=3 re-read by E18 2D.6 (2026-11-24, Linux aarch64) under the 2D single-phase model
    # (e7-sp-native-1.0.0): still 3. The closure iterates the return enthalpy against the sink law,
    # and the plate enters it only through its duty, which is the 200 W load either way; the plate's
    # ΔP and h move the pressures and the wall, not the energy the loop carries.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary_ua.cmake")
      add_test(NAME "cryostudio::plate_e2e_loop_secondary_ua"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-loop-secondary-ua.design.json"
                       "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_ua_t1.json"
                       "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_ua_t4.json"
                       -DEXPECT_ITER=3
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary_ua.cmake")
      set_tests_properties("cryostudio::plate_e2e_loop_secondary_ua" PROPERTIES
        LABELS "app;coolprop"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
    endif()

    # E15/M3 (D-E15-7(c)/10): the fromCycle CLI gate — the MCA-28 % brine loop bound to a single-stage R404A
    # chiller with a thermal Evaporator through the store path, the cycle re-solved per closure
    # iterate, the iteration count pinned `==` (EXPECT_ITER, a realized value read on the gating
    # box), thread byte-replay 1 vs 4, --apply-loop-to-evaporator + the energy-invariant seam
    # check, and the DX cold-plate refusal arm (plate_e2e_loop_secondary_cycle.cmake).
    # EXPECT_ITER=6 re-read by E18 2D.6 (2026-11-24, Linux aarch64) under the 2D single-phase model
    # (e7-sp-native-1.0.0): still 6, for the same reason as the UA pin: the cycle sink sees the
    # plate only through its 200 W duty, so the coupled Picard and secant steps are unchanged.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary_cycle.cmake")
      add_test(NAME "cryostudio::plate_e2e_loop_secondary_cycle"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-loop-secondary-cycle.design.json"
                       "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_cycle_t1.json"
                       "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_cycle_t4.json"
                       -DEXPECT_ITER=6
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary_cycle.cmake")
      set_tests_properties("cryostudio::plate_e2e_loop_secondary_cycle" PROPERTIES
        LABELS "app;coolprop"
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
    endif()

    # E15/M4 (D-E15-8): the pump-curve CLI gate — the MCA-28 % brine setpoint loop with a pump
    # curve (fixed-40 bisection on ln ṁ), thread byte-replay 1 vs 4 + rerun, the cost pin
    # (plateSolves == 40), the pump-heat arm, the 12 mm pressure-floor trial on the setpoint
    # fixture and the shutoff-head refusal (plate_e2e_loop_secondary_curve.cmake).
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary_curve.cmake")
      add_test(NAME "cryostudio::plate_e2e_loop_secondary_curve"
               COMMAND "${CMAKE_COMMAND}"
                       "-DEXE=$<TARGET_FILE:cryostudio>"
                       "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-loop-secondary-curve.design.json"
                       "-DSETPOINT=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-loop-secondary-setpoint.design.json"
                       "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_curve_t1.json"
                       "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_loop_secondary_curve_t4.json"
                       -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_loop_secondary_curve.cmake")
      set_tests_properties("cryostudio::plate_e2e_loop_secondary_curve" PROPERTIES
        LABELS "app;coolprop"
        TIMEOUT 900
        ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
    endif()

    # E15/M0 (D-E15-16): the coolant-fluid CLI gate — the MEG-30 % single-phase channels fixture
    # through the store path with the authored CoolantFluidSpec, thread byte-replay 1 vs 4 and the
    # dome-less warning shape (plate_e2e_coolant.cmake).
    add_test(NAME "cryostudio::plate_e2e_coolant_meg30"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-m0-meg30-channels.design.json"
                     "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_coolant_t1.json"
                     "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_coolant_t4.json"
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_coolant.cmake")
    set_tests_properties("cryostudio::plate_e2e_coolant_meg30" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
    # The 1200 W twin of the same fixture: the wall crosses MEG's Tmax (373.15 K) and the prep-owned
    # remap must raise exactly COOLANT_TABLE_CEILING (acceptance (vii), the positive half).
    # E18 2D.6: the twin was 600 W at 0.02 kg/s; under the 2D model (e7-sp-native-1.0.0) that wall
    # stays under 373.15 K (die 398.23 K, no ceiling), so power and flow both double: the peak wall
    # is 426.39 K, and the bulk rise (8.24 K) stays inside the 10 K minimum table span, which
    # box-only body power does not widen (a higher power alone at 0.02 kg/s raises SP_PROPS_RANGE).
    add_test(NAME "cryostudio::plate_e2e_coolant_ceiling"
             COMMAND "${CMAKE_COMMAND}"
                     "-DEXE=$<TARGET_FILE:cryostudio>"
                     "-DFIXTURE=${CMAKE_SOURCE_DIR}/tests/fixtures/plate-e15-m0-meg30-ceiling.design.json"
                     "-DOUT1=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_coolant_ceiling_t1.json"
                     "-DOUT2=${CMAKE_CURRENT_BINARY_DIR}/plate_e2e_coolant_ceiling_t4.json"
                     -DEXPECT_CEILING=ON
                     -P "${CMAKE_CURRENT_SOURCE_DIR}/plate_e2e_coolant.cmake")
    set_tests_properties("cryostudio::plate_e2e_coolant_ceiling" PROPERTIES
      LABELS "app;coolprop"
      ENVIRONMENT "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

    # E15/M0: --check-coolant-table on the MEG-30 % spec (CoolProp lane; the ok=1 verdict with the
    # realized freeze point is the property-source gate artefact the status table pins — the WHOLE
    # verdict line is matched, Tsat, freezeT and the warning count included; swarm review (11)).
    add_test(NAME "cryostudio::coolant_table_meg30"
             COMMAND cryostudio --check-coolant-table
                     "${CMAKE_SOURCE_DIR}/tests/fixtures/coolant-meg30.fluid.json"
                     "${CMAKE_CURRENT_BINARY_DIR}/coolant_table_meg30.json")
    set_tests_properties("cryostudio::coolant_table_meg30" PROPERTIES
      LABELS "app;coolprop"
      PASS_REGULAR_EXPRESSION "coolant-table: ok=1 fluid=INCOMP::MEG-30% n=64 Tsat=373\\.1[0-9]* freezeT=258\\.574222 warnings=1")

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
