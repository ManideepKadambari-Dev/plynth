param(
    [string]$SourceProject = '',
    [string]$Editor = '',
    [string]$Engine = '',
    [string]$Tools = '',
    [int]$Affinity = 0,
    [int]$Count = 500,
    [int]$Seed = 243,
    [int]$WarmupSeconds = 30,
    [int]$MeasureSeconds = 10,
    [ValidateSet('pcg', 'python')][string]$Placement = 'pcg',
    [ValidatePattern('^\d+x\d+$')][string]$Resolution = '1920x1080',
    [ValidateRange(0, 2)][int]$LowerScalability = 2,
    [int]$FirstStartMinutes = 60,
    [int]$CookMinutes = 120,
    [int]$GameMinutes = 20,
    [int]$TimeoutMinutes = 150,
    [string]$RunFolder = '',
    [string]$Python = 'python',
    [switch]$DryRun
)

# Measures the 500 building city in a packaged game, without the editor's own cost. The kept perf project of the
# perf-far run (-SourceProject) is copied into the run folder and never changed in place. An editor session on the copy
# runs engines/unreal/tests/perf/city_500.py package(): the same level, copies, grid, seed and placement as the editor
# run, every copy always loaded (as with run-perf.ps1 -NoStreaming), and a level sequence that flies the editor run's
# fixed camera and fly path once to warm up and once to measure. The level becomes the game's default map, and RunUAT
# BuildCookRun cooks and stages a Development Win64 build with the installed engine (no code build). The game then runs
# twice offscreen at -Resolution, first at Epic settings (scalability 3) and then at -LowerScalability (2 High by
# default), each at below normal priority on the run's cores. Its CSV profile starts at launch and stops on the
# sequence's end shot, which also ends the game; the shot names are events in the profile, so the measured shots read
# apart from the warm up. The game process's memory is sampled while it runs. engines/unreal/tests/perf/
# packaged_report.py writes perf-packaged.md and perf-packaged.json in the run folder. The whole run stops after
# TimeoutMinutes. The editor is -Editor, else the Unreal Engine 5 that -Engine names (a version such as 5.9 or an
# install folder), else the newest one installed; it must be the engine the kept project was last sent with. With -DryRun
# the level script runs against the stand-in editor of the Python tests and two made up profiles stand for the game,
# and nothing else is started. Works in Windows PowerShell 5.1.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$perfScripts = Join-Path $repo 'engines\unreal\tests\perf'
$utf8 = New-Object System.Text.UTF8Encoding($false)
$script:steps = New-Object System.Collections.ArrayList
$script:deadline = (Get-Date).AddMinutes($TimeoutMinutes)
. (Join-Path $PSScriptRoot 'perf-editor.ps1')
. (Join-Path $PSScriptRoot 'find-engine.ps1')
$projectName = 'PlynthLinkTest'
$level = '/Game/PlynthPerf/L_City500'
# The profile starts at launch and is stopped by the sequence's end shot; this many frames is only its upper bound.
$captureFrames = 1000000
# Folders of the kept project the copy leaves out: the editor's own caches, which the cook makes again.
$skipped = @('Saved', 'Intermediate', 'DerivedDataCache')

# Gives the ids of a process and of every process below it.
function Get-TreeIds([int]$id) {
    $ids = @($id)
    $all = @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId -ErrorAction SilentlyContinue)
    for ($i = 0; $i -lt $ids.Count; $i++) {
        foreach ($child in @($all | Where-Object { $_.ParentProcessId -eq $ids[$i] })) { $ids += [int]$child.ProcessId }
    }
    return $ids
}

# Copies the kept perf project into the run folder without its caches, and gives the copy's path.
function Copy-KeptProject {
    $target = New-Folder (Join-Path $script:run 'project')
    foreach ($item in @(Get-ChildItem -Force $SourceProject)) {
        if ($skipped -contains $item.Name) { continue }
        Copy-Item -Recurse -Force $item.FullName $target
    }
    return $target
}

# Sets the map the game opens first in a project's DefaultEngine.ini.
function Set-GameDefaultMap([string]$project, [string]$map) {
    $ini = Join-Path $project 'Config\DefaultEngine.ini'
    $text = [System.IO.File]::ReadAllText($ini)
    $entry = "GameDefaultMap=$map"
    $section = '[/Script/EngineSettings.GameMapsSettings]'
    if ($text -match '(?m)^GameDefaultMap=.*$') {
        $text = [regex]::Replace($text, '(?m)^GameDefaultMap=[^\r\n]*', $entry)
    } elseif ($text.Contains($section)) {
        $text = $text.Replace($section, "$section`r`n$entry")
    } else {
        $text += "`r`n$section`r`n$entry`r`n"
    }
    [System.IO.File]::WriteAllText($ini, $text, $utf8)
}

# Cooks and stages a Development Win64 build of the project copy with the installed engine's RunUAT, at below normal
# priority on the run's cores, into the build folder. Gives an empty text when it worked, else why not.
function Invoke-Cook([string]$project, [string]$archive) {
    $engine = Split-Path (Split-Path (Split-Path $Editor))
    $uat = Join-Path $engine 'Build\BatchFiles\RunUAT.bat'
    if (-not (Test-Path $uat)) { return "RunUAT.bat was not found in $engine" }
    $arguments = @('BuildCookRun', ('-project=' + (Join-Path $project "$projectName.uproject")), '-noP4', '-platform=Win64',
        '-clientconfig=Development', '-cook', '-stage', '-pak', '-archive', ('-archivedirectory=' + $archive),
        "-map=$level", '-nocompileeditor', '-skipbuildeditor', '-unattended', '-utf8output')
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $uat
    $info.Arguments = (@($arguments | ForEach-Object { ConvertTo-Argument $_ })) -join ' '
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $script:run
    [System.IO.File]::WriteAllText((Join-Path $script:logs 'cook-command.txt'), "$uat $($info.Arguments)", $utf8)
    $proc = [System.Diagnostics.Process]::Start($info)
    $out = $proc.StandardOutput.ReadToEndAsync()
    $err = $proc.StandardError.ReadToEndAsync()
    $until = (Get-Date).AddMinutes((Get-MinutesLeft $CookMinutes))
    while (-not $proc.HasExited -and (Get-Date) -lt $until) { Set-TreeLimit $proc.Id; Start-Sleep -Seconds 5 }
    $timedOut = -not $proc.HasExited
    if ($timedOut) { Stop-Tree $proc.Id }
    $proc.WaitForExit()
    [System.IO.File]::WriteAllText((Join-Path $script:logs 'cook.log'), $out.Result + $err.Result, $utf8)
    if ($timedOut) { return "no end after $CookMinutes minutes, see logs\cook.log" }
    if ($proc.ExitCode -ne 0) { return "exit code $($proc.ExitCode), see logs\cook.log" }
    return ''
}

# Gives the CSV profiles below a folder.
function Get-Profiles([string]$folder) {
    return @(Get-ChildItem -Recurse -File $folder -Include '*.csv', '*.csv.gz' -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
}

# Runs the staged game once at one scalability level, offscreen at -Resolution, at below normal priority on the run's
# cores, and samples the largest private bytes and working set of its processes. The CSV profile runs from launch until
# the sequence's end shot, which ends the game. Gives what the pass found: its profile copied into the files folder,
# exit code, seconds and memory.
function Invoke-GamePass([string]$name, [int]$scalability, [string]$game, [string]$stopShot) {
    $staged = Split-Path $game
    $before = Get-Profiles $staged
    $size = $Resolution -split 'x'
    $log = Join-Path $script:logs "game-$name.log"
    $commands = "scalability $scalability,r.VSync 0,t.MaxFPS 300,r.SetRes ${Resolution}w"
    # Unreal reads a value with spaces only when its quotes follow the equals sign, so these two are written by hand.
    $arguments = @('-RenderOffscreen', "-ResX=$($size[0])", "-ResY=$($size[1])", '-ForceRes', '-windowed', '-nosound',
        '-unattended', '-nosplash', '-nopause', "-csvCaptureFrames=$captureFrames", "-csvStopOnEvent=$stopShot",
        '-ExitAfterCsvProfiling', '-csvGpuStats', '-ini:Engine:[/Script/Engine.Engine]:bSmoothFrameRate=False',
        ('-ExecCmds="' + $commands + '"'), ('-abslog="' + $log + '"'))
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $game
    $info.Arguments = $arguments -join ' '
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $staged
    [System.IO.File]::WriteAllText((Join-Path $script:logs "game-$name-command.txt"), "$game $($info.Arguments)", $utf8)
    $started = Get-Date
    $proc = [System.Diagnostics.Process]::Start($info)
    $memory = [ordered]@{ private_mb = 0.0; working_set_mb = 0.0; samples = 0 }
    $until = (Get-Date).AddMinutes((Get-MinutesLeft $GameMinutes))
    while (-not $proc.HasExited -and (Get-Date) -lt $until) {
        Set-TreeLimit $proc.Id
        foreach ($one in Get-TreeIds $proc.Id) {
            try {
                $p = [System.Diagnostics.Process]::GetProcessById($one)
                $memory['private_mb'] = [Math]::Max($memory['private_mb'], [Math]::Round($p.PrivateMemorySize64 / 1MB, 1))
                $memory['working_set_mb'] = [Math]::Max($memory['working_set_mb'], [Math]::Round($p.WorkingSet64 / 1MB, 1))
            } catch { }
        }
        $memory['samples'] = $memory['samples'] + 1
        Start-Sleep -Seconds 2
    }
    $timedOut = -not $proc.HasExited
    if ($timedOut) { Stop-Tree $proc.Id }
    $proc.WaitForExit()
    $seconds = [Math]::Round(((Get-Date) - $started).TotalSeconds, 1)
    $fresh = @(Get-Profiles $staged | Where-Object { $before -notcontains $_ } | Sort-Object { (Get-Item $_).LastWriteTime })
    $csv = $null
    if ($fresh.Count -gt 0) {
        $source = $fresh[-1]
        $ending = if ($source.EndsWith('.gz')) { '.csv.gz' } else { '.csv' }
        $csv = Join-Path $script:files "packaged-$name$ending"
        Copy-Item $source $csv
    }
    $code = if ($timedOut) { $null } else { $proc.ExitCode }
    return [ordered]@{ name = $name; scalability = $scalability; csv_file = $csv; exit_code = $code; timed_out = $timedOut
        seconds = $seconds; memory = $memory }
}

# Writes packaged.json, runs packaged_report.py on the run folder and records a step for each pass. Gives the lines of
# perf-packaged.md.
function Write-PackagedReport($package, $cook, $passes) {
    $whole = [ordered]@{ engine_version = $script:engineVersion; resolution = $Resolution; dry_run = [bool]$DryRun
        source_project = $SourceProject; lower_scalability = $LowerScalability; package = $package; cook = $cook; passes = $passes }
    [System.IO.File]::WriteAllText((Join-Path $script:run 'packaged.json'), ($whole | ConvertTo-Json -Depth 12), $utf8)
    $ErrorActionPreference = 'Continue'
    $text = & $Python -I (Join-Path $perfScripts 'packaged_report.py') $script:run 2>&1 | Out-String
    $ErrorActionPreference = 'Stop'
    $line = @($text -split "`r?`n" | Where-Object { $_.Trim().StartsWith('{') }) | Select-Object -Last 1
    $answer = if ($line) { $line | ConvertFrom-Json } else { $null }
    $ok = $answer -and (Get-Value $answer 'ok') -eq $true
    Add-Step 'perf-packaged.md is written' $ok $(if ($ok) { "$(Get-Value $answer 'lines') lines" } elseif ($answer) { Get-Value $answer 'error' } else { $text.Trim() })
    if (-not $ok) { return @() }
    $measured = Get-Value $answer 'measured'
    foreach ($pass in $passes) {
        $found = Get-Value $measured $pass['name']
        $both = (Get-Value $found 'fixed') -eq $true -and (Get-Value $found 'fly') -eq $true
        Add-Step "$($pass['name']) (scalability $($pass['scalability'])): the game measured the fixed camera and the fly path" $both "fixed $(Get-Value $found 'fixed'), fly $(Get-Value $found 'fly'), profile $(if ($pass['csv_file']) { Split-Path -Leaf $pass['csv_file'] } else { 'none' })"
    }
    return @(Get-Content -Encoding UTF8 (Join-Path $script:run 'perf-packaged.md'))
}

if (-not $RunFolder) {
    if (-not $Tools) { $Tools = Find-ToolsFolder }
    $RunFolder = Join-Path (Resolve-Path $Tools).Path "runs\perf-packaged\$(Get-Date -Format 'yyyyMMdd-HHmmss')"
}
$script:run = New-Folder $RunFolder
$script:logs = New-Folder (Join-Path $script:run 'logs')
$script:files = New-Folder (Join-Path $script:run 'files')
$out = New-Folder (Join-Path $script:run 'package')
$script:editorProcess = $null
$script:memory = [ordered]@{}
$script:engineVersion = ''
Write-Host "Run folder: $script:run"

$failedSteps = 0
try {
    if ($DryRun) {
        # The package session against the stand-in editor, two made up game profiles, then the same report as a real run.
        $script:engineVersion = 'stand-in'
        $fake = Join-Path $repo 'tests\unreal\python\fake_city_500.py'
        $ErrorActionPreference = 'Continue'
        $text = & $Python -I $fake $out 'package' 2>&1 | Out-String
        $code = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        [System.IO.File]::WriteAllText((Join-Path $script:logs 'dry-run.txt'), $text, $utf8)
        Add-Step 'the package script runs against the stand-in editor' ($code -eq 0) $text.Trim()
        $package = Read-Json (Join-Path $out 'package.json')
        if (-not $package) { throw 'stop' }
        $passes = @()
        foreach ($pair in @(@('epic', 3, 'epic.csv'), @('lower', $LowerScalability, 'lower.csv'))) {
            $csv = Join-Path $script:files "packaged-$($pair[0]).csv"
            Copy-Item (Join-Path $out "fake-game\$($pair[2])") $csv
            $passes += [ordered]@{ name = $pair[0]; scalability = $pair[1]; csv_file = $csv; exit_code = 0; timed_out = $false
                seconds = 0; memory = [ordered]@{ private_mb = $null; working_set_mb = $null; samples = 0 } }
        }
        Write-PackagedReport $package ([ordered]@{ seconds = 0; ok = $true; archive = '' }) $passes | ForEach-Object { Write-Host $_ }
        throw 'stop'
    }

    if (-not $SourceProject) { throw 'Give the kept perf project of the perf-far run with -SourceProject.' }
    if (-not (Test-Path (Join-Path $SourceProject "$projectName.uproject"))) { throw "$SourceProject holds no $projectName.uproject." }
    $Editor = Resolve-UnrealEditor $Editor $Engine
    if (-not (Test-Path $Editor)) { throw "UnrealEditor.exe was not found at $Editor." }
    $SourceProject = (Resolve-Path $SourceProject).Path
    $keptEngine = [string](Get-Value (Read-Json (Join-Path $SourceProject "$projectName.uproject")) 'EngineAssociation')
    $runEngine = Get-EngineAssociation $Editor
    if ($keptEngine -and $runEngine -and $keptEngine -ne $runEngine) {
        throw "The kept project was last opened with Unreal $keptEngine, not $runEngine. Run perf-far on it with this engine first."
    }
    $stamp = Read-Json (Join-Path $SourceProject 'plynth-perf-project.json')
    $blueprints = @(Get-List (Get-Value (Get-Value $stamp 'sends') 'blueprints'))
    if ($blueprints.Count -eq 0) { throw "The kept project $SourceProject records no sent buildings. Run perf-far on it first." }
    $script:engineVersion = Get-EditorVersion

    $script:project = Copy-KeptProject
    Set-EngineAssociation (Join-Path $script:project "$projectName.uproject") $Editor
    Install-LinkPlugin $script:project (Join-Path $repo 'engines\unreal\PlynthLink') $script:engineVersion
    $removed = @(Get-List (Get-Value (Invoke-PerfProject @('clear-level', $script:project)) 'removed'))
    Set-GameDefaultMap $script:project "$level.$(($level -split '/')[-1])"
    Add-Step 'the kept project is copied for the game' $true "$($blueprints.Count) buildings, the last run's level folders removed: $($removed.Count)"

    # The editor runs a copy of the shipped scripts and the level script, so compiled Python files never land in the source tree.
    $scripts = New-Folder (Join-Path $script:run 'scripts')
    Copy-Item -Recurse (Join-Path $repo 'engines\unreal\plynth_unreal') $scripts
    Copy-Item (Join-Path $perfScripts 'city_500.py') $scripts
    Copy-Item (Join-Path $perfScripts 'perf_numbers.py') $scripts
    Get-ChildItem -Recurse -Directory $scripts -Filter '__pycache__' | Remove-Item -Recurse -Force
    $settings = [ordered]@{ blueprints = $blueprints; out = ($out -replace '\\', '/'); count = $Count; seed = $Seed; level = $level
        warmup_seconds = $WarmupSeconds; measure_seconds = $MeasureSeconds; placement = $Placement; picture = $false
        lights_off = $false; clouds_off = $false; save_level = $true }
    $settingsFile = Join-Path $script:run 'package-settings.json'
    [System.IO.File]::WriteAllText($settingsFile, ($settings | ConvertTo-Json -Depth 4), $utf8)

    Initialize-LinkRun
    $script:editorProcess = Start-Editor
    $script:nodeId = Wait-Link (Get-MinutesLeft $FirstStartMinutes)
    if (-not $script:nodeId) {
        Add-Step 'the editor has Plynth Link loaded' $false $(if ($script:editorProcess.HasExited) { "the editor ended with code $($script:editorProcess.ExitCode)" } else { 'no pong' })
        throw 'stop'
    }
    Add-Step 'the editor has Plynth Link loaded' $true "node $($script:nodeId)"
    $folder = $scripts -replace '\\', '/'
    $code = "import sys`nsys.dont_write_bytecode = True`nif '$folder' not in sys.path: sys.path.insert(0, '$folder')`nimport city_500`ncity_500.package('$($settingsFile -replace '\\', '/')')`n"
    if (-not (Invoke-EditorPython $code)) { Write-Host '      the package script gave no answer within a minute; waiting for its files' }
    $package = Wait-City $out 'package.json'
    $built = $package -and (Get-Value $package 'ok') -eq $true -and (Get-Value $package 'saved_level') -eq $true -and (Get-Value $package 'sequence')
    $why = if (-not $package) { 'no package.json' } elseif (Get-Value $package 'error') { Get-Value $package 'error' } else { "$(Get-Value $package 'placed') copies placed, $(Get-Value $package 'kept_loaded') kept loaded, sequence of $(Get-Value (Get-Value $package 'sequence') 'seconds') s" }
    Add-Step 'the level with its copies and camera sequence is saved' ([bool]$built) $why
    $quit = Stop-EditorCleanly 5
    if (-not $quit) { Stop-Tree $script:editorProcess.Id }
    Add-Step 'the editor quits before the cook' $quit "exit code $(if ($script:editorProcess.HasExited) { $script:editorProcess.ExitCode } else { 'none' })"
    $script:editorProcess = $null
    if (-not $built) { throw 'stop' }

    $archive = New-Folder (Join-Path $script:run 'build')
    $cookStart = Get-Date
    $problem = Invoke-Cook $script:project $archive
    $cook = [ordered]@{ seconds = [Math]::Round(((Get-Date) - $cookStart).TotalSeconds, 0); ok = (-not $problem); archive = $archive }
    Add-Step 'RunUAT cooks and stages a Development Win64 build' (-not $problem) $(if ($problem) { $problem } else { "{0:N1} minutes" -f ($cook.seconds / 60.0) })
    if ($problem) { throw 'stop' }
    $game = @(Get-ChildItem -Recurse -File $archive -Filter "$projectName.exe" | Sort-Object { $_.FullName.Length } | Select-Object -First 1)
    if ($game.Count -eq 0) {
        Add-Step 'the staged build has the game' $false "no $projectName.exe below $archive"
        throw 'stop'
    }
    $sequence = Get-Value $package 'sequence'
    $stopShot = [string](Get-Value $sequence 'stop_shot')
    $passes = @()
    foreach ($pair in @(@('epic', 3), @('lower', $LowerScalability))) {
        $pass = Invoke-GamePass $pair[0] $pair[1] $game[0].FullName $stopShot
        Add-Step "$($pair[0]) (scalability $($pair[1])): the game ends on its own after the sequence" ((-not $pass['timed_out']) -and $pass['exit_code'] -eq 0) "$(if ($pass['timed_out']) { "stopped after $GameMinutes minutes" } else { "exit code $($pass['exit_code'])" }) after $($pass['seconds']) s, private bytes up to $($pass['memory']['private_mb']) MB"
        $passes += $pass
    }
    Write-PackagedReport $package $cook $passes | ForEach-Object { Write-Host $_ }
} catch {
    if ($_.Exception.Message -ne 'stop') { Add-Step 'the run' $false "stopped: $($_.Exception.Message)" }
} finally {
    if ($script:editorProcess) {
        $quit = $false
        try { $quit = Stop-EditorCleanly 5 } catch { $quit = $false }
        if (-not $quit -and -not $script:editorProcess.HasExited) { Stop-Tree $script:editorProcess.Id }
    }
    $failedSteps = Write-Summary 'Unreal packaged game perf run'
}

if ($failedSteps -gt 0) { exit 1 }
