<#
.SYNOPSIS
  Cut a private Cryo Studio release from a CLEAN CLONE, gate it, and package a portable exe.

.DESCRIPTION
  The local release lane — the gate of record now that cloud CI is a non-blocking canary
  (PLAN-v2 amendment 2026-07-11). One invocation:

    1. Clones the repo's COMMITTED state into a temp dir (this is what replaces CI's
       missing-file check: nothing uncommitted can leak into a release) and fills the CoolProp
       submodule from the local checkout OFFLINE (verified against the gitlink pin — no
       network).
    2. Configures + builds the dev-w64devkit-full preset in the clone.
    3. Runs the FULL gate battery there: ctest with NO label exclusions (gpu suites run on
       this box's RX-class device), run-gpu-gates.ps1, and cryoparity --check-determinism on
       BOTH backends.
    4. Packages releases/cryostudio-<version>-<sha7>/: cryostudio.exe + shaders/compiled
       (consumed via the exe-relative SPIR-V lookup, vk/context.cpp resolveSpvDir) +
       third-party MANIFEST + THIRD-PARTY-NOTICES.txt (aggregated verbatim license texts,
       generate-third-party-notices.mjs — fail-closed) + the project LICENSE and NOTICE
       + docs/ (docs/user/*.md, flat; Help opens them from there) + the gate ledgers +
       RELEASE.json, then zips it.
    5. DELETES the temp clone, then smokes the PACKAGED exe on a GPU plate solve — the baked
       SPIR-V default (an absolute path into the now-deleted clone) is gone, so exit 0 proves
       the exe-relative lookup carried the release. Exit 125 (GPU degraded) FAILS the lane on
       this box.
    6. Optionally (-Publish) uploads the zip as a private GitHub release via gh.

  Runs from any directory; sets up the w64devkit toolchain PATH itself.

.PARAMETER Version
  Semver-ish label for the package name and RELEASE.json. Default 0.1.0.

.PARAMETER Ref
  Committish to release. Default HEAD of the current checkout.

.PARAMETER Publish
  After a green lane, `gh release create v<Version>-<sha7>` with the zip. Off by default
  (network is flaky on this box; the zip under releases/ IS the release either way).

.PARAMETER KeepTemp
  Keep the temp clone for debugging (skips step 5's baked-default deletion proof — the smoke
  still runs, but exit 0 then no longer isolates the exe-relative path).
#>
[CmdletBinding()]
param(
  [string]$Version = '0.1.0',
  [string]$Ref = 'HEAD',
  [switch]$Publish,
  [switch]$KeepTemp,
  # D-E9beta-libm strict tier: arm the 1-ULP byte gate for the two floodedPool transient goldens
  # instead of their cross-machine tolerance fallback. Pass this ONLY on a box that byte-matches all
  # five plate-e9-* cases — as of 2026-07-25 this box does NOT (plate-e9-dynpool-pulse drifts ~1e-12,
  # OS-CRT transcendentals), so the default is off and the release lane uses the tolerance tier.
  [switch]$ByteReference
)

$ErrorActionPreference = 'Stop'

function Fail([string]$msg) {
  Write-Host "release: FAIL - $msg" -ForegroundColor Red
  exit 1
}
function Step([string]$msg) { Write-Host "release: $msg" -ForegroundColor Cyan }

# ---- roots + toolchain ----------------------------------------------------------------------
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = (Resolve-Path (Join-Path $scriptDir '..\..')).Path
$toolRoot = if ($env:CRYO_TOOLCHAIN_ROOT) { $env:CRYO_TOOLCHAIN_ROOT } else { 'D:\cryo-toolchain' }
if (-not (Test-Path (Join-Path $toolRoot 'w64devkit\bin\g++.exe'))) { Fail "toolchain not found at $toolRoot" }
$env:PATH = (Join-Path $toolRoot 'w64devkit\bin') + ';' + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = $toolRoot

# ---- resolve the release sha ------------------------------------------------------------------
$sha = (git -C $repoRoot rev-parse $Ref).Trim()
if ($LASTEXITCODE -ne 0 -or -not $sha) { Fail "cannot resolve ref '$Ref'" }
$sha7 = $sha.Substring(0, 7)
$dirty = git -C $repoRoot status --porcelain
if ($dirty) {
  Write-Host "release: NOTE - working tree has uncommitted changes; the release is cut from COMMITTED $sha7 only" -ForegroundColor Yellow
}
Step "cutting $Version from $sha7 ($Ref)"

# ---- 1. clean clone (offline) ----------------------------------------------------------------
$tmp = Join-Path $env:TEMP "cryo-release-$sha7"
if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
$src = Join-Path $tmp 'src'
Step "clean clone -> $src"
git clone --quiet $repoRoot $src
if ($LASTEXITCODE -ne 0) { Fail 'git clone failed' }
git -C $src checkout --quiet $sha
if ($LASTEXITCODE -ne 0) { Fail "checkout $sha7 failed in the clone" }

# CoolProp submodule, offline: verify the local checkout's submodule sits at the sha the
# release commit pins (the gitlink), then copy its working tree (minus .git plumbing) in.
$subRel = 'native/third_party/CoolProp'
$gitlink = (git -C $src ls-tree $sha -- $subRel) -split '\s+'
if ($gitlink.Count -lt 3) { Fail "cannot read the $subRel gitlink from $sha7" }
$pinned = $gitlink[2]
$localSub = Join-Path $repoRoot ($subRel -replace '/', '\')
$actual = (git -C $localSub rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0) { Fail "local CoolProp submodule not initialized ($localSub)" }
if ($actual -ne $pinned) { Fail "local CoolProp submodule at $($actual.Substring(0,7)) but $sha7 pins $($pinned.Substring(0,7)) - run git submodule update" }
Step "filling CoolProp submodule from the local checkout (pin $($pinned.Substring(0,7)), offline)"
robocopy $localSub (Join-Path $src ($subRel -replace '/', '\')) /E /NFL /NDL /NJH /NJS /XF .git /XD .git | Out-Null
if ($LASTEXITCODE -ge 8) { Fail "robocopy of the CoolProp tree failed ($LASTEXITCODE)" }

# ---- 2. configure + build ---------------------------------------------------------------------
$srcNative = Join-Path $src 'native'
$buildDir = Join-Path $srcNative 'build\dev-w64devkit-full'
Step 'configure (dev-w64devkit-full)'
Push-Location $srcNative
# E17 1C.1 (D-E17-7): this lane is the ONLY setter of CRYO_APP_VERSION (the compiled app version
# build_info stamps into exports and About); every other configure keeps the 'dev' default.
if ($ByteReference) {
  Write-Host '  (byte-reference tier ARMED: cryostudio::transient_golden byte-gates all five plate-e9-* cases)'
  cmake --preset dev-w64devkit-full -DCRYO_GOLDEN_BYTE_REFERENCE=ON "-DCRYO_APP_VERSION=$Version" | Out-Null
} else {
  cmake --preset dev-w64devkit-full "-DCRYO_APP_VERSION=$Version" | Out-Null
}
if ($LASTEXITCODE -ne 0) { Pop-Location; Fail 'configure failed' }
Step 'build (all targets)'
cmake --build $buildDir
if ($LASTEXITCODE -ne 0) { Pop-Location; Fail 'build failed' }
Pop-Location

# ---- 3. gates ----------------------------------------------------------------------------------
Step 'ctest (FULL battery, gpu labels included)'
ctest --test-dir $buildDir --output-on-failure
if ($LASTEXITCODE -ne 0) { Fail 'ctest failed' }

$pkgRoot = Join-Path $repoRoot 'releases'
$pkgName = "cryostudio-$Version-$sha7"
$pkg = Join-Path $pkgRoot $pkgName
if (Test-Path $pkg) { Remove-Item -Recurse -Force $pkg }
$reports = Join-Path $pkg 'reports'
New-Item -ItemType Directory -Force $reports | Out-Null

Step 'gpu gates (run-gpu-gates.ps1)'
& (Join-Path $src 'scripts\native\run-gpu-gates.ps1') -BuildDir $buildDir -OutDir $reports
if ($LASTEXITCODE -ne 0) { Fail 'run-gpu-gates failed' }

$parity = Join-Path $buildDir 'apps\cryoparity\cryoparity.exe'
$env:CRYO_VALIDATION_DIR = Join-Path $src 'validation'
Step 'cryoparity (cpu, --check-determinism)'
& $parity --backend cpu --check-determinism --out (Join-Path $reports "parity-$sha7-cpu.json")
if ($LASTEXITCODE -ne 0) { Fail 'cryoparity cpu failed' }
Step 'cryoparity (gpu, --check-determinism)'
& $parity --backend gpu --check-determinism --out (Join-Path $reports "parity-$sha7-gpu.json")
if ($LASTEXITCODE -ne 0) { Fail 'cryoparity gpu failed' }
Remove-Item Env:\CRYO_VALIDATION_DIR

# ---- 4. package --------------------------------------------------------------------------------
Step "packaging $pkgName"
Copy-Item (Join-Path $buildDir 'apps\cryostudio\cryostudio.exe') $pkg
Copy-Item -LiteralPath (Join-Path $src 'native\examples\water-cooled-tec.cryostud.json') -Destination $pkg
New-Item -ItemType Directory -Force (Join-Path $pkg 'shaders\compiled') | Out-Null
Copy-Item (Join-Path $src 'native\shaders\compiled\*.spv') (Join-Path $pkg 'shaders\compiled')
Copy-Item (Join-Path $src 'native\third_party\MANIFEST.json') (Join-Path $pkg 'THIRD-PARTY-MANIFEST.json')
# Include the project license and aggregated VERBATIM third-party license texts (SPDX ids alone don't satisfy
# MIT/BSD/Apache binary-distribution obligations; MPL entries get the 3.2(b) source pointer).
# The generator FAILS CLOSED on any missing/empty license file — a notices file with holes
# must never ship (docs/legal/license-posture.md).
Copy-Item (Join-Path $src 'LICENSE') (Join-Path $pkg 'LICENSE.txt')
Copy-Item (Join-Path $src 'NOTICE') (Join-Path $pkg 'NOTICE.txt')
Step 'aggregating third-party license texts -> THIRD-PARTY-NOTICES.txt'
node (Join-Path $src 'scripts\generate-third-party-notices.mjs') --dir $src --out (Join-Path $pkg 'THIRD-PARTY-NOTICES.txt')
if ($LASTEXITCODE -ne 0) { Fail 'generate-third-party-notices failed (missing license text in the clone?)' }
# User guides: Help > Getting started guide / Exporting from SolidWorks open <exeDir>\docs\<name>.md
# (resolveHelpTarget, native/apps/cryostudio/ui/help_links.cpp); flat, no subfolders. Fail closed if absent.
Step 'copying docs\user -> docs'
$userDocs = @(Get-ChildItem -Path (Join-Path $src 'docs\user') -Filter '*.md' -File -ErrorAction SilentlyContinue)
foreach ($need in 'getting-started.md', 'solidworks-export.md') {
  if (-not ($userDocs | Where-Object { $_.Name -eq $need })) { Fail "docs\user\$need is missing in the clone" }
}
$docsDir = Join-Path $pkg 'docs'
New-Item -ItemType Directory -Force $docsDir | Out-Null
$userDocs | Copy-Item -Destination $docsDir
$release = [ordered]@{
  name      = $pkgName
  version   = $Version
  sha       = $sha
  ref       = $Ref
  date      = (Get-Date).ToString('yyyy-MM-ddTHH:mm:ssK')
  toolchain = 'w64devkit GCC (dev-w64devkit-full preset, CoolProp ON, GPU ON)'
  gates     = 'full ctest (gpu labels included) + run-gpu-gates + cryoparity cpu/gpu --check-determinism; ledgers in reports/'
  notes     = 'Portable: cryostudio.exe resolves shaders/compiled next to itself (vk/context.cpp resolveSpvDir). The window needs a Vulkan driver (without one it prints fatal: and exits). Solves run on the CPU by default; the Plate Lab toggle GPU (Vulkan f64) is off by default and needs a shaderFloat64 device.'
}
$release | ConvertTo-Json | Out-File -FilePath (Join-Path $pkg 'RELEASE.json') -Encoding utf8
$zip = Join-Path $pkgRoot "$pkgName.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $pkg '*') -DestinationPath $zip

# ---- 5. delete the clone, then smoke the PACKAGED exe -----------------------------------------
if (-not $KeepTemp) {
  Step 'deleting the temp clone (the baked SPIR-V default dies with it)'
  Remove-Item -Recurse -Force $tmp
} else {
  Write-Host "release: NOTE - -KeepTemp: baked-default deletion proof skipped ($tmp kept)" -ForegroundColor Yellow
}
Step 'portability smoke: packaged exe, GPU plate solve, async==sync byte gate'
$design = Join-Path $repoRoot 'validation\designs\plate-e1-sample-r134a.design.json'
$smoke = & (Join-Path $pkg 'cryostudio.exe') --open $design --plate-use-sample --run-plate --plate-async --plate-backend gpu | Out-String
if ($LASTEXITCODE -eq 125) { Fail 'packaged exe DEGRADED to CPU - exe-relative SPIR-V lookup or the GPU is broken' }
if ($LASTEXITCODE -ne 0) { Fail "packaged-exe smoke failed ($LASTEXITCODE)" }
if ($smoke -notmatch 'matches sync=1') { Fail 'packaged-exe smoke: async result not byte-identical to sync' }

Step 'portability smoke: packaged Plate Lab graphics pipeline from an unrelated working directory'
$shaderOverride = [Environment]::GetEnvironmentVariable('CRYO_SPV_DIR')
Push-Location ([System.IO.Path]::GetTempPath())
try {
  [Environment]::SetEnvironmentVariable('CRYO_SPV_DIR', $null)
  & (Join-Path $pkg 'cryostudio.exe') --surface-smoke
  if ($LASTEXITCODE -ne 0) { Fail "packaged Plate Lab GPU surface smoke failed ($LASTEXITCODE)" }
} finally {
  [Environment]::SetEnvironmentVariable('CRYO_SPV_DIR', $shaderOverride)
  Pop-Location
}

# ---- 6. optional publish -----------------------------------------------------------------------
if ($Publish) {
  Step "publishing v$Version-$sha7 via gh (private repo release)"
  gh release create "v$Version-$sha7" $zip --title "Cryo Studio $Version ($sha7)" --notes "Local release lane: full ctest incl. gpu, run-gpu-gates, cryoparity cpu/gpu determinism. Ledgers inside the zip under reports/."
  if ($LASTEXITCODE -ne 0) { Fail 'gh release create failed (artifacts remain under releases/)' }
}

Write-Host ''
Write-Host "release: OK - $zip" -ForegroundColor Green
Write-Host "release: ledgers in $reports"
