#!/usr/bin/env bash
# G1 evidence for the run window, round 1: click-to-stop times of the plate job, measured with the
# headless cancel probe (--plate-cancel-probe, lead ruling 30) on a COPY of the gated binary, outside the
# E19 folder. Nothing is edited, nothing is pushed. Usage: g1.sh <tag> <cases...>
#   cases: cpu20 gpu20 cpu40 gpu40   (run in the order given, one run at a time)
set -u
source /home/jiachengliu/e19-scratch/w5/nocap/gates/common.sh
RW=/home/jiachengliu/e19-scratch/runwin; G1=$RW/g1
TAG=${1:?tag}; shift; L=$G1/logs/$TAG; M=$G1/g1-$TAG.log
[ -e "$L" ] && { echo "STOP: $L exists"; exit 1; }
mkdir -p "$L"
PB=$G1/cryostudio-probe            # the copy, made by the caller
D20=$S/w5/nocap/s12/designs/probe-0.0001224.design.json
D40=$S/w5/nocap/s12/designs/probe-0.0000972.design.json
say() { echo "[$(stamp)] $*" | tee -a "$M"; }
say "=== G1 $TAG start; binary copy sha256 $(sha256sum $PB | cut -d' ' -f1); lines with the folder's HEAD $(git -C $WT rev-parse HEAD): $(grep -a -c "$(git -C $WT rev-parse HEAD)" $PB)"
say "designs: $(sha256sum $D20 $D40 | tr '\n' ';')"
h=$(heavy); [ -n "$h" ] && { say "STOP: heavy processes running: $h"; exit 12; }

one() { # id design engine trigger
  local id=$1 design=$2 engine=$3 trig=$4; local args=(--open "$design" --plate-use-sample --run-plate)
  [ "$engine" = gpu ] && args+=(--plate-backend gpu --plate-device $GB10)
  args+=(--plate-cancel-probe "$trig")
  local q; q=$(heavy); if [ -z "$q" ]; then q=quiet; else q="loaded: $(echo "$q" | tr '\n' ';' | cut -c1-120)"; fi   # no other heavy process (the load average of the run before is not waited out)
  { echo "log start: $(stamp); state before: $q; loadavg $(cat /proc/loadavg)"; echo "command: /usr/bin/time -v $PB ${args[*]}"; } > $L/$id.log
  env -u CRYO_HOST_THREADS -u CRYO_SOLVER_THREADS -u CRYO_HOST_MEMORY_BYTES /usr/bin/time -v $PB "${args[@]}" >> $L/$id.log 2>&1; local rc=$?
  echo "exit: $rc" >> $L/$id.log
  say "run $id [$q] exit $rc | $(grep -m1 -E 'plate-probe: (cancel|destroy) requested' $L/$id.log | sed 's/plate-probe: //') | $(grep -E 'plate-probe: (stopped after|destructor returned|the job finished|FAIL|SKIP)' $L/$id.log | sed 's/plate-probe: //' | tr '\n' ';' | cut -c1-240) | wall $(grep -m1 'Elapsed (wall clock)' $L/$id.log | sed 's/.*): //') rss_kB $(grep -m1 'Maximum resident set size' $L/$id.log | sed 's/.*: //')"
}
timeline() { # id -> prints "first-solve-ms end-ms" from a finished run's log
  local f=$L/$1.log
  local ts te
  ts=$(grep -m1 -E 'plate-probe: t=[0-9.]+ ms solve=1 iteration=0 ' $f | sed -E 's/.*t=([0-9.]+) ms.*/\1/')
  te=$(grep -m1 'the job finished before the trigger' $f | sed -E 's/.*t=([0-9.]+) ms.*/\1/')
  echo "${ts:-0} ${te:-0}"
}
for c in "$@"; do
  case $c in cpu20) D=$D20; E=cpu;; gpu20) D=$D20; E=gpu;; cpu40) D=$D40; E=cpu;; gpu40) D=$D40; E=gpu;; *) say "unknown case $c"; continue;; esac
  say "--- case $c: design $(basename $D), engine $E"
  one $c-timeline $D $E fraction:2          # runs to the end: exit 1 expected, gives the phases and the whole time
  say "phases of $c: $(grep -E 'plate-probe: t=[0-9.]+ ms (note|engine)=' $L/$c-timeline.log | sed 's/plate-probe: //' | tr '\n' ';' | cut -c1-700)"
  say "solve of $c: first report $(grep -m1 -E 'solve=1 iteration=0 ' $L/$c-timeline.log | sed 's/plate-probe: //'); last report $(grep -E 'plate-probe: t=[0-9.]+ ms solve=' $L/$c-timeline.log | tail -1 | sed 's/plate-probe: //'); solve reports printed $(grep -c -E 'plate-probe: t=[0-9.]+ ms solve=' $L/$c-timeline.log)"
  for f in 0.1 0.5 0.9; do one $c-f$f $D $E fraction:$f; done
  for n in "voxelizing mesh" "classifying voids" "detecting wetted surfaces" "applying heat loads"; do one "$c-note-${n// /_}" $D $E "note:$n"; done
  read TS TE <<< "$(timeline $c-timeline)"
  say "ms triggers of $c from the timeline: first solve report at $TS ms, end at $TE ms"
  if [ $E != gpu ]; then say "no ms triggers for $c: the CPU engine reports and checks the cancel every iteration"
  elif awk -v a="$TS" -v b="$TE" 'BEGIN{exit !(b>a && a>0)}'; then
    for k in 1 2 3 4 5 6; do
      ms=$(awk -v a="$TS" -v b="$TE" -v k=$k 'BEGIN{printf "%d", a + (b-a)*k/7.3}')
      one $c-ms$k $D $E ms:$ms
    done
  else say "no ms triggers for $c: the timeline has no solve report or no end line"; fi
  one $c-f0.5-destroy $D $E fraction:0.5,destroy
done
say "=== G1 $TAG end; other processes: $(heavy | tr '\n' ';' | cut -c1-300)"
