<#
  Keeps the PC from sleeping while the given process runs (e.g. a soak.py run).
  Global power settings are not changed: the SYSTEM request via SetThreadExecutionState
  lasts while this process lives and is released on exit.

  powershell -ExecutionPolicy Bypass -File tools\keep_awake.ps1 -WatchPid <PID> [-Log file]
#>
param(
  [Parameter(Mandatory = $true)][int]$WatchPid,
  [string]$Log = ""
)

Add-Type -Namespace HSL -Name Power -MemberDefinition @'
[DllImport("kernel32.dll")]
public static extern uint SetThreadExecutionState(uint esFlags);
'@

$ES_CONTINUOUS = [uint32]2147483648      # 0x80000000
$ES_SYSTEM_REQUIRED = [uint32]1

function Write-Note([string]$msg) {
  $line = "{0} keep_awake: {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss"), $msg
  if ($Log) { Add-Content -Path $Log -Value $line -Encoding UTF8 } else { Write-Output $line }
}

$prev = [HSL.Power]::SetThreadExecutionState($ES_CONTINUOUS -bor $ES_SYSTEM_REQUIRED)
if ($prev -eq 0) {
  Write-Note "SetThreadExecutionState failed"
  exit 1
}
Write-Note "SYSTEM_REQUIRED on, watching PID $WatchPid"
try {
  while (Get-Process -Id $WatchPid -ErrorAction SilentlyContinue) {
    Start-Sleep -Seconds 30
    [void][HSL.Power]::SetThreadExecutionState($ES_CONTINUOUS -bor $ES_SYSTEM_REQUIRED)
  }
} finally {
  [void][HSL.Power]::SetThreadExecutionState($ES_CONTINUOUS)
  Write-Note "PID $WatchPid exited, SYSTEM_REQUIRED released"
}
