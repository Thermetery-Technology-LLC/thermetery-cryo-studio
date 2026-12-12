#!/usr/bin/env bash
# Cost of round 2's GPU sub-chunks on an uncancelled monitored solve: the round-1 binary and the
# round-2 binary run the same command alternately on the GB10; the probe trigger fraction:2 never
# fires, so each run goes to its end (exit 1 by design) and prints its whole time.
# Usage: p10cost.sh <tag>
set -u
S=/home/jiachengliu/e19-scratch; G=$S/runwin/g2; TAG=${1:?tag}; OUT=$G/p10cost-$TAG.log
[ -e "$OUT" ] && { echo "STOP: $OUT exists"; exit 1; }
OLD=$S/runwin/g1/cryostudio-probe-b118f4b1; NEW=$S/runwin/g1/cryostudio-probe; GB10=70ebe0dcbe0c2dffc0e0a87038c1d462
echo "start $(date -u +%Y-%m-%dT%H:%M:%SZ); OLD $(sha256sum $OLD | cut -c1-64); NEW $(sha256sum $NEW | cut -c1-64)" > $OUT
for d in $S/w5/nocap/s12/designs/probe-0.0001224.design.json $S/probe-0p25mm-nokeys.design.json; do
  for i in 1 2 3 4 5; do for b in OLD NEW; do
    env -u CRYO_HOST_THREADS -u CRYO_SOLVER_THREADS -u CRYO_HOST_MEMORY_BYTES ${!b} --open $d --plate-use-sample --run-plate --plate-backend gpu --plate-device $GB10 --plate-cancel-probe fraction:2 > $G/p10cost-run.tmp 2>&1; rc=$?
    echo "$(date -u +%H:%M:%SZ) $(basename $d) run $i $b exit $rc | $(grep -E 'the job finished before the trigger|SKIP|FAIL' $G/p10cost-run.tmp | tr '\n' ';') | solve reports $(grep -c -E 'plate-probe: t=[0-9.]+ ms solve=' $G/p10cost-run.tmp)" >> $OUT
  done; done
done
rm -f $G/p10cost-run.tmp; echo "end $(date -u +%Y-%m-%dT%H:%M:%SZ)" >> $OUT
