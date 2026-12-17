# E19 alpha spike (E19.a1): a test-only prototype of resolved laminar coolant flow. Nothing here
# is merged; see README.md. Configured only with -DCRYO_BUILD_E19_SPIKE=ON (native/CMakeLists.txt).
#
# The source list grows with the build steps of the alpha plan (section 7); each step adds the
# files it builds.
add_executable(e19_alpha
  main.cpp common.cpp geometry.cpp mac.cpp bicgstab.cpp poisson.cpp energy.cpp momentum.cpp projection.cpp fieldio.cpp checks.cpp)
target_sources(e19_alpha PRIVATE bench.cpp)
target_sources(e19_alpha PRIVATE simplec.cpp)
target_sources(e19_alpha PRIVATE seam.cpp)
target_include_directories(e19_alpha PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_SOURCE_DIR}/libs/conduction/src")   # thread_pool.hpp, cpu_threads.hpp, faces.hpp,
                                                # assemble.hpp, cg_cpu.hpp (cpu_scaling_bench precedent)
target_link_libraries(e19_alpha PRIVATE cryo_plate)   # PUBLIC: cryo_core, cryo_conduction, cryo_cycle
target_compile_definitions(e19_alpha PRIVATE "E19A_GIT_SHA=\"${CRYO_GIT_SHA}\"")
if(WIN32)
  target_link_libraries(e19_alpha PRIVATE psapi)     # GetProcessMemoryInfo for --rss-file
endif()
cryo_target_warnings(e19_alpha)
cryo_fp_strict(e19_alpha)

if(CRYO_BUILD_TESTS)
  add_test(NAME "e19alpha::smoke" COMMAND e19_alpha check --which smoke)
  set_tests_properties("e19alpha::smoke" PROPERTIES LABELS "e19spike" TIMEOUT 300)
endif()
