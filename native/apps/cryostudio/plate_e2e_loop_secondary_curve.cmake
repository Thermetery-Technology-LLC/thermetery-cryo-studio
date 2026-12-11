# ============================================================================================
# plate_e2e_loop_secondary_curve.cmake — driver for the E15/M4 pump-curve CLI gate
# (cryostudio::plate_e2e_loop_secondary_curve).
#
# Runs the MCA-28 % brine setpoint loop with a pump CURVE (FIXTURE) through the store path at
# CRYO_HOST_THREADS=1 / --cpu-threads 1 and =4 / 4, byte-compares the canonical loop dumps
# (acceptance (vi): thread byte-replay), reruns at 1 thread for bit-equality, and asserts the
# dump's shape: the operating point after EXACTLY 40 probes, plateSolves == 40 (40 × the
# setpoint fixed-flow run's 1, acceptance (v)), no warning at all and every pressure positive.
# Then four arms on derived designs (every dump removed before its run, required after):
#   heat     — heatToFluid: true ⇒ pumpOutlet + pumpHeatW present, still no warning;
#   floor    — the demo-retarget trial: the SETPOINT fixture (SETPOINT) with 12 mm lines at
#              30 L/min ⇒ LOOP_PRESSURE_BELOW_FLOOR refuses before the manifold, and at
#              22.5 L/min ⇒ it refuses post-solve (return below 0 Pa);
#   shutoff  — a 10 Pa shutoff head under the system curve ⇒ PUMP_CURVE_NO_INTERSECTION;
#   clamp    — zero-length lines at a 30 kPa discharge: the station march clamps and the search
#              closes on the pressure-floor boundary ⇒ the run refuses (ok=0, 40 probes, never
#              the curve runout), led by EITHER the march-floor LOOP_PRESSURE_BELOW_FLOOR row
#              (no pumpCurveResidual in the dump) OR the floor-boundary PUMP_CURVE_NO_INTERSECTION
#              row (its message names the pressure floor). Which of the two leads is the side of
#              the boundary the 40th bisection probe lands on (a 1 Pa discharge change flips it),
#              so the arm accepts the refusal CLASS, as unit check "curve (iv'')" does — E18 [F]
#              ruling 34 (2026-11-24). Any other first code, or an operating point, fails.
# Requires EXE, FIXTURE, SETPOINT; OUT1/OUT2 are the two dump paths.
# ============================================================================================
if(NOT EXE OR NOT FIXTURE OR NOT SETPOINT)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: EXE, FIXTURE and SETPOINT must be set")
endif()

# Every run writes a FRESH dump (swarm review (5)): the dump path is removed first and must exist
# afterwards, and stdout must carry the engine verdict line — a blocker / prep refusal (stderr
# only, no dump) can never pass on a stale file from an earlier run.
function(run_loop design threads out rc_var log_var err_var)
  file(REMOVE "${out}")
  set(ENV{CRYO_HOST_THREADS} "${threads}")
  execute_process(
    COMMAND "${EXE}" --open "${design}" --plate-use-sample --run-plate-loop --cpu-threads ${threads}
            --dump-plate-loop-json "${out}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err)
  if(NOT EXISTS "${out}" OR NOT log MATCHES "plate-e2e: run-plate-loop ok=[01] ")
    message(FATAL_ERROR "plate_e2e_loop_secondary_curve: ${design} did not reach the engine and write ${out} (exit ${rc})\n${log}\n${err}")
  endif()
  set(${rc_var} "${rc}" PARENT_SCOPE)
  set(${log_var} "${log}" PARENT_SCOPE)
  set(${err_var} "${err}" PARENT_SCOPE)
endfunction()

run_loop("${FIXTURE}" 1 "${OUT1}" rc1 log1 err1)
if(NOT rc1 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: first run failed (exit ${rc1})\n${log1}\n${err1}")
endif()
run_loop("${FIXTURE}" 4 "${OUT2}" rc2 log2 err2)
if(NOT rc2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: second run failed (exit ${rc2})\n${log2}\n${err2}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT2}" RESULT_VARIABLE cmp)
if(NOT cmp EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: thread byte-replay FAILED — ${OUT1} != ${OUT2}")
endif()
run_loop("${FIXTURE}" 1 "${OUT1}.rerun.json" rc3 log3 err3)
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT1}" "${OUT1}.rerun.json" RESULT_VARIABLE cmp2)
if(NOT rc3 EQUAL 0 OR NOT cmp2 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the rerun is not bit-equal (exit ${rc3})")
endif()

file(READ "${OUT1}" dump)
foreach(token
    "\"pumpCurveIterations\":40[,}]"
    "\"plateSolves\":40[,}]"
    "\"closureIterations\":1[,}]"
    "\"closureConverged\":true"
    "\"fluid\":\"INCOMP::MCA-28%\"")
  if(NOT dump MATCHES "${token}")
    message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the dump does not match ${token}")
  endif()
endforeach()
if(NOT dump MATCHES "\"pumpCurveResidual\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: no pumpCurveResidual in the dump")
endif()
if(dump MATCHES "\"pumpOutlet\":" OR dump MATCHES "\"pumpHeatW\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: pump-heat fields present without heatToFluid")
endif()
# A functional demo: no warning row of any code, no negative pressure anywhere in the dump.
if(dump MATCHES "\"code\":")
  string(REGEX MATCH "\"code\":\"[A-Z_]+\"" firstCode "${dump}")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the demo must carry no warning (${firstCode})")
endif()
if(dump MATCHES "\"pressure\":-")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: a negative absolute pressure in the demo dump")
endif()

# heat arm
file(READ "${FIXTURE}" design)
string(REPLACE "\"efficiency\": 0.6" "\"efficiency\": 0.6,\n        \"heatToFluid\": true" heatDesign "${design}")
if(heatDesign STREQUAL design)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the heat arm did not rewrite the design")
endif()
file(WRITE "${OUT1}.heat.design.json" "${heatDesign}")
run_loop("${OUT1}.heat.design.json" 1 "${OUT1}.heat.json" rc4 log4 err4)
if(NOT rc4 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the heatToFluid run failed (exit ${rc4})\n${err4}")
endif()
file(READ "${OUT1}.heat.json" heatDump)
if(NOT heatDump MATCHES "\"pumpOutlet\":" OR NOT heatDump MATCHES "\"pumpHeatW\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: heatToFluid did not report pumpOutlet / pumpHeatW")
endif()
if(heatDump MATCHES "\"code\":" OR heatDump MATCHES "\"pressure\":-")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the pump-heat demo must carry no warning and no negative pressure")
endif()

# floor arm: the demo-retarget 12 mm / 30 L/min trial on the setpoint fixture.
file(READ "${SETPOINT}" sp)
string(REPLACE "\"innerDiameter\": 0.019" "\"innerDiameter\": 0.012" spNarrow "${sp}")
if(spNarrow STREQUAL sp)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the floor arm did not rewrite the line diameter")
endif()
file(WRITE "${OUT1}.12mm.design.json" "${spNarrow}")
run_loop("${OUT1}.12mm.design.json" 1 "${OUT1}.12mm.json" rc5 log5 err5)
if(rc5 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the 12 mm / 30 L/min trial did not refuse\n${log5}")
endif()
file(READ "${OUT1}.12mm.json" floorDump)
if(NOT floorDump MATCHES "\"warnings\":\\[{\"code\":\"LOOP_PRESSURE_BELOW_FLOOR\"" OR floorDump MATCHES "LOOP_SPEC_INVALID")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the 12 mm dump does not refuse with LOOP_PRESSURE_BELOW_FLOOR first (or leaks the lane's LOOP_SPEC_INVALID)\n${log5}")
endif()
if(NOT floorDump MATCHES "\"secondary\":")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the 12 mm refusal dropped the secondary block")
endif()
# The post-solve half: 12 mm at 22.5 L/min keeps the manifold inlet positive (76.1 kPa) while the
# return reaches -69.80 kPa — before M4 this returned ok=1 with only station-level channel-march
# rows. Now the loop refuses with LOOP_PRESSURE_BELOW_FLOOR (the realized suction pressure pinned).
# E18 2D.6 (2026-11-24, Linux aarch64): re-pinned from -58351.5 Pa under the 2D single-phase model
# (e7-sp-native-1.0.0). The lines keep their model (the supply drop and the 76.1 kPa manifold inlet
# are unchanged); the plate's drop rises from about 10.8 kPa to 22.3 kPa with the duct-shape
# friction, the developing-flow term and the port losses, so the suction falls by the same 11.6 kPa.
# E18 2D.8 (2026-11-24, Linux aarch64): re-pinned from -69907.4 Pa under e7-sp-native-1.1.0 ([F]
# ruling 44: A_c from the section between the ports, one leg's shape, every bin at the channel
# flux). The lines are unchanged; the plate's drop falls by about 0.1 kPa, so the suction rises by
# the same 103.7 Pa.
# E18 2D.8 amendment (2026-11-24, Linux aarch64): re-pinned from -69803.7 Pa inside
# e7-sp-native-1.1.0 ([F] amendments: the walls of the inlet port region take the developed h).
# The lines are unchanged; the plate's drop rises by 0.9 Pa (its fluid properties follow the new
# wall temperatures), so the suction falls by the same 0.9 Pa.
string(REPLACE "\"volumeFlow\": 5e-4" "\"volumeFlow\": 3.75e-4" spSlow "${spNarrow}")
if(spSlow STREQUAL spNarrow)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the 22.5 L/min arm did not rewrite the flow")
endif()
file(WRITE "${OUT1}.12mm-22.design.json" "${spSlow}")
run_loop("${OUT1}.12mm-22.design.json" 1 "${OUT1}.12mm-22.json" rc7 log7 err7)
file(READ "${OUT1}.12mm-22.json" floorDump2)
if(rc7 EQUAL 0 OR NOT log7 MATCHES "run-plate-loop ok=0 stations=1")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the 12 mm / 22.5 L/min trial did not refuse post-solve\n${log7}")
endif()
if(NOT floorDump2 MATCHES "\"code\":\"LOOP_PRESSURE_BELOW_FLOOR\",\"message\":\"secondary loop: the absolute pressure at the pump suction is -69804.6 Pa")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the 22.5 L/min trial does not carry the post-solve floor row at -69804.6 Pa")
endif()

# shutoff arm: a FLAT 10 Pa curve sits under the system curve at every probed flow down to the
# bracket floor (seed / 64). A closed loop has no static head, so a drooping curve always meets
# the system at some flow: with a2 kept, the bracket follows the runout down and finds it (a
# crossing at 3.9e-4 kg/s, recorded) — the refusal is a bracket-floor statement.
string(REPLACE "\"a0\": 135000,\n        \"a2\": -187500" "\"a0\": 10,\n        \"a2\": 0" lowDesign "${design}")
if(lowDesign STREQUAL design)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the shutoff arm did not rewrite the curve")
endif()
file(WRITE "${OUT1}.shutoff.design.json" "${lowDesign}")
run_loop("${OUT1}.shutoff.design.json" 1 "${OUT1}.shutoff.json" rc6 log6 err6)
if(rc6 EQUAL 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the 10 Pa shutoff head did not refuse")
endif()
file(READ "${OUT1}.shutoff.json" shutoffDump)
if(NOT shutoffDump MATCHES "\"warnings\":\\[{\"code\":\"PUMP_CURVE_NO_INTERSECTION\",\"message\":\"pump curve: the system curve lies above the pump curve")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the shutoff refusal does not name PUMP_CURVE_NO_INTERSECTION first:\n${err6}")
endif()

foreach(pair "5;${log5}" "6;${log6}")
  list(GET pair 1 lg)
  if(NOT lg MATCHES "run-plate-loop ok=0 ")
    message(FATAL_ERROR "plate_e2e_loop_secondary_curve: a refusal arm did not refuse in the engine\n${lg}")
  endif()
endforeach()

# clamp arm (swarm review (1)): the curve fixture with zero-length lines at a 30 kPa discharge.
# The plate's channel march clamps its pressure at half the station inlet before the true
# crossing (system 28.4 kPa at 0.754 kg/s, read at a 1 MPa datum), so the clamped station must
# read as a floor hit — never the curve runout with ok=1 and zero head (the pre-fix result).
# E18 [F] ruling 34 (2026-11-24): the pump out-heads the system at every completed flow, so the
# bisection closes on the pressure-floor boundary from both sides and the leading code is the side
# probe 40 lands on — below it the probe floors and its march-floor LOOP_PRESSURE_BELOW_FLOOR row
# leads with no curve residual; above it the probe completes and the residual guard leads with
# PUMP_CURVE_NO_INTERSECTION naming the pressure floor. Measured on Linux aarch64 under the 2D
# single-phase model: 30000 Pa leads with the curve row, 30001 Pa with the floor row. This is the
# loop engine's E15 behaviour (unit check "curve (iv'')" accepts either, (iv'')/(iv''') pin each
# side with a mock), so the arm checks the refusal class, not one side; the discharge is NOT tuned
# to pick a side. Spec 2D test 8's "same first code" reads, for this arm, as the same class.
string(REPLACE "\"length\": 6" "\"length\": 0" clampDesign "${design}")
string(REPLACE "\"pressure\": 200000," "\"pressure\": 30000," clampDesign "${clampDesign}")
if(clampDesign STREQUAL design)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamp arm did not rewrite the design")
endif()
file(WRITE "${OUT1}.clamp.design.json" "${clampDesign}")
run_loop("${OUT1}.clamp.design.json" 1 "${OUT1}.clamp.json" rc8 log8 err8)
file(READ "${OUT1}.clamp.json" clampDump)
if(rc8 EQUAL 0 OR NOT log8 MATCHES "run-plate-loop ok=0 ")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamped 30 kPa curve run did not refuse\n${log8}")
endif()
if(clampDump MATCHES "\"mdot\":0.8485")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamped run reported the curve runout")
endif()
if(NOT clampDump MATCHES "\"pumpCurveIterations\":40[,}]")
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamped refusal did not keep the 40-probe search")
endif()
# The LOOP-level warning array: the result's keys are sorted, so its own "warnings" is the last
# array before "spec" (every earlier one is a station plate's, which carries only CHANNEL_* codes).
string(FIND "${clampDump}" "\"spec\":{" specAt)
if(specAt LESS 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamp dump has no spec block")
endif()
string(SUBSTRING "${clampDump}" 0 ${specAt} clampResult)
string(FIND "${clampResult}" "\"warnings\":[" loopWarnAt REVERSE)
if(loopWarnAt LESS 0)
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamped refusal carries no loop warning array")
endif()
string(SUBSTRING "${clampResult}" ${loopWarnAt} -1 clampLoopWarn)
string(REGEX MATCH "^\"warnings\":\\[{\"code\":\"[A-Z_]*\"" clampFirst "${clampLoopWarn}")
if(clampLoopWarn MATCHES "^\"warnings\":\\[{\"code\":\"LOOP_PRESSURE_BELOW_FLOOR\",\"message\":\"secondary loop: station b1s1's channel pressure march hit its numerical floor")
  # Probe 40 floored: its own row leads and no probe residual is reported (unit (iv''), floorLed).
  if(clampDump MATCHES "\"pumpCurveResidual\":")
    message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamp arm leads with the march-floor row but the dump carries a pumpCurveResidual")
  endif()
  set(clampSide "LOOP_PRESSURE_BELOW_FLOOR (march floor, no residual)")
elseif(clampLoopWarn MATCHES "^\"warnings\":\\[{\"code\":\"PUMP_CURVE_NO_INTERSECTION\",\"message\":\"pump curve: [^\"]*pressure floor")
  # Probe 40 completed just under the boundary: the residual guard leads (unit (iv''), guardLed).
  set(clampSide "PUMP_CURVE_NO_INTERSECTION (floor-boundary residual guard)")
else()
  message(FATAL_ERROR "plate_e2e_loop_secondary_curve: the clamped run leads with neither the march-floor LOOP_PRESSURE_BELOW_FLOOR row nor the floor-boundary PUMP_CURVE_NO_INTERSECTION row (first: ${clampFirst})")
endif()
message(STATUS "plate_e2e_loop_secondary_curve: clamp arm refuses, led by ${clampSide}")

string(REGEX MATCH "run-plate-loop ok=1[^\n]*" verdict "${log1}")
message(STATUS "plate_e2e_loop_secondary_curve: PASS (byte-replay threads 1 vs 4 = MATCH, rerun = MATCH) ${verdict}")
