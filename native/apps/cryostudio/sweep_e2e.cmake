# ============================================================================================
# sweep_e2e.cmake — driver for the headless one-input sweep tests (E18 2E.7, spec 2E tests 8 and
# 9): cryostudio::sweep_plate_e0 (MODE=plate) and cryostudio::sweep_cycle_demo1 (MODE=cycle).
#
# The sweep is the first place the SweepRunner meets a live SolverThread, so each mode proves:
#   - the run: exit 0, the CSV written fresh (removed first, required afterwards), one
#     "sweep: point k of N ... ok=1" line per point, N data rows with the swept values;
#   - determinism: the CSV is byte-identical between two runs and between 1 and 4 host threads
#     (CRYO_HOST_THREADS and --cpu-threads);
#   - patch = hand edit: for EVERY row, the same design with that one value edited by hand (the
#     row's own sweep_value text written into the JSON, so the double is the same) is solved by a
#     plain --run-plate / --run-cycle; every metric the row carries that the plain dump also
#     carries equals it at the precision the CSV prints (%.17g: one double each, compared after
#     both texts are normalized through CMake's JSON number round-trip), and the row's input_hash
#     equals the input_hash the plain run's --export-dir stamp carries (1C's submission
#     fingerprint of the hand-edited request). The row at the design's own value is compared with
#     the unedited design;
#   - the CSV: BOM, 1C's stamp block with table run_records, per-row engine_version, input_hash
#     and inputs_current, SI headers (Tmax_K, sweep_value_W; netCapacity_W, sweep_value_K), no
#     clock value and no machine path (exported_utc "unavailable", created_utc empty; with
#     --export-time both are that value);
#   - failure handling: a point that fails is an error row (ok false, error text, blank metric
#     cells), the file is still written, and the exit code is 1; a sweep the design cannot run is
#     refused before any solve with exit 1 and no file; an invalid option combination exits 2,
#     names the option, and writes no file;
#   - no .cryoruns sidecar is written beside the design, the hand-edited copies or the CSV.
# CMake commands only (no shell tools), so the same ctest runs on Windows.
#
# Required: EXE ($<TARGET_FILE:cryostudio>), MODE (plate | cycle), FIXTURE (the design),
# OUT_ROOT (a directory unique to the test; removed and recreated here).
#   cycle: NODE (the condenser node id the sweep edits).
# ============================================================================================
# The project's minimum: string(JSON) needs 3.19, and the NEW list policy (CMP0007) keeps the
# empty cells of a CSV row as list elements.
cmake_minimum_required(VERSION 3.24)

if(NOT EXE OR NOT MODE OR NOT FIXTURE OR NOT OUT_ROOT)
  message(FATAL_ERROR "sweep_e2e: EXE, MODE, FIXTURE and OUT_ROOT must be set")
endif()

file(REMOVE_RECURSE "${OUT_ROOT}")
file(MAKE_DIRECTORY "${OUT_ROOT}")
get_filename_component(FIXTURE_DIR "${FIXTURE}" DIRECTORY)
set(EXPORT_TIME "2026-01-01T00:00:00Z")

# ---- helpers -------------------------------------------------------------------------------

# Run the exe; `out` is removed first. Sets <var>_RC, <var>_OUT and <var>_ERR in the caller.
function(run_exe var out threads)
  file(REMOVE "${out}")
  set(ENV{CRYO_HOST_THREADS} "${threads}")
  execute_process(COMMAND "${EXE}" ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE log ERROR_VARIABLE err)
  set(${var}_RC "${rc}" PARENT_SCOPE)
  set(${var}_OUT "${log}" PARENT_SCOPE)
  set(${var}_ERR "${err}" PARENT_SCOPE)
endfunction()

# Split one CSV line into a CMake list, honouring RFC 4180 quotes (a quoted field may hold a
# comma). The caller has already replaced ';' by '|' so no field splits as a list.
function(csv_split line out)
  set(fields "")
  set(field "")
  set(quoted FALSE)
  string(LENGTH "${line}" n)
  set(i 0)
  while(i LESS n)
    string(SUBSTRING "${line}" ${i} 1 c)
    if(quoted)
      if(c STREQUAL "\"")
        math(EXPR j "${i} + 1")
        string(SUBSTRING "${line}" ${j} 1 d)
        if(d STREQUAL "\"")
          string(APPEND field "\"")
          set(i ${j})
        else()
          set(quoted FALSE)
        endif()
      else()
        string(APPEND field "${c}")
      endif()
    elseif(c STREQUAL "\"")
      set(quoted TRUE)
    elseif(c STREQUAL ",")
      list(APPEND fields "${field}")
      set(field "")
    else()
      string(APPEND field "${c}")
    endif()
    math(EXPR i "${i} + 1")
  endwhile()
  list(APPEND fields "${field}")
  set(${out} "${fields}" PARENT_SCOPE)
endfunction()

# Read a sweep CSV: checks the BOM and the stamp block, then sets <prefix>_TEXT (the raw file),
# <prefix>_COLUMNS (the header), <prefix>_COUNT (data rows) and <prefix>_R<i> (row i, from 0).
function(read_sweep_csv path prefix)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "sweep_e2e: ${path} was not written")
  endif()
  file(READ "${path}" bom HEX LIMIT 3)
  if(NOT bom STREQUAL "efbbbf")
    message(FATAL_ERROR "sweep_e2e: ${path} does not start with the UTF-8 BOM (${bom})")
  endif()
  file(READ "${path}" text)
  foreach(line
      "# format: cryostudio-export-1\n"
      "\n# table: run_records\n"
      "\n# engine_version: per-row\n"
      "\n# input_hash: per-row\n"
      "\n# inputs_current: per-row\n"
      "\n# mesh: unavailable\n")
    string(FIND "${text}" "${line}" at)
    if(at EQUAL -1)
      message(FATAL_ERROR "sweep_e2e: ${path} lacks the stamp line '${line}'")
    endif()
  endforeach()
  string(SUBSTRING "${text}" 3 -1 flat)  # past the 3-byte BOM checked above
  string(REPLACE ";" "|" flat "${flat}")
  string(REPLACE "\n" ";" lines "${flat}")
  set(header "")
  set(count 0)
  foreach(line IN LISTS lines)
    if(line STREQUAL "" OR line MATCHES "^#")
      continue()
    endif()
    csv_split("${line}" fields)
    if(header STREQUAL "")
      set(header "${fields}")
    else()
      set(${prefix}_R${count} "${fields}" PARENT_SCOPE)
      math(EXPR count "${count} + 1")
    endif()
  endforeach()
  set(${prefix}_TEXT "${text}" PARENT_SCOPE)
  set(${prefix}_COLUMNS "${header}" PARENT_SCOPE)
  set(${prefix}_COUNT "${count}" PARENT_SCOPE)
endfunction()

# The cell of row `row` (from 0) in column `column`.
macro(csv_cell prefix row column out)
  list(FIND ${prefix}_COLUMNS "${column}" _cell_idx)
  if(_cell_idx EQUAL -1)
    message(FATAL_ERROR "sweep_e2e: no column '${column}' in [${${prefix}_COLUMNS}]")
  endif()
  list(GET ${prefix}_R${row} ${_cell_idx} ${out})
endmacro()

# A number's text normalized through CMake's JSON reader and writer (17 significant digits):
# two texts give the same result exactly when they denote the same double. A bare integer is
# read as a real, so "200" (%.17g) and "200.0" (a JSON dump) compare equal.
function(num_norm text out)
  if(text MATCHES "^-?[0-9]+$")
    set(text "${text}.0")
  endif()
  string(JSON value ERROR_VARIABLE jerr GET "[${text}]" 0)
  if(jerr)
    message(FATAL_ERROR "sweep_e2e: '${text}' is not a number (${jerr})")
  endif()
  set(${out} "${value}" PARENT_SCOPE)
endfunction()

# Fail unless `a` and `b` denote the same double.
function(require_same_number what a b)
  num_norm("${a}" na)
  num_norm("${b}" nb)
  if(NOT na STREQUAL nb)
    message(FATAL_ERROR "sweep_e2e: ${what}: sweep CSV ${a} != plain run ${b}")
  endif()
endfunction()

# The value of a '# <key>: ' stamp line (the first line starts with the BOM).
function(stamp_value file key out)
  file(READ "${file}" text)
  string(REGEX MATCH "(^|[\r\n])[^\n#]*# ${key}: ([^\r\n]*)" matched "${text}")
  if(NOT matched)
    message(FATAL_ERROR "sweep_e2e: no '# ${key}:' stamp line in ${file}")
  endif()
  set(${out} "${CMAKE_MATCH_2}" PARENT_SCOPE)
endfunction()

# The good-run checks shared by both modes: exit 0, one ok line per point, N rows, the CSV holds
# no clock value and no path of this machine.
function(require_good_sweep var csv points)
  if(NOT ${var}_RC EQUAL 0)
    message(FATAL_ERROR "sweep_e2e: the sweep failed (exit ${${var}_RC})\n${${var}_OUT}\n${${var}_ERR}")
  endif()
  string(REGEX MATCHALL "sweep: point [0-9]+ of ${points} [^\n]* ok=1" okLines "${${var}_OUT}")
  list(LENGTH okLines okCount)
  if(NOT okCount EQUAL points)
    message(FATAL_ERROR "sweep_e2e: ${okCount} of ${points} points reported ok=1\n${${var}_OUT}\n${${var}_ERR}")
  endif()
  if(NOT EXISTS "${csv}")
    message(FATAL_ERROR "sweep_e2e: ${csv} was not written")
  endif()
  file(READ "${csv}" text)
  if(text MATCHES "[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]T[0-9][0-9]:")
    message(FATAL_ERROR "sweep_e2e: ${csv} carries a clock value")
  endif()
  if(NOT text MATCHES "\n# exported_utc: unavailable\n")
    message(FATAL_ERROR "sweep_e2e: ${csv} exported_utc is not 'unavailable'")
  endif()
  foreach(path "${FIXTURE_DIR}" "${OUT_ROOT}" "${EXE}")
    string(FIND "${text}" "${path}" at)
    if(NOT at EQUAL -1)
      message(FATAL_ERROR "sweep_e2e: ${csv} names a path of this machine (${path})")
    endif()
  endforeach()
endfunction()

# A refused run: exit `code`, the message names `pattern`, no point ran, no CSV.
function(require_refused what code pattern csv)
  run_exe(ref "${csv}" 1 ${ARGN})
  if(NOT ref_RC EQUAL code)
    message(FATAL_ERROR "sweep_e2e: ${what}: exit ${ref_RC}, expected ${code}\n${ref_OUT}\n${ref_ERR}")
  endif()
  string(FIND "${ref_ERR}" "${pattern}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "sweep_e2e: ${what}: the message does not name '${pattern}'\n${ref_ERR}")
  endif()
  if(ref_OUT MATCHES "sweep: point " OR EXISTS "${csv}")
    message(FATAL_ERROR "sweep_e2e: ${what}: a point ran or ${csv} was written\n${ref_OUT}")
  endif()
endfunction()

# Byte determinism: two runs at 1 thread and one at 4 give the same file.
function(require_byte_replay csv1 csv4 csv1b)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${csv1}" "${csv4}" RESULT_VARIABLE c4)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${csv1}" "${csv1b}" RESULT_VARIABLE c1)
  if(NOT c4 EQUAL 0)
    message(FATAL_ERROR "sweep_e2e: thread byte-replay FAILED — ${csv1} != ${csv4}")
  endif()
  if(NOT c1 EQUAL 0)
    message(FATAL_ERROR "sweep_e2e: rerun byte-replay FAILED — ${csv1} != ${csv1b}")
  endif()
endfunction()

# No run left a .cryoruns sidecar beside the design, the hand-edited copies or the CSV.
function(require_no_sidecar)
  file(GLOB sidecars "${FIXTURE_DIR}/*.cryoruns" "${OUT_ROOT}/*.cryoruns" "${OUT_ROOT}/*/*.cryoruns")
  if(sidecars)
    message(FATAL_ERROR "sweep_e2e: a headless sweep wrote a sidecar: ${sidecars}")
  endif()
endfunction()

file(READ "${FIXTURE}" FIXTURE_JSON)

# ---- MODE=plate: heatLoad 100 to 300 W in 5 on the E0 sample ----------------------------------
if(MODE STREQUAL "plate")
  # The fixture has one 200 W source, so the heat-load patch (every power times value / 200) and
  # the hand edit (that power set to the value) give the same double for these values.
  string(JSON nSources LENGTH "${FIXTURE_JSON}" plate load sources)
  string(JSON basePower GET "${FIXTURE_JSON}" plate load sources 0 power)
  if(NOT nSources EQUAL 1 OR NOT basePower EQUAL 200)
    message(FATAL_ERROR "sweep_e2e: the plate fixture must hold one 200 W source")
  endif()
  set(SRC --open "${FIXTURE}" --plate-use-sample)
  set(PLAN --sweep heatLoad,100,300,5)

  run_exe(s1 "${OUT_ROOT}/sweep_1.csv" 1 ${SRC} ${PLAN} --cpu-threads 1
          --dump-sweep-csv "${OUT_ROOT}/sweep_1.csv")
  require_good_sweep(s1 "${OUT_ROOT}/sweep_1.csv" 5)
  run_exe(s4 "${OUT_ROOT}/sweep_4.csv" 4 ${SRC} ${PLAN} --cpu-threads 4
          --dump-sweep-csv "${OUT_ROOT}/sweep_4.csv")
  require_good_sweep(s4 "${OUT_ROOT}/sweep_4.csv" 5)
  run_exe(s1b "${OUT_ROOT}/sweep_1b.csv" 1 ${SRC} ${PLAN} --cpu-threads 1
          --dump-sweep-csv "${OUT_ROOT}/sweep_1b.csv")
  require_good_sweep(s1b "${OUT_ROOT}/sweep_1b.csv" 5)
  require_byte_replay("${OUT_ROOT}/sweep_1.csv" "${OUT_ROOT}/sweep_4.csv" "${OUT_ROOT}/sweep_1b.csv")

  read_sweep_csv("${OUT_ROOT}/sweep_1.csv" P)
  if(NOT P_COUNT EQUAL 5)
    message(FATAL_ERROR "sweep_e2e: ${P_COUNT} data rows, expected 5")
  endif()
  foreach(column sweep_value_W Tmax_K TbaseAvg_K Rjc_K_per_W dT_coolant_K totalPower_W)
    list(FIND P_COLUMNS "${column}" idx)
    if(idx EQUAL -1)
      message(FATAL_ERROR "sweep_e2e: no SI column ${column} in [${P_COLUMNS}]")
    endif()
  endforeach()

  set(expected 100 150 200 250 300)
  set(prevTmax "")
  foreach(k RANGE 4)
    list(GET expected ${k} want)
    csv_cell(P ${k} kind kind)
    csv_cell(P ${k} ok ok)
    csv_cell(P ${k} sweep_field field)
    csv_cell(P ${k} sweep_id sweepId)
    csv_cell(P ${k} created_utc created)
    csv_cell(P ${k} sweep_value_W value)
    csv_cell(P ${k} Tmax_K tmax)
    if(NOT kind STREQUAL "plate" OR NOT ok STREQUAL "true" OR NOT field STREQUAL "heatLoad" OR
       NOT sweepId STREQUAL "headless" OR NOT created STREQUAL "")
      message(FATAL_ERROR "sweep_e2e: row ${k}: kind ${kind} ok ${ok} field ${field} id ${sweepId} created '${created}'")
    endif()
    require_same_number("row ${k} sweep_value_W" "${value}" "${want}")
    # Spec 2E test 8: Tmax rises strictly with the heat load.
    if(NOT prevTmax STREQUAL "" AND NOT tmax GREATER prevTmax)
      message(FATAL_ERROR "sweep_e2e: Tmax_K does not rise strictly at row ${k} (${prevTmax} then ${tmax})")
    endif()
    set(prevTmax "${tmax}")

    # The same design with the load edited by hand, solved by a plain --run-plate. The 200 W row
    # is the design as authored (spec 2E test 8: "the 200 W row ... equals the plain run").
    if(value STREQUAL "200")
      set(design "${FIXTURE}")
    else()
      string(JSON edited SET "${FIXTURE_JSON}" plate load sources 0 power "${value}")
      set(design "${OUT_ROOT}/hand_${k}.design.json")
      file(WRITE "${design}" "${edited}")
    endif()
    file(MAKE_DIRECTORY "${OUT_ROOT}/plain_${k}")
    run_exe(plain "${OUT_ROOT}/plain_${k}.json" 1 --open "${design}" --plate-use-sample --run-plate
            --dump-plate-json "${OUT_ROOT}/plain_${k}.json" --export-dir "${OUT_ROOT}/plain_${k}")
    if(NOT plain_RC EQUAL 0 OR NOT EXISTS "${OUT_ROOT}/plain_${k}.json")
      message(FATAL_ERROR "sweep_e2e: the plain run of row ${k} failed (exit ${plain_RC})\n${plain_OUT}\n${plain_ERR}")
    endif()
    file(READ "${OUT_ROOT}/plain_${k}.json" dump)
    string(JSON result GET "${dump}" result)
    foreach(pair "Tmax_K=Tmax" "TbaseAvg_K=TbaseAvg" "Rjc_K_per_W=Rjc" "totalPower_W=totalPower")
      string(REPLACE "=" ";" pair "${pair}")
      list(GET pair 0 column)
      list(GET pair 1 key)
      csv_cell(P ${k} ${column} cell)
      string(JSON plainValue GET "${result}" ${key})
      require_same_number("row ${k} (${value} W) ${column}" "${cell}" "${plainValue}")
    endforeach()
    csv_cell(P ${k} input_hash rowHash)
    stamp_value("${OUT_ROOT}/plain_${k}/plate_summary.csv" input_hash plainHash)
    if(NOT rowHash STREQUAL plainHash OR NOT rowHash MATCHES "^fnv1a64:[0-9a-f]+$")
      message(FATAL_ERROR "sweep_e2e: row ${k} input_hash ${rowHash} != the plain run's ${plainHash}")
    endif()
  endforeach()

  # --export-time is written as exported_utc and created_utc, and nothing else changes.
  run_exe(st "${OUT_ROOT}/sweep_time.csv" 1 ${SRC} ${PLAN} --export-time "${EXPORT_TIME}"
          --dump-sweep-csv "${OUT_ROOT}/sweep_time.csv")
  if(NOT st_RC EQUAL 0)
    message(FATAL_ERROR "sweep_e2e: --export-time sweep failed (exit ${st_RC})\n${st_ERR}")
  endif()
  read_sweep_csv("${OUT_ROOT}/sweep_time.csv" T)
  stamp_value("${OUT_ROOT}/sweep_time.csv" exported_utc stampTime)
  csv_cell(T 0 created_utc created0)
  csv_cell(T 4 created_utc created4)
  if(NOT stampTime STREQUAL EXPORT_TIME OR NOT created0 STREQUAL EXPORT_TIME OR
     NOT created4 STREQUAL EXPORT_TIME)
    message(FATAL_ERROR "sweep_e2e: --export-time not written verbatim (${stampTime}, ${created0}, ${created4})")
  endif()
  string(REPLACE "${EXPORT_TIME}" "" timeless "${T_TEXT}")
  string(REPLACE "unavailable" "" timeless "${timeless}")
  string(REPLACE "unavailable" "" plainText "${P_TEXT}")
  if(NOT timeless STREQUAL plainText)
    message(FATAL_ERROR "sweep_e2e: --export-time changed more than the time fields")
  endif()

  # A point that fails is an error row with blank metrics; the file is still written; exit 1.
  # hCoolant 0 is inside the plan's domain and the solver refuses it (BAD_COOLANT_BC).
  run_exe(sf "${OUT_ROOT}/sweep_fail.csv" 1 ${SRC} --sweep hCoolant,5000,0,2
          --dump-sweep-csv "${OUT_ROOT}/sweep_fail.csv")
  if(NOT sf_RC EQUAL 1)
    message(FATAL_ERROR "sweep_e2e: the failing-point sweep exit ${sf_RC}, expected 1\n${sf_OUT}\n${sf_ERR}")
  endif()
  read_sweep_csv("${OUT_ROOT}/sweep_fail.csv" F)  # written although a point failed
  if(NOT sf_ERR MATCHES "1 of 2 points did not solve ok")
    message(FATAL_ERROR "sweep_e2e: the failing-point sweep did not name the failed point\n${sf_ERR}")
  endif()
  if(NOT F_COUNT EQUAL 2)
    message(FATAL_ERROR "sweep_e2e: the failing-point sweep wrote ${F_COUNT} rows, expected 2")
  endif()
  csv_cell(F 0 ok ok0)
  csv_cell(F 0 Tmax_K tmax0)
  csv_cell(F 1 ok ok1)
  csv_cell(F 1 error error1)
  csv_cell(F 1 Tmax_K tmax1)
  csv_cell(F 1 Rjc_K_per_W rjc1)
  if(NOT ok0 STREQUAL "true" OR tmax0 STREQUAL "" OR NOT ok1 STREQUAL "false" OR
     error1 STREQUAL "" OR NOT tmax1 STREQUAL "" OR NOT rjc1 STREQUAL "")
    message(FATAL_ERROR "sweep_e2e: failing point row: ok ${ok0}/${ok1}, error '${error1}', Tmax '${tmax0}'/'${tmax1}'")
  endif()

  # Refused before any solve: a field this design cannot sweep (exit 1, no file) and invalid
  # option combinations (exit 2, the option named, no file).
  set(csv "${OUT_ROOT}/refused.csv")
  require_refused("inletT without channels" 1 "sweep: refused: " "${csv}"
                  ${SRC} --sweep inletT,280,300,3 --dump-sweep-csv "${csv}")
  require_refused("--run-plate beside --sweep" 2 "--run-plate" "${csv}"
                  ${SRC} ${PLAN} --run-plate --dump-sweep-csv "${csv}")
  require_refused("N = 1" 2 "--sweep" "${csv}"
                  ${SRC} --sweep heatLoad,100,300,1 --dump-sweep-csv "${csv}")
  require_refused("an unknown field" 2 "--sweep: unknown field" "${csv}"
                  ${SRC} --sweep heatload,100,300,5 --dump-sweep-csv "${csv}")
  require_refused("--sweep-node on a plate field" 2 "--sweep-node" "${csv}"
                  ${SRC} ${PLAN} --sweep-node demo1-cond --dump-sweep-csv "${csv}")
  require_refused("no --dump-sweep-csv" 2 "--dump-sweep-csv" "${csv}" ${SRC} ${PLAN})
  # [F] ruling 38(e): a flag the sweep would ignore is refused by name.
  require_refused("--mesh beside --sweep" 2 "--sweep does not use --mesh" "${csv}"
                  ${SRC} ${PLAN} --mesh "${FIXTURE}" --dump-sweep-csv "${csv}")

  require_no_sidecar()
  message(STATUS "sweep_e2e: plate sweep PASSED (5 rows, byte-identical at 1 and 4 threads, every row equal to its hand-edited run)")

# ---- MODE=cycle: condenserInletT 288.15 to 308.15 K in 5 on demo1's condenser ------------------
elseif(MODE STREQUAL "cycle")
  if(NOT NODE)
    message(FATAL_ERROR "sweep_e2e: cycle mode needs NODE")
  endif()
  string(JSON nNodes LENGTH "${FIXTURE_JSON}" nodes)
  set(nodeIndex -1)
  math(EXPR lastNode "${nNodes} - 1")
  foreach(i RANGE ${lastNode})
    string(JSON id GET "${FIXTURE_JSON}" nodes ${i} id)
    if(id STREQUAL NODE)
      set(nodeIndex ${i})
    endif()
  endforeach()
  if(nodeIndex EQUAL -1)
    message(FATAL_ERROR "sweep_e2e: no node ${NODE} in ${FIXTURE}")
  endif()
  string(JSON baseInletT GET "${FIXTURE_JSON}" nodes ${nodeIndex} data mediumInletT)
  set(SRC --open "${FIXTURE}")
  set(PLAN --sweep condenserInletT,288.15,308.15,5 --sweep-node "${NODE}")

  run_exe(s1 "${OUT_ROOT}/sweep_1.csv" 1 ${SRC} ${PLAN} --cpu-threads 1
          --dump-sweep-csv "${OUT_ROOT}/sweep_1.csv")
  require_good_sweep(s1 "${OUT_ROOT}/sweep_1.csv" 5)
  run_exe(s4 "${OUT_ROOT}/sweep_4.csv" 4 ${SRC} ${PLAN} --cpu-threads 4
          --dump-sweep-csv "${OUT_ROOT}/sweep_4.csv")
  require_good_sweep(s4 "${OUT_ROOT}/sweep_4.csv" 5)
  run_exe(s1b "${OUT_ROOT}/sweep_1b.csv" 1 ${SRC} ${PLAN} --cpu-threads 1
          --dump-sweep-csv "${OUT_ROOT}/sweep_1b.csv")
  require_good_sweep(s1b "${OUT_ROOT}/sweep_1b.csv" 5)
  require_byte_replay("${OUT_ROOT}/sweep_1.csv" "${OUT_ROOT}/sweep_4.csv" "${OUT_ROOT}/sweep_1b.csv")

  read_sweep_csv("${OUT_ROOT}/sweep_1.csv" C)
  if(NOT C_COUNT EQUAL 5)
    message(FATAL_ERROR "sweep_e2e: ${C_COUNT} data rows, expected 5")
  endif()
  # Metric columns and the SystemResult keys they come from (recordFromCycle, loop 0).
  set(pairs "netCapacity_W=netCapacity" "systemCOP=systemCOP" "loop0_Wcomp_W=loops|0|Wcomp"
            "loop0_Pe_Pa=loops|0|Pe" "loop0_Pc_Pa=loops|0|Pc" "loop0_Te_K=loops|0|Te"
            "loop0_Tc_K=loops|0|Tc" "loop0_dischargeT_K=loops|0|dischargeT"
            "loop0_massFlow_kg_per_s=loops|0|massFlow")

  set(expected 288.15 293.15 298.15 303.15 308.15)
  set(prevPc "")
  set(prevCop "")
  set(baseRow -1)
  foreach(k RANGE 4)
    csv_cell(C ${k} kind kind)
    csv_cell(C ${k} ok ok)
    csv_cell(C ${k} sweep_field field)
    csv_cell(C ${k} backend backend)
    csv_cell(C ${k} sweep_value_K value)
    csv_cell(C ${k} loop0_Pc_Pa pc)
    csv_cell(C ${k} systemCOP cop)
    if(NOT kind STREQUAL "cycle" OR NOT ok STREQUAL "true" OR NOT field STREQUAL "condenserInletT" OR
       NOT backend STREQUAL "")
      message(FATAL_ERROR "sweep_e2e: row ${k}: kind ${kind} ok ${ok} field ${field} backend '${backend}'")
    endif()
    # x_k = from + (to - from) k / 4 lands on the double of each decimal literal here (IEEE
    # arithmetic, FP contraction off, so on every platform); the hand edit below writes the
    # row's own text in any case.
    list(GET expected ${k} want)
    require_same_number("row ${k} sweep_value_K" "${value}" "${want}")
    # Spec 2E test 9 asks that neighbouring rows differ. [F] ruling 38(f): not on netCapacity_W,
    # which demo1's cold-plate load pins to 1000 W (its row-to-row difference, about 1.3e-9 W,
    # is solver noise), but on a column the swept input moves: the condensing pressure rises
    # strictly as the condenser inlet warms. systemCOP, the physical response, falls strictly.
    # Both cells are compared as numbers (CMake's GREATER / LESS read them as reals).
    if(NOT prevPc STREQUAL "")
      if(NOT pc GREATER prevPc)
        message(FATAL_ERROR "sweep_e2e: loop0_Pc_Pa does not rise at row ${k} (${prevPc} then ${pc})")
      endif()
      if(NOT cop LESS prevCop)
        message(FATAL_ERROR "sweep_e2e: systemCOP does not fall at row ${k} (${prevCop} then ${cop})")
      endif()
    endif()
    set(prevPc "${pc}")
    set(prevCop "${cop}")

    # The same design with the condenser's inlet T edited by hand, solved by a plain --run-cycle.
    # The row whose value is the node's own mediumInletT (298.15 K) is the design as authored.
    num_norm("${value}" nv)
    num_norm("${baseInletT}" nb)
    if(nv STREQUAL nb)
      set(design "${FIXTURE}")
      set(baseRow ${k})
    else()
      string(JSON edited SET "${FIXTURE_JSON}" nodes ${nodeIndex} data mediumInletT "${value}")
      set(design "${OUT_ROOT}/hand_${k}.design.json")
      file(WRITE "${design}" "${edited}")
    endif()
    file(MAKE_DIRECTORY "${OUT_ROOT}/plain_${k}")
    run_exe(plain "${OUT_ROOT}/plain_${k}.json" 1 --open "${design}" --run-cycle
            --dump-results-json "${OUT_ROOT}/plain_${k}.json" --export-dir "${OUT_ROOT}/plain_${k}")
    if(NOT plain_RC EQUAL 0 OR NOT EXISTS "${OUT_ROOT}/plain_${k}.json")
      message(FATAL_ERROR "sweep_e2e: the plain run of row ${k} failed (exit ${plain_RC})\n${plain_OUT}\n${plain_ERR}")
    endif()
    file(READ "${OUT_ROOT}/plain_${k}.json" dump)
    foreach(pair IN LISTS pairs)
      string(REPLACE "=" ";" pair "${pair}")
      list(GET pair 0 column)
      list(GET pair 1 path)
      string(REPLACE "|" ";" path "${path}")
      csv_cell(C ${k} ${column} cell)
      string(JSON plainValue GET "${dump}" ${path})
      require_same_number("row ${k} (${value} K) ${column}" "${cell}" "${plainValue}")
    endforeach()
    csv_cell(C ${k} input_hash rowHash)
    stamp_value("${OUT_ROOT}/plain_${k}/cycle_summary.csv" input_hash plainHash)
    if(NOT rowHash STREQUAL plainHash OR NOT rowHash MATCHES "^fnv1a64:[0-9a-f]+$")
      message(FATAL_ERROR "sweep_e2e: row ${k} input_hash ${rowHash} != the plain run's ${plainHash}")
    endif()
  endforeach()
  if(NOT baseRow EQUAL 2)
    message(FATAL_ERROR "sweep_e2e: the middle row is not the node's own mediumInletT (${baseInletT})")
  endif()

  # A point that fails is an error row; the file is still written; exit 1. 398.15 K is above
  # R290's critical temperature (about 369.9 K), so the cycle cannot condense there.
  run_exe(sf "${OUT_ROOT}/sweep_fail.csv" 1 ${SRC} --sweep condenserInletT,298.15,398.15,3
          --sweep-node "${NODE}" --dump-sweep-csv "${OUT_ROOT}/sweep_fail.csv")
  if(NOT sf_RC EQUAL 1)
    message(FATAL_ERROR "sweep_e2e: the failing-point sweep exit ${sf_RC}, expected 1\n${sf_OUT}\n${sf_ERR}")
  endif()
  read_sweep_csv("${OUT_ROOT}/sweep_fail.csv" F)  # written although a point failed
  if(NOT sf_ERR MATCHES "points did not solve ok")
    message(FATAL_ERROR "sweep_e2e: the failing-point sweep did not report the failed point\n${sf_ERR}")
  endif()
  if(NOT F_COUNT EQUAL 3)
    message(FATAL_ERROR "sweep_e2e: the failing-point sweep wrote ${F_COUNT} rows, expected 3")
  endif()
  csv_cell(F 0 ok ok0)
  csv_cell(F 2 ok ok2)
  csv_cell(F 2 error error2)
  csv_cell(F 2 netCapacity_W cap2)
  if(NOT ok0 STREQUAL "true" OR NOT ok2 STREQUAL "false" OR error2 STREQUAL "" OR NOT cap2 STREQUAL "")
    message(FATAL_ERROR "sweep_e2e: failing point row: ok ${ok0}/${ok2}, error '${error2}', netCapacity '${cap2}'")
  endif()

  set(csv "${OUT_ROOT}/refused.csv")
  require_refused("coldPlateQ on a condenser" 1 "sweep: refused: " "${csv}"
                  ${SRC} --sweep coldPlateQ,500,1500,3 --sweep-node "${NODE}" --dump-sweep-csv "${csv}")
  # [F] ruling 38(d): a node id the design does not hold is an option error that names the option.
  require_refused("a --sweep-node the design does not hold" 2 "--sweep-node: the design has no node 'no-such-node'" "${csv}"
                  ${SRC} --sweep condenserInletT,288.15,308.15,5 --sweep-node no-such-node --dump-sweep-csv "${csv}")
  require_refused("a cycle field without --sweep-node" 2 "--sweep-node" "${csv}"
                  ${SRC} --sweep condenserInletT,288.15,308.15,5 --dump-sweep-csv "${csv}")
  require_refused("--run-cycle beside --sweep" 2 "--run-cycle" "${csv}"
                  ${SRC} ${PLAN} --run-cycle --dump-sweep-csv "${csv}")

  require_no_sidecar()
  message(STATUS "sweep_e2e: cycle sweep PASSED (5 rows, byte-identical at 1 and 4 threads, every row equal to its hand-edited run)")
else()
  message(FATAL_ERROR "sweep_e2e: unknown MODE '${MODE}' (plate | cycle)")
endif()
