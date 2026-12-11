param([string]$Tag, [string]$ArgLine, [string]$Threads1 = "no")
# Runs e19_alpha once with the given argument line, samples peak working set every 100 ms,
# writes stdout/stderr and a summary line to D:\thermetery-wt-e19-scratch\w6\<Tag>.*
$ErrorActionPreference = "Stop"
$S = "D:\thermetery-wt-e19-scratch\w6"
$exe = "D:\thermetery-wt-e19\native\build\e19-alpha\spikes\e19_alpha\e19_alpha.exe"
Remove-Item Env:\CRYO_HOST_THREADS, Env:\CRYO_SOLVER_THREADS -ErrorAction SilentlyContinue
if ($Threads1 -eq "yes") { $env:CRYO_HOST_THREADS = "1" }
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = $exe; $psi.Arguments = $ArgLine
$psi.UseShellExecute = $false; $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true
$psi.EnvironmentVariables.Remove("CRYO_SOLVER_THREADS")
if ($Threads1 -eq "yes") { $psi.EnvironmentVariables["CRYO_HOST_THREADS"] = "1" } else { $psi.EnvironmentVariables.Remove("CRYO_HOST_THREADS") }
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
  "command: e19_alpha.exe $ArgLine",
  "env: CRYO_HOST_THREADS=$(if ($Threads1 -eq 'yes') {'1'} else {'unset'}) CRYO_SOLVER_THREADS=unset",
  "start $($start.ToString('u'))",
  "query session before:", $sess1,
  "$Tag exit $($p.ExitCode) wall $([math]::Round($wall,2)) s peakWorkingSet $peak bytes maxPrivateSampled $priv bytes",
  "query session after:", $sess2
) -join "`n"
$summary | Out-File "$S\$Tag.summary.txt" -Encoding utf8
$summary
