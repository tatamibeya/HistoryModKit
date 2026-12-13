# Maintainer helper: run the kit editor headless with a Python script, isolated (own subst drive). Uses the engine's
# shared Zen/DDC on purpose: overriding the Zen data path or UE-LocalDataCachePath restarted/wiped the game's Zen. Uses -ExecCmds="py ..." (not -ExecutePythonScript, which closes the editor
# right after the script returns, before tick callbacks run). The script must quit the editor itself (HISTORYKIT_QUIT=1). Usage: RunKitEditor.ps1 -Script K:/HistoryModKit/Scripts/x.py -Log name [-Env @{A="1"}]
param(
  [Parameter(Mandatory=$true)][string]$Script,
  [string]$Log = "kit_run",
  [hashtable]$Env = @{},
  [int]$TimeoutMin = 60,
  [string]$EngineDir = "",
  [switch]$Visible
)
$ErrorActionPreference = "Stop"
$Kit = Split-Path -Parent $PSScriptRoot
if (-not $EngineDir) {
  foreach ($k in "HKLM:\SOFTWARE\EpicGames\Unreal Engine\5.7") { if (Test-Path $k) { $EngineDir = (Get-ItemProperty $k).InstalledDirectory } }
  if (-not $EngineDir) { $EngineDir = "D:\EpicGames\UE_5.7" }
}
$ue = Join-Path $EngineDir "Engine\Binaries\Win64\UnrealEditor.exe"
$logDir = Join-Path $Kit "Saved\KitLogs"; New-Item -ItemType Directory -Force $logDir | Out-Null
$logFile = Join-Path $logDir "$Log.log"
$env:HISTORYKIT_QUIT = "1"
foreach ($k in $Env.Keys) { Set-Item "env:$k" $Env[$k] }
$t0 = Get-Date
$ueArgs = @("`"$Kit\History_Game.uproject`"", "-ExecCmds=`"py $Script`"")
if (-not $Visible) { $ueArgs += "-RenderOffscreen" }  # -Visible: a real editor window (viewport text such as marker labels is drawn)
$ueArgs += "-unattended", "-nosplash", "-NoLiveCoding", "-nosound", "-abslog=`"$logFile`""
$p = Start-Process $ue -PassThru -ArgumentList $ueArgs
if (-not $p.WaitForExit($TimeoutMin * 60000)) { Stop-Process -Id $p.Id -Force; "TIMEOUT $Log" } else { "$Log exit=$($p.ExitCode) sec=$([int]((Get-Date)-$t0).TotalSeconds) log=$logFile" }

