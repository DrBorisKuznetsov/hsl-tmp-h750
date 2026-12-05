<#
  Не даёт ПК уснуть, пока работает указанный процесс (например, прогон soak.py).
  Глобальные настройки питания не меняются: запрос SYSTEM через SetThreadExecutionState
  действует, пока жив этот процесс, и снимается при выходе.

  powershell -ExecutionPolicy Bypass -File tools\keep_awake.ps1 -WatchPid <PID> [-Log файл]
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
