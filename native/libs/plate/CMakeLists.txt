# libs/plate — the E1 cold-plate CHT lab (N4): geometry ports (voxelize rasterizer, label,
# geodesic, sample, stl), the per-channel two-phase physics (satTable interp, correlations,
# wallFlux, march, hField, flowSplit), and the coupled steady CHT orchestrator (couple, N4.3).
#
# Native-owned implementation in namespace cryo::plate. Everything is f64 (double); mesh
# positions stay f32 (TriangleMesh). Deterministic FP (cryo_fp_strict: fp-contract off + canary)
# is enforced throughout, with native reference fixtures covering the module contracts.
#
# Reuse (do NOT re-port):
#   - classifyVoids / collectBoundaryFaces / findLoadedCells : cryo_conduction (faces.cpp),
#     covered by native/tests/fixtures/modules/voxelize/. couple.cpp consumes them
#     through the conduction src header (private include path below).
#   - solveConduction / ConductionBackend / makeConductionBackend : cryo_conduction public API.
#   - SatTable / plate contract DTOs : cryo_core (cryo/types.hpp).
# COOLPROP-FREE: the plate lab never links CoolProp. The satTable module re-ports the interp
#   half (SatSample/SatInterp) — the *build* (buildSatTable) lives in cryo_props and is only
#   used by the worker/caller; the native module and couple fixtures embed SatTable verbatim.

add_library(cryo_plate_headers INTERFACE)
target_include_directories(cryo_plate_headers INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cryo_plate_headers INTERFACE cryo_core_headers)

# --------------------------------------------------------------------------------------------
# cryo_plate (N4.1/N4.2/N4.3) — STATIC. Sources land per module; the skeleton ships compiling
# stubs so the tree configures + builds green from foundation day one (stub ctests fail as
# expected until each module is ported).
# --------------------------------------------------------------------------------------------
add_library(cryo_plate STATIC
  # N4.1 geometry
  src/stl.cpp
  src/sample.cpp
  src/voxelize.cpp
  src/adaptive_geometry.cpp
  src/adaptive_channels.cpp
  # E18/2A parametric cold-plate generator (ColdPlateSpec -> closed mesh + derived port bands)
  src/cold_plate_generator.cpp
  # E18/2C thin-feature measurement (paired ray probes on the plate mesh, grid-independent)
  src/thin_features.cpp
  src/channels/geodesic.cpp
  src/channels/label.cpp
  # N4.2 physics
  src/channels/satTable.cpp
  src/channels/correlations.cpp
  # E12 jet-impingement effective-CHF multiplier (src/engine/plate/channels/jetChf.ts)
  src/channels/jetChf.cpp
  src/channels/wallFlux.cpp
  src/channels/march.cpp
  src/channels/hField.cpp
  src/channels/flowSplit.cpp
  src/channels/warnings.cpp
  # N4.3 coupled CHT
  src/channels/couple.cpp
  # E7β single-phase (waterblock) channel mode (src/engine/plate/channels/singlePhase/*.ts)
  src/channels/singlePhase/liquidTable.cpp
  src/channels/singlePhase/march.cpp
  src/channels/singlePhase/hField.cpp
  src/channels/singlePhase/flowSplit.cpp
  src/channels/singlePhase/warnings.cpp
  src/channels/singlePhase/couple.cpp
  src/channels/singlePhase/duct.cpp
  # E7ζ supercritical sCO2 channel mode (src/engine/plate/channels/supercritical/*.ts — EXPERIMENTAL)
  src/channels/supercritical/scTable.cpp
  src/channels/supercritical/jackson.cpp
  src/channels/supercritical/march.cpp
  src/channels/supercritical/hField.cpp
  src/channels/supercritical/flowSplit.cpp
  src/channels/supercritical/warnings.cpp
  src/channels/supercritical/couple.cpp
  # E4/P2 flooded pool-boiling closure (src/engine/plate/flooded/{robin,index,warnings}.ts)
  src/flooded.cpp
  # E4/P3 M2 level-from-charge inverse (src/engine/plate/flooded/level.ts)
  src/level.cpp
  # E7α bath family closure + IPA liquid table (src/engine/plate/bath/*.ts)
  src/bath.cpp
  src/bath_ipa_props.cpp
  # E7ε fluid registry + embedded saturation tables (src/engine/plate/bath/{fluids,bathSatTable}.ts)
  src/bath_fluids.cpp
  src/bath_sat_table.cpp
  # E7γ TEC (Peltier) stage (src/engine/plate/tec/*.ts)
  src/tec.cpp
  # N3.A full plate orchestrator (runPlateSim port)
  src/simulate.cpp
  src/adaptive_plate.cpp
  src/adaptive_pool.cpp
  src/adaptive_rebind.cpp
  # E9 transient composition root and focused deterministic internal units.
  src/transient_profile_schedule.cpp
  src/transient_frames.cpp
  src/transient_pool_dynamics.cpp
  src/transient_step.cpp
  src/transient.cpp
  src/adaptive_plate_transient.cpp
  # D-V5-1 solve-for FEASIBILITY policy, single-sourced (lifted from simulate.cpp anon ns)
  src/solve_for.cpp
  # N3.1 design → PlateSimInput lowering (store→worker port; consumes cryo_core DesignFile)
  src/design_lower.cpp
  # N4.4 CPU-side viz helpers (color ramps, surface voxels, LUT)
  src/viz.cpp
  # N7 load-map presets (src/engine/plate/presets.ts port)
  src/presets.cpp
  # E5β TIM/IHS contact-stack materials table (src/engine/plate/contactMaterials.ts port)
  src/contact_materials.cpp)
target_include_directories(cryo_plate
  PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
# Reuse the already-ported void/face geometry from cryo_conduction. faces.hpp is a private
# conduction header; couple.cpp reaches it through this include path (the symbols are compiled
# into libcryo_conduction.a). Mirrors how cryo_props includes its own src/ locals.
target_include_directories(cryo_plate PRIVATE "${CMAKE_SOURCE_DIR}/libs/conduction/src")
# cryo_cycle for the E1 march's per-bin lineLoss (singlePhaseDP/twoPhaseDP/ziviMeanDensity,
# design R3). cryo_cycle is a STATIC lib whose CoolProp dependency lives only in cycle.cpp
# (solveSystem); the plate lib never references solveSystem, so the linker pulls only the pure
# lineLoss objects and cryo_plate stays COOLPROP-free.
target_link_libraries(cryo_plate PUBLIC cryo_core cryo_conduction cryo_cycle)
cryo_target_warnings(cryo_plate)
cryo_fp_strict(cryo_plate)

# --------------------------------------------------------------------------------------------
# ctests — one test binary per module family (matches the existing props/conduction idiom).
# Each binary loops its native reference fixtures (native/tests/fixtures/modules/<module>/) via
# cryo_test_support and applies the N4 tolerance table (design v3alpha-native-app.md §2.3).
# The whole block is TEST-guarded. CRYO_VALIDATION_DIR remains exported for system consumers;
# module fixtures resolve through the configured CRYO_NATIVE_FIXTURES_DIR.
# --------------------------------------------------------------------------------------------
if(CRYO_BUILD_TESTS)
  set(_plate_test_env "CRYO_VALIDATION_DIR=${CRYO_VALIDATION_DIR}")
  add_executable(plate_adaptive_publication_test tests/adaptive_publication_test.cpp)
  target_link_libraries(plate_adaptive_publication_test PRIVATE cryo_plate)
  cryo_target_warnings(plate_adaptive_publication_test)
  cryo_fp_strict(plate_adaptive_publication_test)
  add_test(NAME "plate::adaptive_publication" COMMAND plate_adaptive_publication_test)
  set_tests_properties("plate::adaptive_publication" PROPERTIES LABELS "cpu;plate;adaptive")
  add_executable(plate_adaptive_rebind_test tests/adaptive_rebind_test.cpp)
  target_link_libraries(plate_adaptive_rebind_test PRIVATE cryo_plate)
  cryo_target_warnings(plate_adaptive_rebind_test)
  cryo_fp_strict(plate_adaptive_rebind_test)
  add_test(NAME "plate::adaptive_rebind" COMMAND plate_adaptive_rebind_test)
  set_tests_properties("plate::adaptive_rebind" PROPERTIES LABELS "cpu;plate;adaptive")
  add_executable(plate_adaptive_pool_test tests/adaptive_pool_test.cpp)
  target_link_libraries(plate_adaptive_pool_test PRIVATE cryo_plate)
  cryo_target_warnings(plate_adaptive_pool_test)
  cryo_fp_strict(plate_adaptive_pool_test)
  add_test(NAME "plate::adaptive_pool" COMMAND plate_adaptive_pool_test)
  set_tests_properties("plate::adaptive_pool" PROPERTIES LABELS "cpu;plate;adaptive")
  add_executable(plate_adaptive_transient_test tests/adaptive_plate_transient_test.cpp)
  target_link_libraries(plate_adaptive_transient_test PRIVATE cryo_plate)
  cryo_target_warnings(plate_adaptive_transient_test)
  cryo_fp_strict(plate_adaptive_transient_test)
  add_test(NAME "plate::adaptive_transient" COMMAND plate_adaptive_transient_test)
  set_tests_properties("plate::adaptive_transient" PROPERTIES LABELS "cpu;plate;adaptive")


  # name -> source file (module-family test binaries). Each real golden test is authored
  # independently of the port (the gate must not be gameable by the executor); a test is wired
  # only once its file exists, so the skeleton builds green before the gates land.
  foreach(_t
      stl voxelize adaptive_geometry adaptive_channels label geodesic
      satTable correlations jet_chf wallFlux march hField flowSplit
      couple couple_invariants system viz e2e_design design_lower_coolant presets
      robin flooded flooded_golden level jet_seam
      singlephase_unit supercritical_unit solvefor ihs transient transient_helpers
      source_body component_body discretization adaptive_plate
      heat_region load_face   # E14 (EXISTS-guarded: lanes drop files without editing this list)
      duct                    # E18/2D
      thin_features           # E18/2C
      cold_plate_generator    # E18/2A
      host_memory_admission   # E19 no-cap: the engine's host memory admission
      single_solve_note)      # E19 run window: which paths report kSingleSolveProgressNote
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/${_t}_test.cpp")
      continue()
    endif()
    add_executable(plate_${_t}_test tests/${_t}_test.cpp)
    target_link_libraries(plate_${_t}_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_${_t}_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/core/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_${_t}_test)
    cryo_fp_strict(plate_${_t}_test)
    add_test(NAME "plate::${_t}" COMMAND plate_${_t}_test)
    set_tests_properties("plate::${_t}" PROPERTIES
      LABELS "cpu;plate"
      ENVIRONMENT "${_plate_test_env}")
  endforeach()

  if(CRYO_BUILD_GPU)
    add_test(NAME "gpu::plate_component_body_parity" COMMAND plate_component_body_test --gpu)
    set_tests_properties("gpu::plate_component_body_parity" PROPERTIES
      LABELS "gpu;plate" SKIP_RETURN_CODE 125 ENVIRONMENT "${_plate_test_env}")
  endif()

  # N4.3 (b)+(c): coupled solve on the GPU-f64 backend vs CPU, cross-backend toleranced. Label
  # "gpu" — runs LOCALLY on the dev GPU only (excluded from CI via the testPreset gpu filter),
  # like the N1.3 conduction GPU gates. Only built with CRYO_BUILD_GPU (the Vulkan path).
  if(CRYO_BUILD_GPU AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/couple_gpu_parity_test.cpp")
    add_executable(plate_couple_gpu_parity_test tests/couple_gpu_parity_test.cpp)
    target_link_libraries(plate_couple_gpu_parity_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_couple_gpu_parity_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_couple_gpu_parity_test)
    cryo_fp_strict(plate_couple_gpu_parity_test)
    add_test(NAME "gpu::plate_couple_parity" COMMAND plate_couple_gpu_parity_test)
    set_tests_properties("gpu::plate_couple_parity" PROPERTIES
      LABELS "gpu;plate"
      SKIP_RETURN_CODE 125
      ENVIRONMENT "${_plate_test_env}")
    # The standalone Chebyshev path had the same repeatability failure as MG.
    add_test(NAME "gpu::plate_couple_cheb_parity" COMMAND plate_couple_gpu_parity_test)
    set_tests_properties("gpu::plate_couple_cheb_parity" PROPERTIES
      LABELS "gpu;plate"
      SKIP_RETURN_CODE 125
      ENVIRONMENT "${_plate_test_env};CRYO_GPU_PRECOND=cheb")
  endif()

  # E14/M2 acceptance (x) SECOND HALF: a +z FACE LOAD on the GPU-f64 conduction backend vs CPU.
  # plate::load_face carries the lane but is cpu-labelled, so the GPU half of (x) had never run.
  # Same gating as the couple parity gate above (label "gpu", local dev GPU only), plus
  # SKIP_RETURN_CODE 125 — the N1.3 convention — so a box without a shaderFloat64 device
  # registers SKIPPED rather than silently passing.
  if(CRYO_BUILD_GPU AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/load_face_gpu_parity_test.cpp")
    add_executable(plate_load_face_gpu_parity_test tests/load_face_gpu_parity_test.cpp)
    target_link_libraries(plate_load_face_gpu_parity_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_load_face_gpu_parity_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_load_face_gpu_parity_test)
    cryo_fp_strict(plate_load_face_gpu_parity_test)
    add_test(NAME "gpu::plate_load_face_parity" COMMAND plate_load_face_gpu_parity_test)
    set_tests_properties("gpu::plate_load_face_parity" PROPERTIES
      LABELS "gpu;plate"
      SKIP_RETURN_CODE 125
      ENVIRONMENT "${_plate_test_env}")
  endif()

  # E1 CoolProp system parity (plate-e1-sample-r134a): the satTableBuild path — builds the R134a
  # saturation table via cryo_props (CoolProp) and gates the coupled solve vs the wasm-cpu oracle.
  # Links CoolProp, so built only with CRYO_BUILD_COOLPROP (the plate lab itself stays COOLPROP-free).
  if(CRYO_BUILD_COOLPROP AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/e1_coolprop_test.cpp")
    add_executable(plate_e1_coolprop_test tests/e1_coolprop_test.cpp)
    target_link_libraries(plate_e1_coolprop_test PRIVATE cryo_plate cryo_props cryo_test_support nlohmann_json)
    target_include_directories(plate_e1_coolprop_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_e1_coolprop_test)
    cryo_fp_strict(plate_e1_coolprop_test)
    add_test(NAME "plate::e1_coolprop" COMMAND plate_e1_coolprop_test)
    set_tests_properties("plate::e1_coolprop" PROPERTIES
      LABELS "cpu;plate;coolprop"
      ENVIRONMENT "${_plate_test_env}")
  endif()

  # E4/P2 flooded-pool system parity (plate-flooded-r134a): CoolProp-built R134a table, native
  # flooded closure vs the wasm-cpu oracle under NATIVE_GATES, plus the design→case lowering
  # equivalence for validation/designs/plate-flooded.design.json (the e2e_design flooded twin).
  if(CRYO_BUILD_COOLPROP AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/flooded_coolprop_test.cpp")
    add_executable(plate_flooded_coolprop_test tests/flooded_coolprop_test.cpp)
    target_link_libraries(plate_flooded_coolprop_test PRIVATE cryo_plate cryo_props cryo_test_support nlohmann_json)
    target_include_directories(plate_flooded_coolprop_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_flooded_coolprop_test)
    cryo_fp_strict(plate_flooded_coolprop_test)
    add_test(NAME "plate::flooded_coolprop" COMMAND plate_flooded_coolprop_test)
    set_tests_properties("plate::flooded_coolprop" PROPERTIES
      LABELS "cpu;plate;coolprop"
      ENVIRONMENT "${_plate_test_env}")
  endif()

  # E7α bath-family system parity (plate-bath-ln2-pot / -overdriven / -dryice) + embedded IPA-table
  # parity (review F8). Split gating (review contracts#7): the naturalConvection (dry-ice) case uses
  # the native IPA table twin (bath_ipa_props, no CoolProp) and checkIpaTableParity is pure, so the
  # test is registered UNCONDITIONALLY and always gates those. ONLY the two nucleatePool cases need a
  # CoolProp Nitrogen table (satTableBuild); CRYO_BUILD_COOLPROP gates that path alone — it links
  # cryo_props and defines CRYO_BUILD_COOLPROP so the test builds/runs the Nitrogen cases, and skips
  # them (running dry-ice + IPA parity only) in a CoolProp-off preset.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/bath_golden_test.cpp")
    add_executable(plate_bath_golden_test tests/bath_golden_test.cpp)
    target_link_libraries(plate_bath_golden_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_bath_golden_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    if(CRYO_BUILD_COOLPROP)
      target_link_libraries(plate_bath_golden_test PRIVATE cryo_props)
      target_compile_definitions(plate_bath_golden_test PRIVATE CRYO_BUILD_COOLPROP)
    endif()
    cryo_target_warnings(plate_bath_golden_test)
    cryo_fp_strict(plate_bath_golden_test)
    add_test(NAME "plate::bath_golden_test" COMMAND plate_bath_golden_test)
    if(CRYO_BUILD_COOLPROP)
      set_tests_properties("plate::bath_golden_test" PROPERTIES
        LABELS "cpu;plate;coolprop"
        ENVIRONMENT "${_plate_test_env}")
    else()
      set_tests_properties("plate::bath_golden_test" PROPERTIES
        LABELS "cpu;plate"
        ENVIRONMENT "${_plate_test_env}")
    endif()
  endif()

  # E7β single-phase (waterblock) system parity gate (plate-sp-waterblock). Single-phase uses
  # CoolProp Water, so the whole test is CRYO_BUILD_COOLPROP-gated (the simple case). Registered
  # UNCONDITIONALLY so the cryoparity delegated-owner→registered-ctest gate is satisfied; a
  # CoolProp-off build skips the body (returns 0). Links cryo_props + defines CRYO_BUILD_COOLPROP
  # when available (the flooded_coolprop precedent, but the whole test rather than a split path).
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/singlephase_golden_test.cpp")
    add_executable(plate_singlephase_golden_test tests/singlephase_golden_test.cpp)
    target_link_libraries(plate_singlephase_golden_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_singlephase_golden_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    if(CRYO_BUILD_COOLPROP)
      target_link_libraries(plate_singlephase_golden_test PRIVATE cryo_props)
      target_compile_definitions(plate_singlephase_golden_test PRIVATE CRYO_BUILD_COOLPROP)
    endif()
    cryo_target_warnings(plate_singlephase_golden_test)
    cryo_fp_strict(plate_singlephase_golden_test)
    add_test(NAME "plate::singlephase_golden_test" COMMAND plate_singlephase_golden_test)
    if(CRYO_BUILD_COOLPROP)
      set_tests_properties("plate::singlephase_golden_test" PROPERTIES
        LABELS "cpu;plate;coolprop"
        ENVIRONMENT "${_plate_test_env}")
    else()
      set_tests_properties("plate::singlephase_golden_test" PROPERTIES
        LABELS "cpu;plate"
        ENVIRONMENT "${_plate_test_env}")
    endif()
  endif()

  # E7ζ supercritical (sCO2) system parity gate (plate-sc-sco2). Supercritical uses CoolProp CO2,
  # so the body is CRYO_BUILD_COOLPROP-gated (the sp pattern). Registered UNCONDITIONALLY so the
  # cryoparity delegated-owner→registered-ctest gate is satisfied; a CoolProp-off build skips.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/supercritical_golden_test.cpp")
    add_executable(plate_supercritical_golden_test tests/supercritical_golden_test.cpp)
    target_link_libraries(plate_supercritical_golden_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_supercritical_golden_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    if(CRYO_BUILD_COOLPROP)
      target_link_libraries(plate_supercritical_golden_test PRIVATE cryo_props)
      target_compile_definitions(plate_supercritical_golden_test PRIVATE CRYO_BUILD_COOLPROP)
    endif()
    cryo_target_warnings(plate_supercritical_golden_test)
    cryo_fp_strict(plate_supercritical_golden_test)
    add_test(NAME "plate::supercritical_golden_test" COMMAND plate_supercritical_golden_test)
    if(CRYO_BUILD_COOLPROP)
      set_tests_properties("plate::supercritical_golden_test" PROPERTIES
        LABELS "cpu;plate;coolprop"
        ENVIRONMENT "${_plate_test_env}")
    else()
      set_tests_properties("plate::supercritical_golden_test" PROPERTIES
        LABELS "cpu;plate"
        ENVIRONMENT "${_plate_test_env}")
    endif()
  endif()

  # E7α bath off-nominal / honesty-warning unit coverage (review contracts#2/#3/#4, parity#2): the
  # native emission of BATH_POURED_AMBIGUOUS (two-optionals), the BATH_IPA_PROPS_RANGE decorate push,
  # and the BATH_OUTER_NOT_CONVERGED byte-pinned message. COOLPROP-FREE (naturalConvection internal
  # IPA table + pure decorate/factory paths), so always registered.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/bath_unit_test.cpp")
    add_executable(plate_bath_unit_test tests/bath_unit_test.cpp)
    target_link_libraries(plate_bath_unit_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_bath_unit_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_bath_unit_test)
    cryo_fp_strict(plate_bath_unit_test)
    add_test(NAME "plate::bath_unit" COMMAND plate_bath_unit_test)
    set_tests_properties("plate::bath_unit" PROPERTIES
      LABELS "cpu;plate"
      ENVIRONMENT "${_plate_test_env}")
  endif()

  # E7γ TEC native model coverage + native↔web parity smoke (E0 direct solve + folded bath). The
  # tec goldens land in γ.3; this pins the transliteration early. COOLPROP-FREE (E0 uniform-h +
  # naturalConvection internal IPA table), so always registered.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/tec_unit_test.cpp")
    add_executable(plate_tec_unit_test tests/tec_unit_test.cpp)
    target_link_libraries(plate_tec_unit_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_tec_unit_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_tec_unit_test)
    cryo_fp_strict(plate_tec_unit_test)
    add_test(NAME "plate::tec_unit" COMMAND plate_tec_unit_test)
    set_tests_properties("plate::tec_unit" PROPERTIES
      LABELS "cpu;plate"
      ENVIRONMENT "${_plate_test_env}")
  endif()

  # E7γ TEC system parity gate (delegated owner plate::tec_golden_test): the three tec goldens vs
  # the web oracle. COOLPROP-FREE (E0 uniform-h + naturalConvection internal IPA table), always
  # registered — the E0/runaway cases + the folded dry-ice bath need no CoolProp table.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/tec_golden_test.cpp")
    add_executable(plate_tec_golden_test tests/tec_golden_test.cpp)
    target_link_libraries(plate_tec_golden_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_tec_golden_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_tec_golden_test)
    cryo_fp_strict(plate_tec_golden_test)
    add_test(NAME "plate::tec_golden_test" COMMAND plate_tec_golden_test)
    set_tests_properties("plate::tec_golden_test" PROPERTIES
      LABELS "cpu;plate"
      ENVIRONMENT "${_plate_test_env}")
  endif()

  # E5β contact-materials data gate: verifies contact_materials.cpp field-for-field
  # (ids/names/k/provenance + defaultIhs + the t/k·1e3 slab unit contract) against the
  # native-owned manifest native/tests/fixtures/contactMaterials.json, so a table edit cannot
  # ship without its provenance record. E17 W2 copied the manifest from the frozen web file on
  # 2026-11-24; the web keeps its own copy and nothing here reads src/. The manifest path
  # arrives via CRYO_CONTACT_MANIFEST (the env convention). COOLPROP-FREE, always registered.
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/contact_materials_test.cpp")
    add_executable(plate_contact_materials_test tests/contact_materials_test.cpp)
    target_link_libraries(plate_contact_materials_test PRIVATE cryo_plate cryo_test_support nlohmann_json)
    target_include_directories(plate_contact_materials_test PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src"
      "${CMAKE_SOURCE_DIR}/libs/conduction/src")
    cryo_target_warnings(plate_contact_materials_test)
    cryo_fp_strict(plate_contact_materials_test)
    add_test(NAME "plate::contact_materials" COMMAND plate_contact_materials_test)
    set_tests_properties("plate::contact_materials" PROPERTIES
      LABELS "cpu;plate"
      ENVIRONMENT "${_plate_test_env};CRYO_CONTACT_MANIFEST=${CRYO_NATIVE_FIXTURES_DIR}/contactMaterials.json")
  endif()

  # Determinism grep-guard: no time()/rand()/std::random/std::chrono in plate solver sources.
  add_test(NAME "plate::determinism_guard"
           COMMAND "${CMAKE_COMMAND}"
                   -DPLATE_SRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}/src
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeterminismGuard.cmake")
  set_tests_properties("plate::determinism_guard" PROPERTIES LABELS "determinism;plate")
  # E19 run window: kSingleSolveProgressNote is reported at one call site only, on every path
  # (plate::single_solve_note covers the paths with fixtures; this scan covers the rest).
  add_test(NAME "plate::single_solve_note_pin"
           COMMAND "${CMAKE_COMMAND}" -DSRC_ROOT=${CMAKE_SOURCE_DIR}/libs
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/single_solve_note_pin.cmake")
  set_tests_properties("plate::single_solve_note_pin" PROPERTIES LABELS "plate")
endif()
