# The End of History 3D MOD kit: package one MOD.
#   Started by the kit editor menu History MOD Kit > Package MOD... (saves, closes the editor, then this runs).
#   Without the editor: Tools\PackageMod.bat (asks which MOD) or Tools\PackageMod.bat <ModName>.
# Steps: stage 1 asset check -> stage 2 level check + export (origin coordinates)
#        -> package-time offset: back up the level files, move each level (battlefield -> SlotCenter, continent -> beyond
#           ContinentMaxX), rebake the navmesh there, save -> DLC cook (IoStore) against the game's release -> restore the levels
#        -> ModOutput\<Mod>\ (pak/utoc/ucas, .uplugin, ModFiles, moved World.json / DT_SpotList.json) -> ModManifest.json -> stage 3.
# Authors build at the origin and never see the move: their levels and ModFiles keep the origin coordinates.
# -TestStopAfterOffset / -TestFailCook: kit self-test only (leave the moved levels as after a crash / fail instead of cooking).
# -TestSkipAssetCheck: kit self-test only (addendum 28: package a MOD that step 1 would stop, to see step 6 stop it too).
param(
  [Parameter(Mandatory = $true)][string]$ModName,
  [string]$EngineDir = "",
  [switch]$SkipLevelCheck,
  [switch]$TestStopAfterOffset,
  [switch]$TestFailCook,
  [switch]$TestSkipAssetCheck,
  # -ReuseCook: only ModFiles JSON changed. Skip the cook and use the pak of the last cook (UAT refuses -iterate for a DLC).
  # Steps 1-3 run as usual; the final check compares the reused pak's levels with the new JSON.
  [switch]$ReuseCook,
  # -NoNavCache: always move and rebake every level (12/10: by default a level unchanged since the last package reuses
  # that package's moved and rebaked copy; see Scripts\kit_package_levels.py).
  [switch]$NoNavCache,
  # -NoInstall: do not copy the finished MOD to the game's MOD folder (the editor's "Install to game MOD folder" is off).
  [switch]$NoInstall,
  # -WaitForEditor <pid>: started by the editor menu History MOD Kit > Package MOD...: wait until that editor has closed.
  [int]$WaitForEditor = 0
)
$ErrorActionPreference = "Stop"
$script:StepLabel = "Before starting"; $script:StepLog = ""; $script:StepHint = "Fix what the message above says, open the kit and choose History MOD Kit > Package MOD... again."
# Stop with a reason and a "What to do" that fits that stop (the step's own hint is used for anything unexpected).
function Fail([string]$reason, [string]$hint) { if ($hint) { $script:StepHint = $hint }; throw $reason }
$Kit = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$Project = Join-Path $Kit "History_Game.uproject"

if (-not $EngineDir) {
  $assoc = (Get-Content $Project -Raw | ConvertFrom-Json).EngineAssociation
  $key = "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$assoc"
  if (Test-Path $key) { $EngineDir = (Get-ItemProperty $key).InstalledDirectory }
  if (-not $EngineDir) {
    # Common install folders (the Epic launcher lets the user choose the drive).
    foreach ($c in @("C:\Program Files\Epic Games\UE_$assoc", "D:\EpicGames\UE_$assoc", "D:\Epic Games\UE_$assoc", "C:\EpicGames\UE_$assoc")) {
      if (Test-Path (Join-Path $c "Engine\Binaries\Win64\UnrealEditor-Cmd.exe")) { $EngineDir = $c; break }
    }
  }
}
$EditorCmd = Join-Path $EngineDir "Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Editor = Join-Path $EngineDir "Engine\Binaries\Win64\UnrealEditor.exe"
$UAT = Join-Path $EngineDir "Engine\Build\BatchFiles\RunUAT.bat"
foreach ($f in @($EditorCmd, $UAT)) { if (-not (Test-Path $f)) { Fail "Unreal Engine 5.7 not found: $f" "Install Unreal Engine 5.7 from the Epic Games Launcher (Library > Engine Versions) and make sure it starts once. If it is installed in a folder the kit does not find, run in PowerShell: Tools\PackageMod.ps1 -ModName <ModName> -EngineDir `"<folder that contains Engine\Binaries>`"." } }
$Release = "Latest"
$ReleaseRegistry = Join-Path $Kit "Releases\$Release\Windows\AssetRegistry.bin"
if (-not (Test-Path $ReleaseRegistry)) { Fail "Game release list missing: $ReleaseRegistry" "The kit folder Releases\Latest is incomplete. Download the kit that matches your game version again and copy your Plugins\<ModName> folder into it (do not delete or move the Releases folder)." }
$Logs = Join-Path $Kit "Saved\PackageLogs"; New-Item -ItemType Directory -Force $Logs | Out-Null
if (-not (Test-Path (Join-Path $Kit "Plugins\$ModName\$ModName.uplugin"))) {
  Fail "MOD `"$ModName`" was not found ($Kit\Plugins\$ModName\$ModName.uplugin)." "Use the exact name you gave in New MOD... (upper and lower case count). Your MODs are the folders in $Kit\Plugins that contain a .uplugin file of the same name. Double-click Tools\PackageMod.bat to choose from the list."
}
if ($WaitForEditor -gt 0) {
  Write-Host "Waiting for the kit editor to close (packaging changes the saved level files)..."
  $p = Get-Process -Id $WaitForEditor -ErrorAction SilentlyContinue
  if ($p -and -not $p.WaitForExit(300000)) { Fail "The kit editor did not close within 5 minutes." "The editor may be showing a dialog (for example a save prompt) behind other windows. Answer it or close the editor, close this window, then open the kit and choose History MOD Kit > Package MOD... again." }
}
$openKit = Get-CimInstance Win32_Process -Filter "Name='UnrealEditor.exe'" -ErrorAction SilentlyContinue | Where-Object { $_.CommandLine -and $_.CommandLine -like "*$Project*" }
if ($openKit) {
  Fail "The kit editor is open (PID $(@($openKit)[0].ProcessId)). Packaging cannot change the level files while it is open." "Choose History MOD Kit > Package MOD... in the editor: it saves and closes the editor for you. If no editor window is visible, end UnrealEditor.exe in Task Manager and run this again."
}
Write-Host "Packaging the MOD `"$ModName`". There are 6 steps; this takes a few minutes to tens of minutes."
Write-Host "  1 Check assets / 2 Check and export levels / 3 Move levels and bake the navmesh / 4 Cook / 5 Make the MOD folder / 6 Final check"

# Where the run is (shown when it stops): the step, its log and what the author does next.
# 12/10: each step's time is shown when the next one starts, and all of them at the end.
$script:StepTimes = @(); $script:StepStart = $null; $script:RunStart = Get-Date
function EndStepTime {
  if ($script:StepStart) {
    $sec = [int]((Get-Date) - $script:StepStart).TotalSeconds
    $script:StepTimes += "{0}: {1}s" -f ($script:StepLabel -split " ", 2)[0], $sec
    Write-Host ("({0} took {1}s)" -f $script:StepLabel, $sec) -ForegroundColor DarkGray
  }
}
function Step($name, $log = "", $hint = "") {
  EndStepTime
  $script:StepStart = Get-Date
  $script:StepLabel = $name; $script:StepLog = $log
  if ($hint) { $script:StepHint = $hint }
  Write-Host ""; Write-Host "=== $name ===" -ForegroundColor Cyan
}
# Any error below ends here (a try/finally on the way still runs first, e.g. the levels are put back).
trap {
  Write-Host ""
  Write-Host "==================================================================" -ForegroundColor Red
  Write-Host "Packaging stopped. The MOD was not made." -ForegroundColor Red
  Write-Host "Stopped at: $script:StepLabel" -ForegroundColor Red
  Write-Host "Reason: $($_.Exception.Message)"
  if ($script:StepLog) { Write-Host "Log: $script:StepLog" }
  Write-Host "What to do: $script:StepHint" -ForegroundColor Yellow
  if ($script:StepLabel -match "^[34]/6") { Write-Host "Your levels have been put back as they were." }
  Write-Host "==================================================================" -ForegroundColor Red
  exit 1
}
function ShowKitLines($log) {
  # Skip the engine's end-of-run repeat of warnings ("LogInit: Display: LogTemp: Warning: KITCHECK ..."): each line once.
  $lines = Select-String -Path $log -Pattern "KITCHECK" | Where-Object { $_.Line -notmatch "LogInit: Display: " } | ForEach-Object { ($_.Line -split "KITCHECK ", 2)[1] }
  foreach ($l in $lines) {
    if ($l -like "ERROR*") { Write-Host $l -ForegroundColor Red }
    elseif ($l -like "WARN*") { Write-Host $l -ForegroundColor Yellow }
    else { Write-Host $l }
  }
}

# --- Level backup for the package-time offset -----------------------------------------------------------------------
$Content = Join-Path $Kit "Plugins\$ModName\Content"
$BackupRoot = Join-Path $Kit "Saved\KitOffsetBackup\$ModName"
$Stage = Join-Path $Kit "Saved\KitOffsetStage\$ModName"

function Backup-Levels {
  # Every .umap of the MOD and its _BuiltData. files.txt is written last: it marks a complete backup.
  if (Test-Path $BackupRoot) { Remove-Item -Recurse -Force $BackupRoot }
  New-Item -ItemType Directory -Force (Join-Path $BackupRoot "files") | Out-Null
  $saved = @(); $absent = @()
  foreach ($m in Get-ChildItem $Content -Recurse -File -Filter *.umap) {
    $rel = $m.FullName.Substring($Content.Length + 1)
    $built = $rel -replace '\.umap$', '_BuiltData.uasset'
    foreach ($r in @($rel, $built)) {
      $src = Join-Path $Content $r
      if (Test-Path $src) {
        $dst = Join-Path $BackupRoot "files\$r"
        New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
        Copy-Item -Force $src $dst
        $saved += $r
      } else { $absent += $r }
    }
  }
  $absent | Out-File -Encoding utf8 (Join-Path $BackupRoot "absent.txt")
  $saved | Out-File -Encoding utf8 (Join-Path $BackupRoot "files.txt")
  return $saved.Count
}

function Restore-Levels([string]$why) {
  $list = Join-Path $BackupRoot "files.txt"
  if (-not (Test-Path $list)) {
    if (Test-Path $BackupRoot) { Remove-Item -Recurse -Force $BackupRoot } # incomplete backup: the levels were not touched yet
    return $false
  }
  foreach ($r in Get-Content $list -Encoding UTF8) {
    if (-not $r) { continue }
    Copy-Item -Force (Join-Path $BackupRoot "files\$r") (Join-Path $Content $r)
  }
  $absentList = Join-Path $BackupRoot "absent.txt"
  if (Test-Path $absentList) {
    foreach ($r in Get-Content $absentList -Encoding UTF8) {
      if ($r -and (Test-Path (Join-Path $Content $r))) { Remove-Item -Force (Join-Path $Content $r) }
    }
  }
  Remove-Item -Recurse -Force $BackupRoot
  Write-Host "Put the backed-up levels back ($why)." -ForegroundColor Green
  return $true
}

# A backup left by an earlier run (the editor or the PC stopped during the offset / cook): put the author's levels back first.
if (Test-Path $BackupRoot) {
  Write-Host "Levels backed up by an earlier package run are still there. Putting them back first." -ForegroundColor Yellow
  Restore-Levels "earlier run" | Out-Null
}

$log1 = Join-Path $Logs "$ModName-assets.log"
Step "1/6 Check assets" $log1 "Fix the assets in the ERROR lines above and save them, then choose History MOD Kit > Package MOD... again. History MOD Kit > Check MOD Assets in the editor runs the same check (click a line to go to the asset). If no ERROR line is shown, the check itself stopped: read the last lines of the log (Log: above) for Error: or Fatal error."
& $EditorCmd $Project -run=HistoryModKit "-Mod=$ModName" -CheckAssets -unattended -nopause -abslog="$log1" | Out-Null
$code1 = $LASTEXITCODE
ShowKitLines $log1
if ($code1 -ne 0 -and $TestSkipAssetCheck) { Write-Host "TEST: going on although the asset check found errors (-TestSkipAssetCheck)" -ForegroundColor Yellow }
elseif ($code1 -ne 0) { throw "The asset check found errors or did not finish (exit code $code1)." }

# 12/10: steps 2 and 3 run in ONE editor session (Scripts\kit_package_levels.py): one editor start, "Update Navigation
# Automatically" off (a level loaded for the check keeps its baked navmesh), and the nav cache (a level unchanged since the
# last package reuses that package's moved and rebaked copy, checked again at the moved place).
$log2 = Join-Path $Logs "$ModName-levels.log"
$hint2 = "Open that level in the kit editor, choose History MOD Kit > Check This Level to see the same errors, fix them and save, then choose History MOD Kit > Package MOD... again. If no ERROR line is shown, the editor stopped while loading a level: read the last lines of the log (Log: above) for Error: or Fatal error; a level that does not open in the editor must be fixed first."
$hint3 = "Read the ERROR lines above (in the log they start with KITCHECK ERROR). Usually a level has no baked navmesh: open it, choose History MOD Kit > Bake Navmesh, save, then choose History MOD Kit > Package MOD... again. If no ERROR line is shown, read the last lines of the log for Error: or Fatal error. Also check that the drive has free space (several GB)."
if ($SkipLevelCheck) { Step "2/6 Check and export levels (skipped: -SkipLevelCheck)" } else { Step "2/6 Check and export levels" $log2 $hint2 }
$result = Join-Path $Logs "$ModName-levels.result"
$resultO = Join-Path $Logs "$ModName-offset.result"
Remove-Item $result, $resultO -ErrorAction SilentlyContinue
$restore = $false
try {
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
New-Item -ItemType Directory -Force $Stage | Out-Null
$count = Backup-Levels
if ($count -gt 0) { $restore = $true; Write-Host "Backed up $count level files: $BackupRoot" }
$env:MODKIT_MOD = $ModName; $env:MODKIT_STAGE = $Stage; $env:MODKIT_RESULT_CHECK = $result; $env:MODKIT_RESULT = $resultO
$env:MODKIT_SKIP_CHECK = $(if ($SkipLevelCheck) { "1" } else { "0" })
$env:MODKIT_NAVCACHE = Join-Path $Kit "Saved\KitNavCache\$ModName"
$env:MODKIT_NOCACHE = $(if ($NoNavCache) { "1" } else { "0" })
# -ExecCmds "py ..." (not -ExecutePythonScript, which closes the editor before the script's tick callback runs).
$scriptL = (Join-Path $Kit 'Scripts\kit_package_levels.py') -replace '\\', '/'
Start-Process -Wait -FilePath $Editor -ArgumentList "`"$Project`"", "-ExecCmds=`"py $scriptL`"", "-RenderOffscreen", "-unattended", "-nosplash", "-NoLiveCoding", "-nosound", "-abslog=`"$log2`""
$step3At = Select-String -Path $log2 -Pattern "KITPKG ==== step 3" -ErrorAction SilentlyContinue | Select-Object -First 1
$allLines = @(Select-String -Path $log2 -Pattern "KITCHECK" -ErrorAction SilentlyContinue | Where-Object { $_.Line -notmatch "LogInit: Display: " })
function ShowLines($sel) { foreach ($m in $sel) { $l = ($m.Line -split "KITCHECK ", 2)[1]; if ($l -like "ERROR*") { Write-Host $l -ForegroundColor Red } elseif ($l -like "WARN*") { Write-Host $l -ForegroundColor Yellow } else { Write-Host $l } } }
if (-not $SkipLevelCheck) {
  ShowLines @($allLines | Where-Object { -not $step3At -or $_.LineNumber -lt $step3At.LineNumber })
  Select-String -Path $log2 -Pattern "KITPKG step 2" | ForEach-Object { Write-Host ($_.Line -split "KITPKG ", 2)[1] -ForegroundColor DarkGray }
  if (-not (Test-Path $result) -or ((Get-Content $result) -ne "0")) { throw "The level check found errors or did not finish." }
}
Step "3/6 Move levels and bake the navmesh" $log2 $hint3
if ($count -gt 0) {
  ShowLines @($allLines | Where-Object { $SkipLevelCheck -or ($step3At -and $_.LineNumber -gt $step3At.LineNumber) })
  Select-String -Path $log2 -Pattern "KITPKG nav cache" | ForEach-Object { Write-Host ($_.Line -split "KITPKG ", 2)[1] }
  if (-not (Test-Path $resultO) -or ((Get-Content $resultO) -ne "0")) { throw "Moving the levels or baking the navmesh failed." }
} else {
  Write-Host "The MOD has no levels: nothing to move."
}
if ($TestStopAfterOffset) {
  # Self-test: leave the moved levels and the backup as if the run had stopped here.
  $restore = $false
  Write-Host "TEST: stopped with the levels moved (backup: $BackupRoot)"
  exit 0
}

$log3 = Join-Path $Logs "$ModName-cook.log"
Step "4/6 Cook" $log3 "Open the log (Log: above) and search for Error: from the end. Common causes: (1) an asset refers to /HistoryModKit/ or to a file outside your MOD (run History MOD Kit > Check MOD Assets and fix the ERROR lines); (2) the kit folder path has non-ASCII characters, is long or is in OneDrive (move the kit to a short path such as D:\HistoryMods\HistoryModKit); (3) the drive is out of space (free several GB); (4) another editor or packaging is running on this PC (close it). Then choose History MOD Kit > Package MOD... again. If it keeps failing, report it with that log."
# PowerShell 5.1 passes -Name=$var to native programs unexpanded: quote every such argument.
# -WaitForUATMutex: wait for another AutomationTool on this PC (another build) instead of failing at once.
# Out-File -Encoding utf8: Tee-Object in PowerShell 5.1 writes UTF-16, which grep / editors show as spaced-out text.
Write-Host "(If another build is running on this PC, the cook waits until it ends.)"
# A ue.projectstore left by an earlier cook (from another path / a Zen project that no longer exists) makes the cook
# connect to it at start-up and crash (StorageServerClient access violation). The DLC cook is a full cook and writes a new one.
$staleStore = Join-Path $Kit "Plugins\$ModName\Saved\Cooked\Windows\ue.projectstore"
if ($ReuseCook) {
  $last = Get-ChildItem -Recurse -File (Join-Path $Kit "Plugins\$ModName\Saved\StagedBuilds\Windows") -ErrorAction SilentlyContinue | Where-Object { $_.Extension -eq ".utoc" }
  if (-not $last) { Fail "-ReuseCook: there is no earlier cook." "Package without -ReuseCook (History MOD Kit > Package MOD... never uses it)." }
  Write-Host "Skipping the cook (-ReuseCook): using the earlier cook ($($last[0].LastWriteTime))"
} else {
if (Test-Path $staleStore) { Remove-Item -Force $staleStore }
# An editor build of the kit plugin leaves target files in Intermediate\Source, so AutomationTool treats the kit as a
# code project and looks for Binaries\Win64\History_GameEditor.target, which the kit does not have (the cook stopped at
# once with FileNotFoundException). Name the engine editor explicitly so the cook does not look for it.
& $UAT BuildCookRun "-project=$Project" -noP4 -platform=Win64 -clientconfig=Shipping -unattended -utf8output -WaitForUATMutex `
  -cook -stage -pak -iostore -skipbuild -nocompile -nocompileeditor -nocompileuat `
  "-DLCName=$ModName" "-BasedOnReleaseVersion=$Release" -DLCIncludeEngineContent=false "-unrealexe=$EditorCmd" 2>&1 | Out-File -FilePath $log3 -Encoding utf8
if ($TestFailCook) { throw "TEST: the cook is treated as failed" }
if ($LASTEXITCODE -ne 0) { throw "The cook failed (exit code $LASTEXITCODE)." }
}
} finally {
  # Success or failure: the author's levels go back to the origin.
  if ($restore) { Restore-Levels "after the cook" | Out-Null }
}

Step "5/6 Make the MOD folder" $log3 "Close any window or program that has a file in $Kit\ModOutput\$ModName open (Explorer preview, the game, an archiver), check that the drive has free space, then choose History MOD Kit > Package MOD... again. If it says no cooked pak was found, the cook finished without output: search the log (Log: above) for Error: and Warning: near the end."
$Out = Join-Path $Kit "ModOutput\$ModName"
if (Test-Path $Out) { Remove-Item -Recurse -Force $Out }
New-Item -ItemType Directory -Force (Join-Path $Out "Paks\Windows") | Out-Null
$staged = Join-Path $Kit "Plugins\$ModName\Saved\StagedBuilds\Windows"
$paks = Get-ChildItem -Recurse -File $staged | Where-Object { $_.Extension -in ".pak", ".utoc", ".ucas" }
if (-not $paks) { throw "No cooked pak found in $staged" }
foreach ($p in $paks) { Copy-Item $p.FullName (Join-Path $Out "Paks\Windows\$ModName$($p.Extension)") }
Copy-Item (Join-Path $Kit "Plugins\$ModName\$ModName.uplugin") $Out
$files = Join-Path $Kit "Plugins\$ModName\ModFiles"
# Not copied: ModKit.json and .kit_spotlooks.json (the kit's own records; addendum 34) and *.bak.
Get-ChildItem $files -Recurse -File | Where-Object { $_.Name -ne "ModKit.json" -and $_.Name -ne ".kit_spotlooks.json" -and $_.Extension -ne ".bak" } | ForEach-Object {
  $rel = $_.FullName.Substring($files.Length + 1)
  $dst = Join-Path $Out $rel
  New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
  Copy-Item $_.FullName $dst
}
# Continent: World.json / DT_SpotList.json with the moved coordinates (written by step 3; ModFiles keeps the origin values).
if (Test-Path $Stage) {
  Get-ChildItem $Stage -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($Stage.Length + 1)
    $dst = Join-Path $Out $rel
    New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
    Copy-Item -Force $_.FullName $dst
    Write-Host "File with the moved coordinates: $rel"
  }
}

$log5 = Join-Path $Logs "$ModName-package.log"
Step "6/6 Final check (ModManifest.json, files in the package)" $log5 "Fix what the ERROR lines above say (usually a ModFiles JSON: a wrong path, a missing file or a JSON syntax error; PK-FILE-OUTSIDE-MOD: an asset uses an engine asset the game does not have, so the package contains a file outside your MOD's folder), save, then choose History MOD Kit > Package MOD... again. If no ERROR line is shown, read the last lines of the log (Log: above) for Error: or Fatal error."
& $EditorCmd $Project -run=HistoryModKit "-Mod=$ModName" -Manifest -CheckPackage -unattended -nopause -abslog="$log5" | Out-Null
$code5 = $LASTEXITCODE
ShowKitLines $log5
if ($code5 -ne 0) { throw "The final check found errors or did not finish (exit code $code5)." }
# The levels as the game gets them: taken out of the cooked pak and read on their own (no kit host map), then compared
# with World.json / DT_SpotList.json (100 cm) and the game slot; navmesh tiles must be at the moved place.
# Addendum 29: a MOD without levels (looks only) has no level to check, and its pak may hold no package at all.
if ($count -gt 0) {
  Write-Host "Taking the cooked levels out of the pak to check them"
  $extract = Join-Path $Kit "Saved\KitCookedCheck\$ModName"
  # 12/9: files deep in a MOD go past Windows' 260-character path limit under the kit folder, and UnrealPak and Python
  # cannot write or read them there. The folder is reached through a temporary drive letter (subst) for the extract and
  # the check, so the paths are short; rd with \\?\ removes an old extract whatever its path lengths.
  if (Test-Path $extract) { cmd /c rd /s /q "\\?\$extract" 2>&1 | Out-Null }
  New-Item -ItemType Directory -Force $extract | Out-Null
  $utoc = Join-Path $Out "Paks\Windows\$ModName.utoc"
  $log6 = Join-Path $Logs "$ModName-cookedcheck.log"
  $used = @((Get-PSDrive -PSProvider FileSystem).Name) + @((cmd /c subst) | ForEach-Object { if ($_ -match '^([A-Z]):') { $Matches[1] } })
  $letter = @('Y','X','W','V','U','T','S','R','Q','P','O','N','M') | Where-Object { $used -notcontains $_ } | Select-Object -First 1
  $short = $extract
  if ($letter) {
    cmd /c subst "${letter}:" "$extract" 2>&1 | Out-Null
    if (Test-Path "${letter}:\\") { $short = "${letter}:\\" } else { $letter = $null }
  }
  try {
    & (Join-Path $EngineDir "Engine\Binaries\Win64\UnrealPak.exe") IoStore "-FindAndExtract=$utoc" "-PackageFilter=*" "-OutPath=$short" 2>&1 | Out-File -FilePath $log6 -Encoding utf8
    # UnrealPak extracts, then always ends with "CookedDirectory must be specified" and exit 1: judge by the extracted files.
    $bad = @(Select-String -Path $log6 -Pattern 'Unable to create file' -SimpleMatch)
    if ($bad.Count -gt 0) { $script:StepLog = $log6; Fail "Could not take $($bad.Count) files out of the pak (their paths are too long for Windows even through a short drive letter)." "Your MOD itself is fine: the package is in $Out and the game can use it. Shorten the deepest folders in your MOD (Check This Level warns about them: PK-PATH-LONG), or move the kit to a folder with a shorter path, then choose History MOD Kit > Package MOD... again." }
    if (-not (Get-ChildItem $short -Recurse -File -Filter *.uheader)) { $script:StepLog = $log6; Fail "Could not take the levels out of the pak." "Check that the drive has free space and that $Kit\Saved\KitCookedCheck is not open in another program, then choose History MOD Kit > Package MOD... again. If it keeps failing, report it with the log (Log: above)." }
    $py = Join-Path $EngineDir "Engine\Binaries\ThirdParty\Python3\Win64\python.exe"
    $oldEnc = [Console]::OutputEncoding
    [Console]::OutputEncoding = [System.Text.Encoding]::UTF8
    try {
      $ck = & $py -I (Join-Path $Kit "Scripts\kit_check_cooked.py") $ModName $short $Out (Join-Path $Kit "Config\DefaultHistoryModKit.ini")
      $code6 = $LASTEXITCODE
    } finally { [Console]::OutputEncoding = $oldEnc }
  } finally {
    if ($letter) { cmd /c subst "${letter}:" /d 2>&1 | Out-Null }
  }
  $ck | Out-File -FilePath $log6 -Append -Encoding utf8
  foreach ($l in $ck) {
    if ($l -like "ERROR*") { Write-Host $l -ForegroundColor Red } else { Write-Host $l }
  }
  if ($code6 -ne 0) { $script:StepLog = $log6; Fail "The cooked levels do not match the files in the MOD folder." "Read the ERROR lines above. Usually a level was changed without re-baking: open it, choose History MOD Kit > Check This Level and Bake Navmesh, save, then choose History MOD Kit > Package MOD... again. If you ran PackageMod with -ReuseCook after changing a level, package without -ReuseCook." }
} else {
  Write-Host "The MOD has no levels: no cooked level to check."
}
# --- 12/10 (owner): install to the game's MOD folder (Documents\TheEndOfHistory\MOD\<Mod>\) ------------------------
# Only after all 6 steps. ModOutput stays as it is. Only the files the kit put there last time are replaced (the list is in
# .historykit_installed.txt there); the author's own files in that folder are kept. Documents comes from Windows' known
# folder (it follows OneDrive). Test hooks: HISTORYKIT_GAME_MOD_ROOT (another folder), HISTORYKIT_TEST_GAME_RUNNING=1,
# HISTORYKIT_TEST_ANSWER=Y|N (the first-time question).
function Install-ToGame {
  $root = $env:HISTORYKIT_GAME_MOD_ROOT
  if (-not $root) { $root = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::MyDocuments)) "TheEndOfHistory\MOD" }
  $dest = Join-Path $root $ModName
  $record = Join-Path $dest ".historykit_installed.txt"
  $script:InstallDest = $dest
  $running = ($env:HISTORYKIT_TEST_GAME_RUNNING -eq "1") -or [bool](Get-Process -Name "History_Game*" -ErrorAction SilentlyContinue)
  if ($running) {
    Write-Host "The game is running, so the MOD was not copied to the game's MOD folder." -ForegroundColor Yellow
    Write-Host "Close the game, then put the folder $Out in $root yourself, or choose Package MOD... again." -ForegroundColor Yellow
    return $false
  }
  if ((Test-Path $dest) -and -not (Test-Path $record) -and (Get-ChildItem $dest -Force | Select-Object -First 1)) {
    Write-Host ""
    Write-Host "The game's MOD folder already has $dest, and the kit did not put it there." -ForegroundColor Yellow
    Write-Host "If you answer Y, the files of this MOD replace the files with the same names there; other files in that folder are kept. From then on the kit replaces only its own files there without asking."
    $ans = $env:HISTORYKIT_TEST_ANSWER
    if (-not $ans) { $ans = Read-Host "Copy the MOD there? [Y/N]" }
    if ($ans -notmatch '^[Yy]') {
      Write-Host "Not copied to the game's MOD folder. Put the folder $Out there yourself when you want to play it." -ForegroundColor Yellow
      return $false
    }
  }
  $new = @(Get-ChildItem $Out -Recurse -File | ForEach-Object { $_.FullName.Substring($Out.Length + 1) })
  $old = @(); if (Test-Path $record) { $old = @(Get-Content $record -Encoding UTF8 | Where-Object { $_ -and -not $_.StartsWith("#") }) }
  try {
    # A file the game (or another program) has open: stop before anything is changed.
    foreach ($rel in @($old + $new | Select-Object -Unique)) {
      $f = Join-Path $dest $rel
      if (Test-Path -LiteralPath $f) { [System.IO.File]::Open($f, 'Open', 'ReadWrite', 'None').Close() }
    }
    New-Item -ItemType Directory -Force $dest | Out-Null
    foreach ($rel in $old) { if ($new -notcontains $rel) { $f = Join-Path $dest $rel; if (Test-Path -LiteralPath $f) { Remove-Item -LiteralPath $f -Force } } }
    foreach ($rel in $new) {
      $d = Join-Path $dest $rel
      New-Item -ItemType Directory -Force (Split-Path $d) | Out-Null
      Copy-Item -LiteralPath (Join-Path $Out $rel) -Destination $d -Force
    }
    $lines = @("# Files the History MOD Kit put here (Package MOD replaces only these). Your own files in this folder are kept.") + $new
    [System.IO.File]::WriteAllLines($record, [string[]]$lines, (New-Object System.Text.UTF8Encoding($false)))
    return $true
  } catch {
    Write-Host "Could not copy the MOD to the game's MOD folder ($($_.Exception.Message))." -ForegroundColor Yellow
    Write-Host "Close the game, then put the folder $Out in $root yourself, or choose Package MOD... again." -ForegroundColor Yellow
    return $false
  }
}

EndStepTime; $script:StepStart = $null
Write-Host ("Time per step: {0}; total {1}s" -f ($script:StepTimes -join ", "), [int]((Get-Date) - $script:RunStart).TotalSeconds) -ForegroundColor DarkGray
Write-Host ""
Write-Host "All 6 steps are finished." -ForegroundColor Green
Write-Host "Your MOD: $Out" -ForegroundColor Green
$installed = $false
if ($NoInstall) {
  Write-Host "Not copied to the game's MOD folder (Install to game MOD folder is off)."
} else {
  $installed = Install-ToGame
}
if ($installed) {
  Write-Host "Installed to the game's MOD folder: $script:InstallDest" -ForegroundColor Green
  Write-Host "Start the game to play it. To share it, upload the folder above (Your MOD) to the Steam Workshop."
} else {
  Write-Host "Put this folder in the game's MOD folder, or upload it to the Steam Workshop."
}
Write-Host "To keep working, open the kit (History_Game.uproject) again."
