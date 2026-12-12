#!/usr/bin/env bash
# G2 evidence for the run window, round 2: click-to-stop times of the loop, coupled and transient
# jobs, measured with the headless cancel probe on a COPY of the gated binary, outside the E19
# folder. Nothing is edited, nothing is pushed. Usage: g2.sh <tag> <cases...>
#   cases: <lane>-<engine> with lane in transient loop coupled and engine in cpu gpu
set -u
source /home/jiachengliu/e19-scratch/w5/nocap/gates/common.sh
RW=/home/jiachengliu/e19-scratch/runwin; G2=$RW/g2
TAG=${1:?tag}; shift; L=$G2/logs/$TAG; M=$G2/g2-$TAG.log
[ -e "$L" ] && { echo "STOP: $L exists"; exit 1; }
mkdir -p "$L"
PB=$RW/g1/cryostudio-probe            # the copy, made by the caller
export CRYO_VALIDATION_DIR=$WT/validation
say() { echo "[$(stamp)] $*" | tee -a "$M"; }
say "=== G2 $TAG start; binary copy sha256 $(sha256sum $PB | cut -d' ' -f1); lines with the folder's HEAD $(git -C $WT rev-parse HEAD): $(grep -a -c "$(git -C $WT rev-parse HEAD)" $PB)"
say "designs: $(sha256sum $G2/designs/*.json | tr '\n' ';')"
h=$(heavy); [ -n "$h" ] && { say "STOP: heavy processes running: $h"; exit 12; }

one() { # id engine trigger run-args...
  local id=$1 engine=$2 trig=$3; shift 3; local args=("$@")
  [ "$engine" = gpu ] && args+=(--plate-backend gpu --plate-device $GB10)
  args+=(--plate-cancel-probe "$trig")
  local q; q=$(heavy); if [ -z "$q" ]; then q=quiet; else q="loaded: $(echo "$q" | tr '\n' ';' | cut -c1-120)"; fi
  { echo "log start: $(stamp); state before: $q; loadavg $(cat /proc/loadavg)"; echo "command: /usr/bin/time -v $PB ${args[*]}"; } > $L/$id.log
  env -u CRYO_HOST_THREADS -u CRYO_SOLVER_THREADS -u CRYO_HOST_MEMORY_BYTES /usr/bin/time -v $PB "${args[@]}" >> $L/$id.log 2>&1; local rc=$?
  echo "exit: $rc" >> $L/$id.log
  say "run $id [$q] exit $rc | $(grep -m1 -E 'plate-probe: (cancel|destroy) requested' $L/$id.log | sed 's/plate-probe: //') | $(grep -E 'plate-probe: (stopped after|destructor returned|the job finished|FAIL|SKIP)' $L/$id.log | sed 's/plate-probe: //' | tr '\n' ';' | cut -c1-240) | wall $(grep -m1 'Elapsed (wall clock)' $L/$id.log | sed 's/.*): //') rss_kB $(grep -m1 'Maximum resident set size' $L/$id.log | sed 's/.*: //')"
}
for c in "$@"; do
  lane=${c%-*}; E=${c#*-}
  case $lane in
    transient) RUN=(--open $G2/designs/transient-e9-step-0p175.design.json --plate-use-sample --run-transient --transient-duration 5 --transient-dtmax 1);;
    loop)      RUN=(--open $G2/designs/loop-series-e0-0p175.design.json --plate-use-sample --run-plate-loop);;
    coupled)   RUN=(--open $G2/designs/coupled-demo2-0p175.design.json --plate-use-sample --run-plate --plate-solve-for die:85);;
    *) say "unknown case $c"; continue;;
  esac
  say "--- case $c: ${RUN[*]}"
  one $c-timeline $E fraction:2 "${RUN[@]}"     # runs to the end: exit 1 expected
  f=$L/$c-timeline.log
  say "notes of $c: $(grep -E 'plate-probe: t=[0-9.]+ ms (note|engine)=' $f | sed 's/plate-probe: //' | tr '\n' ';' | cut -c1-900)"
  say "solves of $c: $(grep -E 'plate-probe: t=[0-9.]+ ms solve=[0-9]+ iteration=0 ' $f | sed -E 's/plate-probe: t=([0-9.]+) ms solve=([0-9]+).*/solve \2 starts at \1 ms/' | tr '\n' ';' | cut -c1-900); solve reports printed $(grep -c -E 'plate-probe: t=[0-9.]+ ms solve=' $f); last: $(grep -E 'plate-probe: t=[0-9.]+ ms solve=' $f | tail -1 | sed 's/plate-probe: //')"
  TS=$(grep -m1 -E 'plate-probe: t=[0-9.]+ ms solve=1 iteration=0 ' $f | sed -E 's/.*t=([0-9.]+) ms.*/\1/')
  TE=$(grep -m1 -E 'the job finished before the trigger' $f | sed -E 's/.*t=([0-9.]+) ms.*/\1/')
  say "ms triggers of $c from the timeline: first solve report at ${TS:-none} ms, end at ${TE:-none} ms"
  if awk -v a="${TS:-0}" -v b="${TE:-0}" 'BEGIN{exit !(b>a && a>0)}'; then
    for k in 1 2 3 4 5 6; do
      ms=$(awk -v a="$TS" -v b="$TE" -v k=$k 'BEGIN{printf "%d", a + (b-a)*k/7.3}')
      one $c-ms$k $E ms:$ms "${RUN[@]}"
    done
    ms=$(awk -v a="$TS" -v b="$TE" 'BEGIN{printf "%d", a + (b-a)*0.45}')
    one $c-ms-destroy $E ms:$ms,destroy "${RUN[@]}"
  else say "no ms triggers for $c: the timeline has no solve report or no end line"; fi
done
say "=== G2 $TAG end; other processes: $(heavy | tr '\n' ';' | cut -c1-300)"
