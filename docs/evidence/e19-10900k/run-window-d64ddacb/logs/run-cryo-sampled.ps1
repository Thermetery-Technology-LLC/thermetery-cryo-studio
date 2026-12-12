param([string]$Tag, [string]$ArgLine, [string]$Exe = "D:\thermetery-wt-e19\native\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe")
# Runs cryostudio.exe once with the given argument line (thread variables cleared), samples the
# peak working set and the largest private bytes every 100 ms, and writes stdout/stderr and a
# summary to D:\thermetery-wt-e19-scratch\rw2\<Tag>.*
$S = "D:\thermetery-wt-e19-scratch\rw2"
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $Exe; $psi.Arguments = $ArgLine
$psi.UseShellExecute = $false; $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true
foreach ($v in "CRYO_HOST_THREADS", "CRYO_SOLVER_THREADS", "CRYO_HOST_MEMORY_BYTES", "CRYO_REPEAT_RUNS", "CRYO_SPV_DIR") { $psi.EnvironmentVariables.Remove($v) }
$sess1 = (query session) -join "`n"
$start = (Get-Date).ToUniversalTime()
$t = Get-Date
$p = [System.Diagnostics.Process]::Start($psi)
$so = $p.StandardOutput.ReadToEndAsync(); $se = $p.StandardError.ReadToEndAsync()
$peak = 0; $priv = 0
while (-not $p.HasExited) {
  try { $p.Refresh(); if ($p.PeakWorkingSet64 -gt $peak) { $peak = $p.PeakWorkingSet64 }; if ($p.PrivateMemorySize64 -gt $priv) { $priv = $p.PrivateMemorySize64 } } catch {}
  Start-Sleep -Milliseconds 100
}
$p.WaitForExit()
$wall = ((Get-Date) - $t).TotalSeconds
$so.Result | Out-File "$S\$Tag.stdout.txt" -Encoding utf8
$se.Result | Out-File "$S\$Tag.stderr.txt" -Encoding utf8
$sess2 = (query session) -join "`n"
$summary = @(
  "tag $Tag",
  "command: $Exe $ArgLine",
  "env: CRYO_HOST_THREADS, CRYO_SOLVER_THREADS, CRYO_HOST_MEMORY_BYTES, CRYO_REPEAT_RUNS removed",
  "start $($start.ToString('u'))",
  "query session before:", $sess1,
  "$Tag exit $($p.ExitCode) wall $([math]::Round($wall,2)) s peakWorkingSet $peak bytes maxPrivateSampled $priv bytes",
  "query session after:", $sess2,
  "stdout:", $so.Result.Trim(), "stderr:", $se.Result.Trim()
) -join "`n"
$summary | Out-File "$S\$Tag.summary.txt" -Encoding utf8
$summary
