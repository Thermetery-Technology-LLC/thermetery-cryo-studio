<#
.SYNOPSIS
  Run the GPU-labeled ctest gates locally (on the RX 6800M) and write a machine-readable report.

.DESCRIPTION
  D-N2: GPU tests carry the ctest label `gpu`. They are COMPILED in CI but EXECUTED only on a
  real GPU box, because the CI runners have no discrete GPU. This script runs `ctest -L gpu` in a
  configured build dir and emits validation/reports/gpu-<sha>.json - release-blocking (not
  merge-blocking). It is MANDATORY for PRs touching native/shaders/** or libs/conduction/src/vk/**.

  N1.3: the three gpu suites exist (gpu::cg_parity, gpu::cg_determinism, gpu::cg_perf). The
  report content is a pure function of the commit + the box: the date is the COMMIT's own
  timestamp (git %cI - never wall clock), the device name is parsed from the suites'
  "[gpu] device=" line, and the perf numbers from gpu::cg_perf's "[gpu] perf ms/iter=" line.
  Suites exit 125 (ctest SKIP_RETURN_CODE) where no shaderFloat64 device exists, so a no-GPU
  box yields status "skipped", never "fail".

.PARAMETER BuildDir
  A configured+built CMake build dir. Default: native/build/dev-w64devkit.

.PARAMETER OutDir
  Report output dir. Default: repo-root validation/reports.
#>
[CmdletBinding()]
param(
  [string]$BuildDir,
  [string]$OutDir
)

$ErrorActionPreference = 'Stop'

# Resolve repo root from this script's location: scripts/native/ -> repo root is two up.
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot  = Resolve-Path (Join-Path $scriptDir '..\..')

if (-not $BuildDir) { $BuildDir = Join-Path $repoRoot 'native\build\dev-w64devkit' }
if (-not $OutDir)   { $OutDir   = Join-Path $repoRoot 'validation\reports' }

# Toolchain on PATH (ctest lives in w64devkit).
$toolRoot = if ($env:CRYO_TOOLCHAIN_ROOT) { $env:CRYO_TOOLCHAIN_ROOT } else { 'D:\cryo-toolchain' }
$env:PATH = (Join-Path $toolRoot 'w64devkit\bin') + ';' + $env:PATH

# Commit identity: short sha + the COMMIT's own timestamp (deterministic report content).
$sha = 'unknown'
$commitDate = 'unknown'
try {
  $sha        = (& git -C $repoRoot rev-parse --short HEAD).Trim()
  $commitDate = (& git -C $repoRoot show -s --format=%cI HEAD).Trim()
} catch { }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$reportPath = Join-Path $OutDir "gpu-$sha.json"

if (-not (Test-Path (Join-Path $BuildDir 'CMakeCache.txt'))) {
  $report = [ordered]@{
    schema = 'cryo-gpu-gate-v1'; sha = $sha; commitDate = $commitDate
    status = 'error'; message = "build dir not configured: $BuildDir"
    device = $null; testCount = 0; passed = 0; failed = 0; skipped = 0; tests = @(); perf = $null
  }
  $report | ConvertTo-Json -Depth 6 | Out-File -Encoding utf8 $reportPath
  Write-Host "[gpu-gates] ERROR: $BuildDir is not a configured build dir. Report: $reportPath"
  exit 1
}

Write-Host "[gpu-gates] running: ctest -L gpu  (build=$BuildDir)"

# Enumerate gpu-labeled tests first (so the empty case is explicit, not a ctest 'no tests' error).
$listLines = & ctest --test-dir $BuildDir -L gpu -N 2>&1
$gpuTestNames = @()
foreach ($line in $listLines) {
  $s = [string]$line
  if ($s -match '^\s*Test\s+#\d+:\s+(.+?)\s*$') { $gpuTestNames += $Matches[1] }
}

if ($gpuTestNames.Count -eq 0) {
  $report = [ordered]@{
    schema = 'cryo-gpu-gate-v1'; sha = $sha; commitDate = $commitDate
    status = 'no-gpu-tests'
    message = 'No ctest tests carry the "gpu" label - unexpected past N1.3.'
    device = $null; testCount = 0; passed = 0; failed = 0; skipped = 0; tests = @(); perf = $null
  }
  $report | ConvertTo-Json -Depth 6 | Out-File -Encoding utf8 $reportPath
  Write-Host "[gpu-gates] no gpu-labeled tests - wrote $reportPath (status=no-gpu-tests), exit 0"
  exit 0
}

# Run VERBOSE so passing-test stdout (device name, perf numbers) is captured for the report.
$runLines = & ctest --test-dir $BuildDir -L gpu -V 2>&1
$ctestExit = $LASTEXITCODE
$runLines | ForEach-Object { Write-Host ([string]$_) }

$passed = 0; $failed = 0; $skipped = 0; $tests = @()
$device = $null; $msPerIter = $null; $bandwidthGBs = $null; $perfCells = $null
$bandwidthModel = $null
foreach ($line in $runLines) {
  $s = [string]$line
  if ($s -match '^\s*\d+/\d+\s+Test\s+#\d+:\s+(.+?)\s+\.+\s*(.+?)\s+([\d.]+)\s+sec\s*$') {
    $name    = $Matches[1].Trim()
    $verdict = $Matches[2].Trim()
    $secs    = $Matches[3].Trim()
    $result = 'failed'
    if ($verdict -match 'Passed')      { $result = 'passed';  $passed++ }
    elseif ($verdict -match 'Skipped') { $result = 'skipped'; $skipped++ }
    else                               { $failed++ }
    $tests += [ordered]@{ name = $name; result = $result; seconds = [double]$secs }
  }
  if ($null -eq $device -and $s -match '\[gpu\] device=(.+?)\s+\(vendorID') {
    $device = $Matches[1].Trim()
  }
  if ($s -match '\[gpu\] perf ms/iter=([\d.]+).*?@\s*(\d+)\s+cells.*?bandwidth\s+([\d.]+)\s+GB/s\s+\((\d+)\s+B/cell/iter model\)') {
    $msPerIter    = [double]$Matches[1]
    $perfCells    = [long]$Matches[2]
    $bandwidthGBs = [double]$Matches[3]
    # The model string is PARSED from the test's own label so report and divisor cannot drift
    # (the pre-Chebyshev reports hardcoded '160 B/cell/iter nominal' here, which went stale
    # when the traffic model moved to 256 B/cell/iter).
    $bandwidthModel = "$($Matches[4]) B/cell/iter nominal"
  }
}

$status = 'fail'
if ($ctestExit -eq 0 -and $failed -eq 0) {
  if ($passed -gt 0) { $status = 'pass' } else { $status = 'skipped' }
}
$perf = $null
if ($null -ne $msPerIter) {
  $perf = [ordered]@{
    msPerIter = $msPerIter; gateMsPerIter = 2.0; cells = $perfCells
    estBandwidthGBs = $bandwidthGBs; bandwidthModel = $bandwidthModel
  }
}
$report = [ordered]@{
  schema = 'cryo-gpu-gate-v1'; sha = $sha; commitDate = $commitDate
  status = $status; device = $device
  testCount = $gpuTestNames.Count; passed = $passed; failed = $failed; skipped = $skipped
  ctestExit = $ctestExit; tests = $tests; perf = $perf
}
$report | ConvertTo-Json -Depth 6 | Out-File -Encoding utf8 $reportPath
Write-Host "[gpu-gates] status=$status passed=$passed failed=$failed skipped=$skipped - wrote $reportPath"

exit $(if ($status -eq 'fail') { 1 } else { 0 })
