<#
.SYNOPSIS
  Run the GPU-labeled ctest gates locally (on the RX 6800M) and write a machine-readable report.

.DESCRIPTION
  D-N2: GPU tests carry the ctest label `gpu`. They are COMPILED in CI but EXECUTED only on a
  real GPU box, because the CI runners have no discrete GPU. This script runs `ctest -L gpu` in a
  configured build dir and emits validation/reports/gpu-<sha>.json - release-blocking (not
  merge-blocking). It is MANDATORY for PRs touching native/shaders/** or libs/conduction/src/vk/**.

  N0.2 status: NO gpu-labeled tests exist yet (they arrive with the N1.3 GPU CG engine). This
  script handles the empty case gracefully - it writes a report with testCount=0 and status
  "no-gpu-tests" and exits 0, so wiring it now is safe.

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
$toolRoot = if ($env:CRYO_TOOLCHAIN_ROOT) { $env:CRYO_TOOLCHAIN_ROOT } else { 'C:\Users\Administrator\tools\native-toolchain' }
$env:PATH = (Join-Path $toolRoot 'w64devkit\bin') + ';' + $env:PATH

# Current commit sha (best-effort).
$sha = 'unknown'
try {
  $sha = (& git -C $repoRoot rev-parse --short HEAD).Trim()
} catch { }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$reportPath = Join-Path $OutDir "gpu-$sha.json"
$timestamp  = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')

if (-not (Test-Path (Join-Path $BuildDir 'CMakeCache.txt'))) {
  $report = [ordered]@{
    schema = 'cryo-gpu-gate-v1'; sha = $sha; timestamp = $timestamp
    status = 'error'; message = "build dir not configured: $BuildDir"
    testCount = 0; passed = 0; failed = 0; tests = @()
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
    schema = 'cryo-gpu-gate-v1'; sha = $sha; timestamp = $timestamp
    status = 'no-gpu-tests'
    message = 'No ctest tests carry the "gpu" label yet (expected until N1.3 lands the GPU CG engine).'
    buildDir = "$BuildDir"; testCount = 0; passed = 0; failed = 0; tests = @()
  }
  $report | ConvertTo-Json -Depth 6 | Out-File -Encoding utf8 $reportPath
  Write-Host "[gpu-gates] no gpu-labeled tests - wrote $reportPath (status=no-gpu-tests), exit 0"
  exit 0
}

# Run them. ctest exit code != 0 means at least one failed; we still write a report.
$runLines = & ctest --test-dir $BuildDir -L gpu --output-on-failure 2>&1
$ctestExit = $LASTEXITCODE
$runLines | ForEach-Object { Write-Host ([string]$_) }

$passed = 0; $failed = 0; $tests = @()
foreach ($line in $runLines) {
  $s = [string]$line
  if ($s -match '^\s*\d+/\d+\s+Test\s+#\d+:\s+(.+?)\s+\.+\s+(Passed|Failed)\s+(.+)$') {
    $name = $Matches[1].Trim()
    $ok   = ($Matches[2] -eq 'Passed')
    if ($ok) { $passed++ } else { $failed++ }
    $tests += [ordered]@{ name = $name; passed = $ok; detail = $Matches[3].Trim() }
  }
}

$status = if ($ctestExit -eq 0 -and $failed -eq 0) { 'pass' } else { 'fail' }
$report = [ordered]@{
  schema = 'cryo-gpu-gate-v1'; sha = $sha; timestamp = $timestamp
  status = $status; buildDir = "$BuildDir"
  testCount = $gpuTestNames.Count; passed = $passed; failed = $failed
  ctestExit = $ctestExit; tests = $tests
}
$report | ConvertTo-Json -Depth 6 | Out-File -Encoding utf8 $reportPath
Write-Host "[gpu-gates] status=$status passed=$passed failed=$failed - wrote $reportPath"

exit $(if ($status -eq 'pass') { 0 } else { 1 })
