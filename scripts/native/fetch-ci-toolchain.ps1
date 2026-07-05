<#
.SYNOPSIS
  Fetch the pinned w64devkit GCC toolchain (and, optionally, glslang) for the native-gcc CI job.

.DESCRIPTION
  D-N2: the native-gcc CI job builds with the SAME w64devkit GCC used locally, for exact-parity.
  This script downloads w64devkit 2.8.0 (the pinned version) from GitHub releases with retry, and
  verifies its SHA256 before extracting. On success the layout matches the local toolchain root:

      <Root>/w64devkit/bin/{gcc.exe,g++.exe,ninja.exe,cmake.exe,...}
      <Root>/glslang/bin/glslang.exe        (only if -WithGlslang and a binary is available)

  Point the ci-gcc preset at it by exporting CRYO_TOOLCHAIN_ROOT=<Root>.

  Designed to be wrapped by actions/cache (key on the pinned version) so the download happens
  once per cache lifetime. Idempotent: if <Root>/w64devkit/bin/gcc.exe already exists, it skips.

  NOTE ON glslang: Khronos publishes prebuilt Windows glslang binaries ONLY on the rolling
  `main-tot` release (glslang-master-windows-Release.zip), which cannot be pinned by a stable
  SHA256. The CI build does NOT need glslang -- both CI presets set CRYO_GLSLANG=OFF and consume
  the committed .spv, so the spirv_current byte-compare is SKIPPED in CI. -WithGlslang is a
  best-effort convenience for enabling that drift check; it is never build- or merge-blocking, and
  a fetch failure is non-fatal.

.PARAMETER Root
  Destination toolchain root. Default: $env:RUNNER_TEMP\cryo-toolchain (or ./.cryo-toolchain).

.PARAMETER WithGlslang
  Also fetch the rolling glslang Windows Release build (best-effort, unpinned).
#>
[CmdletBinding()]
param(
  [string]$Root = $(if ($env:RUNNER_TEMP) { Join-Path $env:RUNNER_TEMP 'cryo-toolchain' } else { Join-Path (Get-Location) '.cryo-toolchain' }),
  [switch]$WithGlslang
)

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12 -bor [Net.SecurityProtocolType]::Tls13

# ---- pins (bump deliberately; update the SHA when you do) --------------------------------------
$W64DEVKIT_VERSION = '2.8.0'
$W64DEVKIT_URL     = "https://github.com/skeeto/w64devkit/releases/download/v$W64DEVKIT_VERSION/w64devkit-x64-$W64DEVKIT_VERSION.7z.exe"
$W64DEVKIT_SHA256  = '6252bf34fe2231a55ac7f03d482b36d2c7c58697990551bba508102cfb3f342e'

# glslang: rolling main-tot Windows Release (UNPINNED - best-effort drift check only)
$GLSLANG_URL       = 'https://github.com/KhronosGroup/glslang/releases/download/main-tot/glslang-master-windows-Release.zip'

function Invoke-Download {
  param([string]$Url, [string]$Out, [int]$MaxAttempts = 6)
  for ($i = 1; $i -le $MaxAttempts; $i++) {
    try {
      Write-Host "[fetch] attempt $i/$MaxAttempts : $Url"
      $wc = New-Object System.Net.WebClient
      $wc.Headers.Add('User-Agent', 'Mozilla/5.0')
      $wc.DownloadFile($Url, $Out)
      $sz = (Get-Item $Out).Length
      if ($sz -lt 1024) { throw "downloaded file too small ($sz bytes)" }
      Write-Host ("[fetch] OK  {0}  ({1:N2} MB)" -f $Out, ($sz / 1MB))
      return
    } catch {
      Write-Host "[fetch] attempt $i FAILED: $($_.Exception.Message)"
      if (Test-Path $Out) { Remove-Item $Out -Force -ErrorAction SilentlyContinue }
      Start-Sleep -Seconds ([math]::Min(2 * $i, 12))
    }
  }
  throw "ALL ATTEMPTS FAILED for $Url"
}

function Assert-Sha256 {
  param([string]$Path, [string]$Expected)
  $actual = (Get-FileHash -Algorithm SHA256 -Path $Path).Hash.ToLower()
  if ($actual -ne $Expected.ToLower()) {
    throw "SHA256 mismatch for $Path`n  expected $Expected`n  actual   $actual"
  }
  Write-Host "[fetch] SHA256 OK: $Path"
}

New-Item -ItemType Directory -Force -Path $Root | Out-Null
$w64Bin = Join-Path $Root 'w64devkit\bin'

# ---- w64devkit ---------------------------------------------------------------------------------
if (Test-Path (Join-Path $w64Bin 'gcc.exe')) {
  Write-Host "[fetch] w64devkit already present at $w64Bin (cache hit) - skipping"
} else {
  $sfx = Join-Path $Root 'w64devkit.7z.exe'
  Invoke-Download -Url $W64DEVKIT_URL -Out $sfx
  Assert-Sha256 -Path $sfx -Expected $W64DEVKIT_SHA256

  # The asset is a self-extracting 7-Zip SFX. Run it to extract into $Root (produces w64devkit/).
  Write-Host "[fetch] extracting w64devkit -> $Root"
  # 7-Zip SFX flags: -y (assume yes), -o<dir> (output dir, no space). Runs silently.
  & $sfx -y "-o$Root" | Out-Null
  if (-not (Test-Path (Join-Path $w64Bin 'gcc.exe'))) {
    throw "w64devkit extraction did not produce $w64Bin\gcc.exe"
  }
  Remove-Item $sfx -Force -ErrorAction SilentlyContinue
  Write-Host "[fetch] w64devkit $W64DEVKIT_VERSION ready at $w64Bin"
}

# ---- glslang (optional, best-effort, unpinned) -------------------------------------------------
if ($WithGlslang) {
  $glslangBin = Join-Path $Root 'glslang\bin'
  if (Test-Path (Join-Path $glslangBin 'glslang.exe')) {
    Write-Host "[fetch] glslang already present - skipping"
  } else {
    try {
      $zip = Join-Path $Root 'glslang.zip'
      Invoke-Download -Url $GLSLANG_URL -Out $zip
      $tmp = Join-Path $Root 'glslang-extract'
      if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
      Expand-Archive -Path $zip -DestinationPath $tmp -Force
      # The archive contains bin/glslang.exe under some top folder; normalise to <Root>/glslang.
      $found = Get-ChildItem -Path $tmp -Recurse -Filter 'glslang.exe' | Select-Object -First 1
      if ($found) {
        $glslangRoot = Split-Path (Split-Path $found.FullName -Parent) -Parent
        New-Item -ItemType Directory -Force -Path (Join-Path $Root 'glslang') | Out-Null
        Copy-Item -Recurse -Force (Join-Path $glslangRoot '*') (Join-Path $Root 'glslang')
        Write-Host "[fetch] glslang ready at $glslangBin (unpinned drift-check build)"
      } else {
        Write-Host "[fetch] WARNING: glslang.exe not found in archive - drift check disabled"
      }
      Remove-Item $zip -Force -ErrorAction SilentlyContinue
    } catch {
      Write-Host "[fetch] WARNING: glslang fetch failed ($($_.Exception.Message)) - non-fatal, spirv_current stays SKIPPED"
    }
  }
}

Write-Host ""
Write-Host "CRYO_TOOLCHAIN_ROOT=$Root"
Write-Host "Add to PATH: $w64Bin"
