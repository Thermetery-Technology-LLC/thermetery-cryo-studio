# libs/app — the native application layer: builder graph + document reification (graph_io),
# graph→SystemSpec compilation, canned demos, application state transitions, display units,
# and P-h scale presentation.
#
# Layering: graph compilation and application state stay outside the numerical engine.
# cryo_core supplies shared types and the DesignFile contract but does not reify the builder
# graph. cryo_app links cryo_core (+ cryo_props_headers for SaturationDome/FluidInfo types)
# and never links CoolProp, GPU, or ImGui, keeping this layer testable without a window.
#
# Contract headers (include/cryo/app/{graph_types,app_state}.hpp) are [F]-owned — same rule
# as cryo/types.hpp. Do not modify them in port work.

add_library(cryo_app_headers INTERFACE)
target_include_directories(cryo_app_headers INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
# E18 2A.2: app_state.hpp holds the persisted plate.generator block as a
# cryo::plate::ColdPlateSpec (spec 2A's data model), so the plate headers are part of the app's
# public interface (headers only; the library link stays PRIVATE below).
target_link_libraries(cryo_app_headers INTERFACE cryo_core_headers cryo_props_headers cryo_plate_headers)

# --------------------------------------------------------------------------------------------
# cryo_app (N5.0) — STATIC. Sources land per module (EXISTS-guarded, plate-skeleton idiom) so
# the tree configures + builds green while executor ports land in parallel.
# --------------------------------------------------------------------------------------------
set(_app_sources "")
foreach(_s
    graph_types   # PART_PORTS/defaultPartData/kindOf tables ([F], with the contract headers)
    condenser_thermal # pure condenser editor state machine (web domain mirror)
    units         # src/ui/units.ts port (display-only conversions + en-US formatting)
    csv_format    # E17 1C.2: the one CSV writer (dependency-free, beside units)
    run_record    # E18 2E.1: run history records, deltas, run_records CSV, .cryoruns sidecar
    demos         # src/store/demos.ts port (2 canned designs, verbatim)
    compile       # src/domain/graph/compile.ts port (error strings verbatim — test contract)
    graph_io      # DesignFile-document graph reification + patch-back (document-preserving)
    app_state     # application state transitions and persistence composition
    edit_history  # E17 1B.1: DocumentHistory (one undo history for the whole design)
    geometry_document # native embedded geometry and revision-aware component identities
    project_file_io # encode-before-write, atomic native project file replacement
    plate_document_patch # ownership-aware persisted plate merge
    result_presentation # shared Results/Workshop pure presentation selectors
    plate_channel_context # Plate E1 result -> owning cycle/TXV presentation context
    ph_scale      # src/ui/results/phScale.ts port (N5.3)
    builder_layout      # N6.1: canvas geometry (node metrics/pins/smoothstep/fitView/hit-test)
    builder_interaction # N6.1: canvas interaction state machine (select/drag/wire/pan/zoom)
    plate_material      # ControlsPanel material catalog/editor policy
    plate_geometry      # N7: src/ui/platelab/geometry.ts port (ported subset — see contract)
    plate_field_view    # E16 physical-coordinate field access, uniform adapter
    plate_backend_contract # E16 structured preparation and revision-scoped jobs
    loadmap             # N7: LoadMapEditor.tsx non-rendering half (layout/drag/list/preset)
    voxel_advisor       # E14 (D-E14-24): pure recommendVoxelSize offer (native-only)
    host_memory         # E19 no-cap: the per-run host memory budget (reads the machine)
    plate_loop_config   # E13/P2 (D-E13-17): persisted plate.loop block + station instantiation (native-only)
    body_material       # E13/P2 (D-E13-18): body-material catalog (Inherit/Cu/Al/Si/Custom; native-only)
    # ---- N8 Workshop 3D (EXISTS-guarded skeleton; lanes drop files, never edit this list).
    # vec_math / tubes/gauges / tubes/tubeParams are header-only (no .cpp entries).
    workshop_state          # W1: workshopStore.ts port (sanitize/syncToGraph/actions)
    tubes/curves            # R1: three.js Curve/LineCurve3/CurvePath subset + ArcCurve3
    tubes/routeMath         # R1: buildRoute (statement-for-statement)
    tubes/resolveRoute      # R2
    tubes/routeSync         # R2
    tubes/writeback         # R2: deriveLineSpec + debounced writeback (M11 seam)
    tubes/defaultRoute      # R3
    tubes/deckHeights       # R2
    tubes/collision         # R3
    tubes/deleteTube        # R2
    tubes/portPose          # R2
    workshop/parts          # V2: PORT_ANCHORS + footprints (data verbatim)
    workshop/primitives     # V2: PrimitiveSpec tables + three.js-order tessellators
    workshop/temp_scale     # V2
    workshop/scene          # U1a: buildSceneList → DisplayList (determinism seam)
    workshop/camera         # U1a
    workshop/pick           # U1a
    workshop/interaction    # U1a: gesture state machine
    workshop/gizmo_transform # U1a
    workshop/hud_format     # U1a
    workshop/workshop_live) # R2: classifyEdges + liveEdgeValues + partTint
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/${_s}.cpp")
    list(APPEND _app_sources "src/${_s}.cpp")
  endif()
endforeach()

add_library(cryo_app STATIC ${_app_sources})
target_include_directories(cryo_app
  PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
# design_file.hpp is a private core header; graph_io/app_state reach it through this include
# path (the symbols are compiled into libcryo_core.a). Mirrors cryo_plate → conduction/src.
target_include_directories(cryo_app PRIVATE "${CMAKE_SOURCE_DIR}/libs/core/src")
# cryo_plate (COOLPROP-free) supplies the N7 load-map presets (cryo::plate::loadPresets) that
# the loadmap module's applyPreset consumes — the same engine/plate → UI dependency the web
# LoadMapEditor.tsx has. The library link is PRIVATE, so downstream consumers link cryo_plate.a
# (resolving loadPresets) as a link detail. One cryo_plate type is public since E18 2A.2:
# app_state.hpp's ColdPlateGeneratorBlock holds a cryo::plate::ColdPlateSpec, so the plate
# HEADERS (cryo_plate_headers, include path only) are PUBLIC.
target_link_libraries(cryo_app
  PUBLIC cryo_core cryo_props_headers cryo_plate_headers
  PRIVATE nlohmann_json cryo_plate)
cryo_target_warnings(cryo_app)
cryo_fp_strict(cryo_app)

# --------------------------------------------------------------------------------------------
# ctests — one binary per module (props/conduction/plate idiom). A test is wired only once its
# file exists, so the skeleton builds green before each port lands. CRYO_VALIDATION_DIR gives
# the demo/design round-trip tests the web-generated fixtures (D-N7).
# --------------------------------------------------------------------------------------------
if(CRYO_BUILD_TESTS)
  set(_app_test_env "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")

  foreach(_t
      graph_types condenser_thermal units csv_format demos compile graph_io engine_coordinator app_state geometry_document document_revision project_file_io
      edit_history                      # E17 1B.1: the document undo history
      run_record                        # E18 2E.1: run history records and the sidecar
      cold_plate_state                  # E18 2A.3: create, apply and carry (spec 2A test 4)
      result_presentation plate_channel_context ph_scale
      builder_layout builder_interaction plate_material plate_geometry plate_field_view plate_backend_contract loadmap
      voxel_advisor                     # E14 (D-E14-24)
      host_memory                       # E19 no-cap: the per-run host memory budget
      plate_loop_config body_material   # E13/P2 (native-only lanes; EXISTS-guarded)
      secondary_loop_config             # E15/M1 (D-E15-11): plate.loop.{fluid,lines,pump,sink}
      # ---- N8 Workshop 3D (flat tests/<name>_test.cpp; EXISTS-guarded like the sources).
      vec_math workshop_state
      curves routeMath resolveRoute routeSync writeback defaultRoute deckHeights collision
      deleteTube portPose gauges tubeParams
      parts primitives temp_scale scene camera pick interaction gizmo_transform hud_format
      workshop_live)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${_t}_test.cpp")
      continue()
    endif()
    add_executable(app_${_t}_test tests/${_t}_test.cpp)
    target_link_libraries(app_${_t}_test PRIVATE cryo_app cryo_test_support nlohmann_json)
    target_include_directories(app_${_t}_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/core/src")
    cryo_target_warnings(app_${_t}_test)
    cryo_fp_strict(app_${_t}_test)
    add_test(NAME "app::${_t}" COMMAND app_${_t}_test)
    set_tests_properties("app::${_t}" PROPERTIES
      LABELS "cpu;app"
      ENVIRONMENT "${_app_test_env}")
  endforeach()

  # E19 no-cap: the budget override is read once per process, so the environment case is its
  # own registration of the same binary.
  if(TARGET app_host_memory_test)
    add_test(NAME "app::host_memory_environment" COMMAND app_host_memory_test --environment)
    set_tests_properties("app::host_memory_environment" PROPERTIES
      LABELS "cpu;app"
      ENVIRONMENT "${_app_test_env};CRYO_HOST_MEMORY_BYTES=12345")
  endif()

  # E8β (review presets MINOR-1): the loadmap test pins the preset-slab clamp AGAINST the engine's
  # ihsSpreadRatio, so it needs cryo_plate's headers (a PRIVATE dep of cryo_app — not inherited).
  if(TARGET app_loadmap_test)
    target_link_libraries(app_loadmap_test PRIVATE cryo_plate)
  endif()

  # E9/α (D-E9-6): the plate-material test gates the compiled presets against the native-owned
  # provenance manifest native/tests/fixtures/plateMaterials.json via
  # CRYO_PLATE_MATERIALS_MANIFEST (the CRYO_CONTACT_MANIFEST env convention). E17 W2 copied it
  # from the frozen web file on 2026-11-24; the web keeps its own copy and nothing here reads src/.
  if(TARGET app_plate_material_test)
    set_tests_properties("app::plate_material" PROPERTIES
      ENVIRONMENT "${_app_test_env};CRYO_PLATE_MATERIALS_MANIFEST=${CRYO_NATIVE_FIXTURES_DIR}/plateMaterials.json")
  endif()

  # D-V4-2 (v0.4 review lens-2 MINOR-1): the app_state test pins the design-file reader's
  # over-INT64_MAX saturation AGAINST the engine's MAX_STRUCTURAL_CELLS (the reader duplicates the
  # ceiling because cryo_core cannot include cryo_plate — this test is the functional tie).
  if(TARGET app_app_state_test)
    target_link_libraries(app_app_state_test PRIVATE cryo_plate)
  endif()
  if(TARGET app_geometry_document_test)
    target_link_libraries(app_geometry_document_test PRIVATE cryo_plate)
  endif()
  # E18 2A.3: the cold-plate state test calls generateColdPlate and generateSamplePlate directly.
  if(TARGET app_cold_plate_state_test)
    target_link_libraries(app_cold_plate_state_test PRIVATE cryo_plate)
  endif()
  # E18 2B.3: the port-probe cases build their meshes with cryo::plate::generateWaterblockMesh and
  # check the probed boxes through cryo::plate::resolveChannelPorts on a voxelized plate.
  if(TARGET app_plate_geometry_test)
    target_link_libraries(app_plate_geometry_test PRIVATE cryo_plate)
  endif()
endif()
