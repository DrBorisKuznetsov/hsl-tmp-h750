<#
.SYNOPSIS
  Flash HSL-TMP H750 over USB DFU (ST system bootloader) without buttons.

.DESCRIPTION
  1. Finds the device COM port (USB CDC 0483:5740) unless -Port is given, reads *IDN?.
  2. Sends DFU, waits for the ST bootloader (USB 0483:DF11, <= 15 s).
  3. Reads back the current flash (128 KB) to build\prev\board_<time>.bin and keeps the
     previously flashed hex (build\prev\last_flashed.hex -> build\prev\prev_<time>.hex).
  4. Writes the hex with verification (-v) and starts it (-g 0x08000000).
  5. Waits for the COM port to come back (<= 10 s) and prints *IDN?.
  Any failure -> non-zero exit code.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\flash_dfu.ps1
  powershell -ExecutionPolicy Bypass -File tools\flash_dfu.ps1 -Hex build\debug\hsl_tmp_h750.hex -Port COM16
#>
[CmdletBinding()]
param(
  [string]$Hex = "build\release\hsl_tmp_h750.hex",
  [string]$Port = "",
  [int]$DfuTimeoutS = 15,
  [int]$PortTimeoutS = 10,
  [switch]$NoReadback
)

$ErrorActionPreference = "Continue"   # native tools write to stderr; errors are checked explicitly
$FwRoot = Split-Path -Parent $PSScriptRoot
$Hsl = Join-Path $PSScriptRoot "hsl.py"

function Fail([string]$msg, [int]$code = 1) {
  Write-Host "FLASH FAIL: $msg" -ForegroundColor Red
  exit $code
}

function Get-EnvAny([string]$name) {
  $v = [Environment]::GetEnvironmentVariable($name, "Process")
  if (-not $v) { $v = [Environment]::GetEnvironmentVariable($name, "User") }
  if (-not $v) { $v = [Environment]::GetEnvironmentVariable($name, "Machine") }
  return $v
}

function Get-CdcPorts {
  # COM ports of present USB devices 0483:5740 (HSL-TMP USB CDC)
  $devs = Get-CimInstance Win32_PnPEntity -Filter "PNPDeviceID LIKE 'USB\\VID_0483&PID_5740%'" -ErrorAction SilentlyContinue
  $ports = @()
  foreach ($d in $devs) {
    if ($d.Name -match '\((COM\d+)\)') { $ports += $Matches[1] }
  }
  return ,$ports
}

function Test-DfuPresent {
  $d = Get-CimInstance Win32_PnPEntity -Filter "PNPDeviceID LIKE 'USB\\VID_0483&PID_DF11%'" -ErrorAction SilentlyContinue
  return [bool]$d
}

function Invoke-Hsl([string]$port, [string[]]$cmds) {
  $out = & python $Hsl --port $port @cmds 2>&1
  return @($LASTEXITCODE, ($out | Out-String).Trim())
}

# --- inputs -----------------------------------------------------------------
if (-not [System.IO.Path]::IsPathRooted($Hex)) { $Hex = Join-Path $FwRoot $Hex }
if (-not (Test-Path $Hex)) { Fail "hex not found: $Hex" }
$Hex = (Resolve-Path $Hex).Path

$cubeBin = Get-EnvAny "HSL_CUBEPROG_BIN"
if (-not $cubeBin) { $cubeBin = "C:\Program Files\STMicroelectronics\STM32Cube\STM32CubeProgrammer\bin" }
$Cli = Join-Path $cubeBin "STM32_Programmer_CLI.exe"
if (-not (Test-Path $Cli)) { Fail "STM32_Programmer_CLI.exe not found in $cubeBin (set HSL_CUBEPROG_BIN)" }

$prevDir = Join-Path $FwRoot "build\prev"
New-Item -ItemType Directory -Force $prevDir | Out-Null
$stamp = Get-Date -Format "yyyyMMdd_HHmmss"

Write-Host "hex : $Hex"
Write-Host "cli : $Cli"

# --- 1. device port, *IDN? before -------------------------------------------
if (-not $Port) {
  $ports = Get-CdcPorts
  if ($ports.Count -eq 0) {
    if (Test-DfuPresent) {
      Write-Host "no CDC port, but the device is already in DFU mode - flashing"
    } else {
      Fail "device not found: no COM port 0483:5740 and no DFU 0483:DF11"
    }
  } elseif ($ports.Count -gt 1) {
    Fail ("several ports 0483:5740: " + ($ports -join ", ") + "; use -Port")
  } else {
    $Port = $ports[0]
  }
}

if ($Port) {
  Write-Host "port: $Port"
  $r = Invoke-Hsl $Port @("*IDN?")
  Write-Host "before: $($r[1])"
  $r[1] | Set-Content -Encoding ascii (Join-Path $prevDir "idn_before_$stamp.txt")

  # --- 2. DFU ----------------------------------------------------------------
  $r = Invoke-Hsl $Port @("DFU")
  # The device drops USB right after the reply, so hsl.py may fail reading; what counts
  # is the bootloader appearing below.
  if ($r[1] -match "OK DFU") { Write-Host "DFU: command accepted" }
  else { Write-Host "DFU: no 'OK DFU' reply (port closed by device?), waiting for bootloader" }
}

$t0 = Get-Date
while (-not (Test-DfuPresent)) {
  if (((Get-Date) - $t0).TotalSeconds -gt $DfuTimeoutS) { Fail "ST bootloader (0483:DF11) did not appear in $DfuTimeoutS s" }
  Start-Sleep -Milliseconds 250
}
Write-Host ("DFU device present after {0:N1} s" -f ((Get-Date) - $t0).TotalSeconds)
Start-Sleep -Milliseconds 500

# --- 3. backups ----------------------------------------------------------------
$last = Join-Path $prevDir "last_flashed.hex"
if (Test-Path $last) { Copy-Item $last (Join-Path $prevDir "prev_$stamp.hex") -Force }
if (-not $NoReadback) {
  $rb = Join-Path $prevDir "board_$stamp.bin"
  $log = & $Cli -c port=USB1 -u 0x08000000 0x20000 $rb 2>&1 | Out-String
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path $rb)) {
    Write-Host $log
    Fail "readback of current flash failed (exit $LASTEXITCODE)"
  }
  Write-Host "readback: $rb"
}

# --- 4. flash ------------------------------------------------------------------
$flashLog = Join-Path $prevDir "flash_$stamp.log"
$log = & $Cli -c port=USB1 -d $Hex -v -g 0x08000000 2>&1 | Out-String
$cliRc = $LASTEXITCODE
$log | Set-Content -Encoding utf8 $flashLog
if ($cliRc -ne 0 -or $log -notmatch "Download verified successfully") {
  Write-Host $log
  Fail "programming/verification failed (exit $cliRc), log: $flashLog"
}
Write-Host "flash: verified OK"
Copy-Item $Hex $last -Force

# --- 5. port return, *IDN? after ------------------------------------------------
$t0 = Get-Date
$newPort = ""
while (-not $newPort) {
  $ports = Get-CdcPorts
  if ($Port -and ($ports -contains $Port)) { $newPort = $Port }
  elseif ($ports.Count -eq 1) { $newPort = $ports[0] }
  if (-not $newPort) {
    if (((Get-Date) - $t0).TotalSeconds -gt $PortTimeoutS) { Fail "COM port 0483:5740 did not return in $PortTimeoutS s" }
    Start-Sleep -Milliseconds 250
  }
}
Write-Host ("port back after {0:N1} s: {1}" -f ((Get-Date) - $t0).TotalSeconds, $newPort)
Start-Sleep -Milliseconds 700

$idn = ""
for ($i = 0; $i -lt 3 -and -not $idn; $i++) {
  $r = Invoke-Hsl $newPort @("*IDN?")
  foreach ($line in ($r[1] -split "`r?`n")) { if ($line -like "HighSNR Lab,*") { $idn = $line } }
  if (-not $idn) { Start-Sleep -Milliseconds 700 }
}
if (-not $idn) { Fail "no *IDN? reply after flashing" }
Write-Host "IDN: $idn"
exit 0
