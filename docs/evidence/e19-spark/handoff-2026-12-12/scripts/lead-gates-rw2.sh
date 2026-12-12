#!/usr/bin/env bash
# The lead's gates on the tip of the run-window branch (round 2: the named list also covers round 2's tests, and gpu::cg_monitor runs on llvmpipe alone), one job at a time, nothing pushed, nothing
# edited in the repository. Usage: lead-gates-rw.sh <tag>   (tag names the log set; a tag is never reused)
set -u
source /home/jiachengliu/e19-scratch/w5/nocap/gates/common.sh
BR=agent/e19/run-window; RW=/home/jiachengliu/e19-scratch/runwin; CAPTIP=33f2e0a866126ce12d2f32a6e73e4a8478d38321; RWBASE=aea8909abdc9e7c9941942878b7d789b38d6bff4
TAG=${1:?tag}; G=$RW/gates; L=$G/logs/$TAG; M=$G/gates-$TAG.log
[ -e "$L" ] && { echo "STOP: $L exists"; exit 1; }
mkdir -p "$L"
say() { echo "[$(stamp)] $*" | tee -a "$M"; }
HEAD=$(git -C $WT rev-parse HEAD)
say "=== lead gates (run window) $TAG start; branch $(git -C $WT rev-parse --abbrev-ref HEAD) at $HEAD"
[ "$(git -C $WT rev-parse --abbrev-ref HEAD)" = "$BR" ] || { say "STOP: not on $BR"; exit 10; }
st=$(git -C $WT status --porcelain); [ -n "$st" ] && { say "STOP: tree not clean: $st"; exit 11; }
h=$(heavy); [ -n "$h" ] && { say "STOP: heavy processes running: $h"; exit 12; }
say "fixture/golden/pin diff against the merge: '$(git -C $WT diff --stat $MERGE..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation src docs .github | tail -1)' (empty = none)"
say "the same diff against the gated no-cap tip, plus types.hpp and app_state.hpp: '$(git -C $WT diff --stat $CAPTIP..HEAD -- native/tests/fixtures native/apps/cryostudio/goldens '*.sha256' validation src docs .github native/libs/core/include/cryo/types.hpp native/libs/app/include/cryo/app/app_state.hpp | tail -1)' (empty = none)"
say "existing guard scripts changed since the no-cap tip: '$(git -C $WT diff --name-status $CAPTIP..HEAD -- '*guard*.cmake' '*grep_guard*' | grep -v '^A' | tr '\n' ';')' (empty = none); files changed in all: $(git -C $WT diff --name-only $CAPTIP..HEAD | wc -l); commits: $(git -C $WT log --oneline $CAPTIP..HEAD | wc -l)"

say "--- 1: configure and build"
T0=$(date +%s); (cd $WT/native && cmake --preset dev-linux-gcc) > $L/configure.log 2>&1; rc=$?; say "configure exit $rc ($(( $(date +%s)-T0 )) s)"; [ $rc = 0 ] || exit 13
T0=$(date +%s); (cd $WT/native && ninja -C build/dev-linux-gcc -j 8) > $L/build.log 2>&1; rc=$?
say "build exit $rc ($(( $(date +%s)-T0 )) s); last line: $(tail -1 $L/build.log); warning lines: $(grep -c 'warning:' $L/build.log)"; [ $rc = 0 ] || exit 14
nh=$(grep -a -c $HEAD $BIN); nm=$(grep -a -c $MERGE $BIN); say "stamp: binary lines with HEAD $nh, with the merge SHA $nm"
[ "$nh" -ge 1 ] || { say "STOP: the binary does not carry HEAD's SHA"; exit 15; }
sha256sum $BIN | cut -d' ' -f1 > $L/binary.sha256; say "binary sha256 $(cat $L/binary.sha256)"
$BIN --list-plate-devices > $L/list-plate-devices.log 2>&1; say "list-plate-devices exit $?: $(tr '\n' ';' < $L/list-plate-devices.log)"

say "--- 2: named tests"
NAMED='cpu::memory_model|app::host_memory|app::host_memory_environment|plate::host_memory_admission|cryostudio::run_plate_host_memory|plate::voxelize|plate::ihs|plate::source_body|plate::component_body|plate::thin_features|app::voxel_advisor|app::cold_plate_state|app::app_state|cryostudio::plate_panel_model|cryostudio::region_editor_model|cryostudio::controls_panel_wiring|cryostudio::e16_defaults|cryostudio::solver_thread|cryostudio::help_docs|cpu::warnings_registry_test|cpu::thread_budget|plate::determinism_guard|coupled::determinism_guard|cryostudio::determinism_guard|cpu::conduction_grep_guard|gpu::cg_buffer_guard|gpu::plate_gpu_fallback_skip|gpu::plate_loop_gpu_fallback_skip|gpu::plate_gpu_fallback_degraded|gpu::plate_loop_gpu_fallback_degraded|cryostudio::run_transient_host_memory|gpu::transient_gpu_fallback_skip|gpu::transient_gpu_fallback_dumpfail|cpu::conduction_monitor|gpu::cg_monitor|cryostudio::run_progress|plate::single_solve_note|plate::single_solve_note_pin|cryostudio::run_window_model|cryostudio::run_window|cryostudio::progress_bar_guard|gpu::solver_thread_cancel|cryostudio::workshop_delete_gate|cryostudio::cli_options|cryostudio::plate_cancel_probe|cryostudio::plate_cancel_probe_no_trigger|gpu::plate_cancel_probe|cryostudio::window_view_transition|cryostudio::window_async_controller|cryostudio::loop_panel_model|cpu::conduction_determinism|cpu::conduction_golden|gpu::cg_determinism|gpu::cg_chunk|gpu::cg_mg|gpu::plate_couple_parity|gpu::plate_couple_cheb_parity|shader::fp_contract|gpu::plate_async_gpu|gpu::window_lifecycle|cryostudio::plate_e2e_ui|cryostudio::plate_e2e_flooded|cryostudio::plate_e2e_cycle_power|cryostudio::prep_cancel|cryostudio::status_bar_engine_feed|plate::label|plate::transient|plate::adaptive_transient|coupled::plate_loop|coupled::coupled'
{ header; echo "command: ctest --test-dir build/dev-linux-gcc --output-on-failure -R '$NAMED'"; } > $L/named.log
(cd $WT/native && ctest --test-dir build/dev-linux-gcc --output-on-failure -R "$NAMED") >> $L/named.log 2>&1; rc=$?; echo "ctest exit: $rc" >> $L/named.log
say "named exit $rc: $(grep -E 'tests passed|Total Test time' $L/named.log | tr '\n' ';') not passed: $(grep -E '^\s*[0-9]+/[0-9]+ Test' $L/named.log | grep -v ' Passed ' | tr '\n' ';')"

say "--- 3: whole battery ($(quiet_wait))"
(cd $WT/native && ctest --test-dir build/dev-linux-gcc -N | tail -1) > $L/ctest-N.txt 2>&1; say "ctest -N: $(cat $L/ctest-N.txt)"
{ header; echo "command: ctest --test-dir build/dev-linux-gcc --output-on-failure"; } > $L/battery.log
T0=$(date +%s); (cd $WT/native && ctest --test-dir build/dev-linux-gcc --output-on-failure) >> $L/battery.log 2>&1; rc=$?; echo "ctest exit: $rc" >> $L/battery.log
say "battery exit $rc ($(( $(date +%s)-T0 )) s): $(grep -E 'tests passed|Total Test time' $L/battery.log | tr '\n' ';') not passed: $(grep -E '^\s*[0-9]+/[0-9]+ Test' $L/battery.log | grep -vE ' Passed |Not Run \(Disabled\)' | tr '\n' ';')"

say "--- 4: gpu label on the GB10, verbose ($(quiet_wait))"
{ header; echo "command: ctest --test-dir build/dev-linux-gcc -L gpu -V"; } > $L/gpu.log
(cd $WT/native && ctest --test-dir build/dev-linux-gcc -L gpu -V) >> $L/gpu.log 2>&1; rc=$?; echo "ctest exit: $rc" >> $L/gpu.log
say "gpu exit $rc: $(grep -E 'tests passed|Total Test time' $L/gpu.log | tr '\n' ';') not passed: $(grep -E '^\s*[0-9]+/[0-9]+ Test' $L/gpu.log | grep -v ' Passed ' | tr '\n' ';') | guard limits line: $(grep -m1 '\[gpu\] limits' $L/gpu.log | cut -c1-300)"

say "--- 4b: gpu::cg_monitor on llvmpipe alone"
{ header; echo "command: VK_DRIVER_FILES=$LVP ctest --test-dir build/dev-linux-gcc -V -R '^gpu::cg_monitor$'"; } > $L/lvp-cg-monitor.log
(cd $WT/native && VK_DRIVER_FILES=$LVP ctest --test-dir build/dev-linux-gcc -V -R '^gpu::cg_monitor$') >> $L/lvp-cg-monitor.log 2>&1; rc=$?; echo "ctest exit: $rc" >> $L/lvp-cg-monitor.log
say "llvmpipe cg_monitor exit $rc: $(grep -E 'tests passed|device=|report iterations' $L/lvp-cg-monitor.log | sed 's/^[0-9]*: //' | tr '\n' ';' | cut -c1-600)"

say "--- 5: W2 repeat dumps (10 + 10 with the cap keys, 10 + 10 without) and the repeat test at 10 + 10 ($(quiet_wait))"
TS=$(date -u +%Y%m%dT%H%M%SZ); DK=$S/nocap-dumps-keys-$TS; DN=$S/nocap-dumps-nokeys-$TS; mkdir "$DK" "$DN" || exit 16
{
  header; echo "designs:"; sha256sum $S/probe-0p25mm.design.json $S/probe-0p25mm-nokeys.design.json
  echo "CRYO_HOST_MEMORY_BYTES=${CRYO_HOST_MEMORY_BYTES-<unset>} CRYO_HOST_THREADS=${CRYO_HOST_THREADS-<unset>} CRYO_SOLVER_THREADS=${CRYO_SOLVER_THREADS-<unset>}"
  for pair in "$S/probe-0p25mm.design.json $DK" "$S/probe-0p25mm-nokeys.design.json $DN"; do set -- $pair; D=$1; DUMPS=$2
    echo "=== $D -> $DUMPS start $(stamp)"; T0=$(date +%s)
    for i in $(seq 1 10); do CRYO_HOST_THREADS=1 $BIN --open $D --plate-use-sample --run-plate --cpu-threads 1 --dump-plate-json $DUMPS/t1-$i.json || echo FAIL $i; done; for i in $(seq 1 10); do env -u CRYO_HOST_THREADS -u CRYO_SOLVER_THREADS $BIN --open $D --plate-use-sample --run-plate --cpu-threads 0 --dump-plate-json $DUMPS/tA-$i.json || echo FAIL $i; done; sha256sum $DUMPS/t1-*.json $DUMPS/tA-*.json | awk '{print $1}' | sort | uniq -c
    echo "=== seconds: $(( $(date +%s)-T0 )); end $(stamp)"
  done
  echo "FAIL lines: $(grep -c '^FAIL' $L/w2.log)"
  cmp $DK/t1-1.json $S/w3b-dumps-keys-20261211T104107Z/t1-1.json && echo "cmp: with keys byte-equal to W3b"
  cmp $DN/t1-1.json $S/w3b-dumps-nokeys-20261211T104107Z/t1-1.json && echo "cmp: without keys byte-equal to W3b"
  echo "=== the repeat test by name at 10 + 10, start $(stamp)"
  (cd $WT/native && CRYO_REPEAT_RUNS=10 ctest --test-dir build/dev-linux-gcc --output-on-failure -V -R '^cryostudio::plate_repeat_large$'); echo "ctest exit: $?"
} > $L/w2.log 2>&1
say "W2: $(grep -E '^ +[0-9]+ [0-9a-f]{64}$|seconds:|FAIL lines|cmp:|ctest exit|tests passed|Total Test time|design sha256|design hash' $L/w2.log | tr '\n' ';' | cut -c1-1500)"

say "--- 6: the guard on llvmpipe and the GB10 ($(quiet_wait))"
P25=$S/probe-0p25mm-nokeys.design.json; P175=$S/w3c/probe-0p175mm.design.json; mkdir -p $L/dumps
one() { # id design env... -- extra args
  local id=$1 design=$2; shift 2; local envs=(); while [ "$1" != "--" ]; do envs+=("$1"); shift; done; shift
  { header; echo "command: env ${envs[*]} /usr/bin/time -v $BIN --open $design --plate-use-sample --run-plate $* --cpu-threads 0 --dump-plate-json $L/dumps/$id.json"; } > $L/$id.log
  env -u CRYO_HOST_THREADS -u CRYO_SOLVER_THREADS "${envs[@]}" /usr/bin/time -v $BIN --open $design --plate-use-sample --run-plate "$@" --cpu-threads 0 --dump-plate-json $L/dumps/$id.json >> $L/$id.log 2>&1; local rc=$?
  echo "exit: $rc" >> $L/$id.log
  say "run $id exit $rc | $(grep -m1 '^plate-e2e: run-plate' $L/$id.log) | $(grep -m1 'SKIP' $L/$id.log | cut -c1-260) | wall $(grep -m1 'Elapsed (wall clock)' $L/$id.log | sed 's/.*): //') rss_kB $(grep -m1 'Maximum resident set size' $L/$id.log | sed 's/.*: //') | dump $( [ -f $L/dumps/$id.json ] && sha256sum $L/dumps/$id.json | cut -d' ' -f1 || echo none)"
}
one lvp-0p25  $P25  VK_DRIVER_FILES=$LVP -- --plate-backend gpu
one lvp-0p175 $P175 VK_DRIVER_FILES=$LVP -- --plate-backend gpu
one gb10-0p175 $P175 -- --plate-backend gpu --plate-device $GB10
one cpu-0p175 $P175 --
say "expected: lvp-0p25 exit 0 dump 23fd98084d34...; lvp-0p175 exit 125 naming GF 227176224, dump equal to cpu-0p175; gb10-0p175 exit 0 dump c21d2fe84a9b..."
cmp $L/dumps/lvp-0p175.json $L/dumps/cpu-0p175.json && say "cmp: llvmpipe fallback dump byte-equal to the CPU dump"
cmp $L/dumps/cpu-0p175.json $S/w3c/dumps/r9-probe-0p175-tN.json && say "cmp: CPU 0.175 dump byte-equal to W3c r9"

say "--- 7: full mingw cross build"
h=$(heavy); [ -n "$h" ] && say "note: heavy before cross build: $h"
mv $WT/native/build/check-mingw-cross $WT/native/build/check-mingw-cross.old-$TAG 2>/dev/null
T0=$(date +%s); (cd $WT/native && cmake --preset check-mingw-cross) > $L/cross-configure.log 2>&1; rc=$?; say "cross configure exit $rc"
(cd $WT/native && cmake --build --preset check-mingw-cross -j 8) > $L/cross-build.log 2>&1; rc=$?
say "cross build exit $rc ($(( $(date +%s)-T0 )) s); last line: $(tail -1 $L/cross-build.log | cut -c1-160); warning lines: $(grep -c 'warning:' $L/cross-build.log); by file: $(grep 'warning:' $L/cross-build.log | sed 's/:[0-9]*:[0-9]*: warning.*\[/ [/' | sort | uniq -c | tr '\n' ';' | cut -c1-600)"
[ $rc = 0 ] && rm -rf $WT/native/build/check-mingw-cross.old-$TAG
st=$(git -C $WT status --porcelain); say "status at the end: ${st:-clean}; HEAD $(git -C $WT rev-parse HEAD)"
say "=== lead gates (run window) $TAG end"
