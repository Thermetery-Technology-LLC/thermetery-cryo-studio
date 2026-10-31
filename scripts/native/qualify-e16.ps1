<#
.SYNOPSIS
  Record reproducible E16 CPU workload evidence. Never dispatches cloud CI or publishes.
.DESCRIPTION
  Runs fresh benchmark processes sequentially. Full input/result JSON stays in OutDir;
  summary.json retains identities, stage costs, process high-water memory and probes.
  Budgets apply only to the three named automatic workloads on the recorded host.
  Uniform/fixed Adaptive/reference differences do not establish equal accuracy or speedup.
#>
[CmdletBinding()]
param(
  [string]$BuildDir = 'native/build/dev-w64devkit',
  [string]$OutDir = 'native/build/dev-w64devkit/e16-qualified',
  [ValidateRange(3, 10)][int]$Repeats = 3
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$build = if ([IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $repo $BuildDir }
$destination = if ([IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path $repo $OutDir }
$exe = Join-Path $build 'apps/cryostudio/cryostudio_e16_benchmark.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw "Build the E16 benchmark first: $exe" }
New-Item -ItemType Directory -Force -Path $destination | Out-Null
$startSha = (git -C $repo rev-parse HEAD).Trim()
$dirty = @(git -C $repo status --porcelain)
$binarySha = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
$rows = @()
$budgets = @()
foreach ($case in @('sample-e0', 'contact-assembly', 'curved-cavity')) {
  foreach ($method in @('auto-default', 'adaptive', 'uniform', 'reference')) {
    $sameMethod = @()
    for ($repeat = 1; $repeat -le $Repeats; ++$repeat) {
      $path = Join-Path $destination "$case-$method-$repeat.json"
      & $exe $case $method $path
      if ($LASTEXITCODE -ne 0) { throw "Benchmark failed: $case $method $repeat" }
      $run = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
      $row = [ordered]@{
        workload = $case; method = $method; repeat = $repeat
        inputFnv1a64 = $run.inputFnv1a64; resultFnv1a64 = $run.resultFnv1a64
        binaryFnv1a64 = $run.binaryFnv1a64; milliseconds = $run.milliseconds
        processMemory = $run.processMemory; resources = $run.resources
        TmaxK = $run.result.Tmax; sourceMeanK = $run.result.TbaseAvg
        energyBalance = $run.result.energyBalance; resolution = $run.result.adaptive.resolution
        resolutionReason = $run.result.adaptive.resolutionReason
        probes = $run.probes; warnings = $run.result.warnings
      }
      $rows += $row; $sameMethod += $row
    }
    if (@($sameMethod.inputFnv1a64 | Select-Object -Unique).Count -ne 1 -or
        @($sameMethod.resultFnv1a64 | Select-Object -Unique).Count -ne 1 -or
        @($sameMethod.binaryFnv1a64 | Select-Object -Unique).Count -ne 1) {
      throw "Replay identity changed: $case $method"
    }
    if ($method -eq 'auto-default') {
      $times = @($sameMethod | ForEach-Object { $_.milliseconds.totalSolvePath } | Sort-Object)
      $median = if ($Repeats % 2) { $times[[int][Math]::Floor($Repeats / 2)] } else {
        ($times[$Repeats / 2 - 1] + $times[$Repeats / 2]) / 2
      }
      $peak = ($sameMethod | ForEach-Object { $_.processMemory.peakWorkingSetBytes } | Measure-Object -Maximum).Maximum
      $target = @($sameMethod | Where-Object { $_.resolution -ne 'targetMet' }).Count -eq 0
      $budgets += [ordered]@{ workload = $case; medianSolveMs = $median; maxProcessPeakBytes = $peak
        solveBudgetMs = 5000; processPeakBudgetBytes = 536870912
        resolutionTargetMet = $target; pass = $median -le 5000 -and $peak -gt 0 -and $peak -le 536870912 -and $target }
    }
  }
}
$failures = @()
foreach ($method in @('cancel', 'dof-budget', 'mesh-budget')) {
  $path = Join-Path $destination "failure-$method.json"
  & $exe 'sample-e0' $method $path
  if ($LASTEXITCODE -ne 0) { throw "Expected-refusal benchmark failed: $method" }
  $run = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
  if ($run.result.ok -or $null -ne $run.result.adaptive) { throw "Refusal published a partial field: $method" }
  $failures += [ordered]@{ method = $method; milliseconds = $run.milliseconds
    warnings = $run.result.warnings; error = $run.result.error; resultFnv1a64 = $run.resultFnv1a64 }
}
if ((git -C $repo rev-parse HEAD).Trim() -ne $startSha -or
    (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash -ne $binarySha) {
  throw 'Source revision or benchmark binary changed during measurement'
}
$summary = [ordered]@{
  schema = 'e16-qualification-1'; sourceCommit = $startSha; workingTreeAtStart = $dirty
  binarySha256 = $binarySha; environment = $run.environment; repeats = $Repeats
  comparisonPolicy = 'Usability budgets only. No equal-accuracy or speedup claim from cross-method differences.'
  memoryScope = 'Whole-process high-water counters include fixtures and result serialization.'
  workloadBudgets = $budgets; failures = $failures; runs = $rows
  pass = @($budgets | Where-Object { -not $_.pass }).Count -eq 0
}
$summary | ConvertTo-Json -Depth 30 | Set-Content -LiteralPath (Join-Path $destination 'summary.json') -Encoding utf8
$budgets | ForEach-Object { [pscustomobject]$_ } | Format-Table workload, medianSolveMs, maxProcessPeakBytes, resolutionTargetMet, pass
if (-not $summary.pass) { throw 'E16 named workload budget failed; inspect summary.json' }
