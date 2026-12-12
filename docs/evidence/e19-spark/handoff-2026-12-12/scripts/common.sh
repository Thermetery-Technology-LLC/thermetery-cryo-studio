# E19 W5 round 2 (no-cap change) on the DGX Spark: the lead's gates. Shared settings. Sourced, not run.
WT=/home/jiachengliu/cryo-wt/e19
S=/home/jiachengliu/e19-scratch
N=$S/w5/nocap
BR=agent/e19/cap-default-voxel-caps
MERGE=9d193f8d4962fc50a0be1dc63ec63197872d9fd0     # the S0 merge the round is built on
OLDCAP=0824370e682e3b52a1d90b979a89302b69cd7948    # the cap tip before the round
BIN=$WT/native/build/dev-linux-gcc/apps/cryostudio/cryostudio
GB10=70ebe0dcbe0c2dffc0e0a87038c1d462
LVP=/usr/share/vulkan/icd.d/lvp_icd.json
stamp() { date -u +%Y-%m-%dT%H:%M:%SZ; }
heavy() { ps -eo pid,etimes,pcpu,args --sort=-pcpu | grep -E 'cryostudio|e19_alpha|ctest|ninja|cmake|cc1plus|mingw|collect2|/bin-' | grep -v grep | cut -c1-200; }
header() {
  echo "log start: $(stamp)"
  echo "commit: $(git -C $WT log -1 --format='%H %s')"
  echo "branch: $(git -C $WT rev-parse --abbrev-ref HEAD)"
  echo "status --porcelain:"; git -C $WT status --porcelain; echo "(end of status)"
  echo "binary: $BIN"
  echo "binary sha256: $(sha256sum $BIN | cut -d' ' -f1)"
  echo "binary lines with HEAD's SHA: $(grep -a -c "$(git -C $WT rev-parse HEAD)" $BIN)"
}
quiet_wait() {  # waits up to 300 s for a 1-minute load below 2.0; prints quiet or loaded
  local waited=0
  while awk '{exit !($1>=2.0)}' /proc/loadavg && [ $waited -lt 300 ]; do sleep 15; waited=$((waited+15)); done
  if [ -z "$(heavy)" ] && awk '{exit !($1<2.0)}' /proc/loadavg; then echo quiet; else echo loaded; fi
}
