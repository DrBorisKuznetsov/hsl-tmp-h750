<#
.SYNOPSIS
  Release gate for HSL-TMP H750 firmware: build, host unit tests, flash, board tests.

.DESCRIPTION
  G1  build release + debug from a fresh configure; any compiler warning fails the gate
  G2  host unit tests (preset host, ctest)
  G3  flash release hex over USB DFU (tools\flash_dfu.ps1)
  G4  board regression tests   (pytest -m regression)
  G5  board stage tests        (pytest -m "stage0 or stage1"; IWDG check flashes the debug
      build, runs DBG:HANG and flashes the release build back)
  Tests skipped as deferred (e.g. USART1, deferred by the owner) are listed as DEFERRED and
  do not fail the gate.
  Report: test\reports\<version>\ (build logs, sizes, ctest, pytest junit, summary.md).
  Exit code 0 only if every gate that ran passed.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\run_gate.ps1
  powershell -ExecutionPolicy Bypass -File tools\run_gate.ps1 -SkipFlash -Port COM16
#>
[CmdletBinding()]
param(
  [string]$Port = "",
  [switch]$SkipFlash,
  [switch]$SkipBoard,
  [string]$BoardMarkers = "stage0 or stage1 or stage2 or stage3 or stage4 or stage5"
)

$ErrorActionPreference = "Continue"
$FwRoot = Split-Path -Parent $PSScriptRoot
Set-Location $FwRoot

if (-not $env:ARM_TOOLCHAIN_DIR) {
  $env:ARM_TOOLCHAIN_DIR = [Environment]::GetEnvironmentVariable("ARM_TOOLCHAIN_DIR", "User")
}

# --- version and report directory -------------------------------------------
$mainH = Get-Content (Join-Path $FwRoot "Core\Inc\main.h") -Raw
if ($mainH -notmatch '#define\s+FW_VERSION\s+"([^"]+)"') { Write-Host "FW_VERSION not found in main.h"; exit 2 }
$Version = $Matches[1]
$Report = Join-Path $FwRoot "test\reports\$Version"
New-Item -ItemType Directory -Force $Report | Out-Null
Get-ChildItem $Report -File | Remove-Item -Force

$results = [ordered]@{}
$details = [ordered]@{}
$started = Get-Date

function Invoke-Logged([string]$cmdline, [string]$log) {
  # cmd merges stderr into stdout as plain text (PowerShell 5.1 would wrap it in errors)
  $out = cmd /c "$cmdline 2>&1"
  $rc = $LASTEXITCODE
  ($out | Out-String) | Add-Content -Encoding utf8 $log
  return @($rc, ($out | Out-String))
}

function Set-Gate([string]$name, [bool]$ok, [string]$detail) {
  $script:results[$name] = $(if ($ok) { "PASS" } else { "FAIL" })
  $script:details[$name] = $detail
  $color = $(if ($ok) { "Green" } else { "Red" })
  Write-Host ("{0}: {1}  {2}" -f $name, $script:results[$name], $detail) -ForegroundColor $color
}

function Get-JunitCounts([string]$xml) {
  if (-not (Test-Path $xml)) { return $null }
  [xml]$x = Get-Content $xml -Raw
  $suites = @($x.SelectNodes("//testsuite"))
  $t = 0; $f = 0; $e = 0; $s = 0
  foreach ($su in $suites) {
    $t += [int]$su.tests; $f += [int]$su.failures; $e += [int]$su.errors
    if ($su.skipped) { $s += [int]$su.skipped } elseif ($su.disabled) { $s += [int]$su.disabled }
  }
  return @{ tests = $t; failures = $f; errors = $e; skipped = $s }
}

# --- G1 build -----------------------------------------------------------------
$fwGit = ""
$g1ok = $true
$g1msg = @()
foreach ($preset in "release", "debug") {
  $log = Join-Path $Report "build_$preset.log"
  $r = Invoke-Logged "cmake --preset $preset" $log
  if ($r[1] -match "HSL-TMP: git (\S+)") { $fwGit = $Matches[1] }
  if ($r[0] -ne 0) { $g1ok = $false; $g1msg += "$preset configure rc=$($r[0])"; continue }
  $r = Invoke-Logged "cmake --build --preset $preset --clean-first" $log
  if ($r[0] -ne 0) { $g1ok = $false; $g1msg += "$preset build rc=$($r[0])"; continue }
  $warn = @(($r[1] -split "`r?`n") | Where-Object { $_ -match "(?i)warning[: ]" -and $_ -notmatch "no-warn" })
  if ($warn.Count -gt 0) {
    $g1ok = $false
    $g1msg += "$preset warnings=$($warn.Count)"
    $warn | Add-Content -Encoding utf8 (Join-Path $Report "warnings.txt")
  } else {
    $g1msg += "$preset 0 warnings"
  }
}
$sizes = Join-Path $Report "sizes.txt"
$sizeExe = Join-Path $env:ARM_TOOLCHAIN_DIR "arm-none-eabi-size.exe"
$sizeRows = @()
foreach ($preset in "release", "debug") {
  $elf = Join-Path $FwRoot "build\$preset\hsl_tmp_h750.elf"
  if (Test-Path $elf) {
    $s = (& $sizeExe $elf | Select-Object -Last 1) -split "\s+" | Where-Object { $_ }
    # text data bss dec hex
    $flash = [int]$s[0] + [int]$s[1]
    $ram = [int]$s[1] + [int]$s[2]
    $sizeRows += "| $preset | $($s[0]) | $($s[1]) | $($s[2]) | $flash | $ram |"
    "$preset : text=$($s[0]) data=$($s[1]) bss=$($s[2]) flash=$flash ram=$ram" | Add-Content -Encoding utf8 $sizes
  }
}
Set-Gate "G1 build" $g1ok (($g1msg -join "; ") + "; git $fwGit")

# --- G2 host unit tests ---------------------------------------------------------
$log = Join-Path $Report "ctest.log"
$junitHost = Join-Path $Report "ctest_junit.xml"
$ok = $true
$r = Invoke-Logged "cmake --preset host" $log; if ($r[0] -ne 0) { $ok = $false }
if ($ok) { $r = Invoke-Logged "cmake --build --preset host" $log; if ($r[0] -ne 0) { $ok = $false } }
if ($ok) {
  $r = Invoke-Logged "ctest --preset host --output-junit `"$junitHost`"" $log
  if ($r[0] -ne 0) { $ok = $false }
}
$hostChecks = ""
$ut = 0; $uc = 0; $uf = 0
# ctest prints each test's output twice (progress and failure summary): take the lines with the "N: " prefix
foreach ($m in [regex]::Matches((Get-Content $log -Raw), "(?m)^\d+: (\d+) tests, (\d+) checks, (\d+) failures")) {
  $ut += [int]$m.Groups[1].Value; $uc += [int]$m.Groups[2].Value; $uf += [int]$m.Groups[3].Value
}
if ($ut -gt 0) { $hostChecks = "$ut unit tests, $uc checks, $uf failures" }
$c = Get-JunitCounts $junitHost
$ctestTxt = $(if ($c) { "ctest $($c.tests - $c.failures)/$($c.tests) passed" } else { "ctest did not run" })
Set-Gate "G2 host tests" $ok "$ctestTxt; $hostChecks"

# --- G3 flash ---------------------------------------------------------------------
$flashOk = $true
if ($SkipFlash) {
  $results["G3 flash"] = "SKIP"; $details["G3 flash"] = "skipped (-SkipFlash)"
} elseif (-not $g1ok) {
  $flashOk = $false
  $results["G3 flash"] = "SKIP"; $details["G3 flash"] = "not flashed: G1 failed"
} else {
  $log = Join-Path $Report "flash.log"
  $hex = Join-Path $FwRoot "build\release\hsl_tmp_h750.hex"
  $portArg = $(if ($Port) { "-Port $Port" } else { "" })
  $r = Invoke-Logged "powershell -NoProfile -ExecutionPolicy Bypass -File `"$PSScriptRoot\flash_dfu.ps1`" -Hex `"$hex`" $portArg" $log
  $idn = ""
  if ($r[1] -match "IDN: (.+)") { $idn = $Matches[1].Trim() }
  $flashOk = ($r[0] -eq 0)
  Set-Gate "G3 flash" $flashOk $(if ($flashOk) { "IDN: $idn" } else { "flash_dfu rc=$($r[0]), see flash.log" })
}

# --- G4/G5 board tests -------------------------------------------------------------
$deferred = @()
$measured = @()
function Invoke-Board([string]$gate, [string]$marker) {
  $tag = ($marker -replace '[^A-Za-z0-9]+', '_')
  $log = Join-Path $Report "pytest_$tag.log"
  $junit = Join-Path $Report "pytest_$tag.xml"
  $extra = ""
  if ($Port) { $extra += " --port $Port" }
  if ($fwGit -and -not $SkipFlash) { $extra += " --expect-git $fwGit" }
  $dbgHex = Join-Path $FwRoot "build\debug\hsl_tmp_h750.hex"
  $relHex = Join-Path $FwRoot "build\release\hsl_tmp_h750.hex"
  if (-not $SkipFlash -and (Test-Path $dbgHex)) { $extra += " --debug-hex `"$dbgHex`" --release-hex `"$relHex`"" }
  $r = Invoke-Logged "python -m pytest tests/board -m `"$marker`" --junitxml=`"$junit`" -o junit_suite_name=$tag$extra" $log
  $c = Get-JunitCounts $junit
  $nDef = 0
  if (Test-Path $junit) {
    [xml]$x = Get-Content $junit -Raw
    foreach ($tc in @($x.SelectNodes("//testcase[skipped]"))) {
      $msg = $tc.skipped.message
      if ($msg -match "(?i)deferred") {
        $nDef++
        $script:deferred += "$($tc.name): $msg"
      }
    }
    # Measured values recorded by the tests via record_property
    foreach ($pr in @($x.SelectNodes("//testcase/properties/property"))) {
      $script:measured += "$($pr.name) = $($pr.value)"
    }
  }
  $txt = $(if ($c) {
      $passed = $c.tests - $c.failures - $c.errors - $c.skipped
      "$passed/$($c.tests) passed, $($c.failures) failed, $($c.errors) errors, $nDef deferred, $($c.skipped - $nDef) skipped"
    } else { "pytest did not run (rc=$($r[0]))" })
  Set-Gate $gate ($r[0] -eq 0) $txt
}
if ($SkipBoard) {
  $results["G4 board regression"] = "SKIP"; $details["G4 board regression"] = "skipped (-SkipBoard)"
  $results["G5 board $BoardMarkers"] = "SKIP"; $details["G5 board $BoardMarkers"] = "skipped (-SkipBoard)"
} elseif (-not $flashOk) {
  $results["G4 board regression"] = "SKIP"; $details["G4 board regression"] = "not run: flash failed"
  $results["G5 board $BoardMarkers"] = "SKIP"; $details["G5 board $BoardMarkers"] = "not run: flash failed"
} else {
  Invoke-Board "G4 board regression" "regression"
  Invoke-Board "G5 board $BoardMarkers" $BoardMarkers
}

# --- summary --------------------------------------------------------------------------
$failed = @($results.Keys | Where-Object { $results[$_] -eq "FAIL" })
$overall = $(if ($failed.Count -eq 0) { "PASS" } else { "FAIL" })
$head = (git -C $FwRoot rev-parse --short HEAD 2>$null)
$md = @()
$md += "# Gate report: HSL-TMP H750 firmware $Version"
$md += ""
$md += "- Result: **$overall**"
$md += "- Date: $($started.ToString('yyyy-MM-dd HH:mm:ss')) (duration $([int]((Get-Date) - $started).TotalSeconds) s)"
$md += "- Firmware: $Version+$fwGit (commit $head)"
$md += "- Host: $env:COMPUTERNAME"
$md += ""
$md += "| Gate | Result | Details |"
$md += "|---|---|---|"
foreach ($k in $results.Keys) { $md += "| $k | $($results[$k]) | $($details[$k]) |" }
$md += ""
if ($measured.Count -gt 0) {
  $md += "## Measured on board"
  $md += ""
  foreach ($m in $measured) { $md += "- $m" }
  $md += ""
}
if ($deferred.Count -gt 0) {
  $md += "## DEFERRED (not failures)"
  $md += ""
  foreach ($d in $deferred) { $md += "- $d" }
  $md += ""
}
$md += "## Sizes (bytes)"
$md += ""
$md += "| Build | text | data | bss | flash (text+data) | RAM (data+bss) |"
$md += "|---|---|---|---|---|---|"
$md += $sizeRows
$md += ""
$md += "Logs and junit files are in this directory (only summary.md is kept in git)."
$md | Set-Content -Encoding utf8 (Join-Path $Report "summary.md")

Write-Host ""
Write-Host "GATE $overall -> $Report\summary.md" -ForegroundColor $(if ($overall -eq "PASS") { "Green" } else { "Red" })
if ($overall -ne "PASS") { exit 1 }
exit 0
