param(
    [string]$Build = '',
    [string]$Editor = '',
    [string]$Engine = '',
    [string]$Config = 'Debug',
    [string]$Plynth = '',
    [string]$Tools = '',
    [string]$Blender = '',
    [int]$Affinity = 0,
    [string[]]$Samples = @('house', 'apartment', 'modern-villa'),
    [int]$Count = 500,
    [int]$Seed = 243,
    [int]$WarmupSeconds = 30,
    [int]$MeasureSeconds = 10,
    [int]$FirstStartMinutes = 60,
    [int]$StepMinutes = 40,
    [int]$TimeoutMinutes = 90,
    [string]$RunFolder = '',
    [string]$Python = 'python',
    [ValidateSet('on', 'off')][string]$Nanite = 'on',
    [ValidateSet('on', 'off')][string]$Lods = 'on',
    [ValidateSet('near', 'always')][string]$Openings = 'near',
    [ValidateSet('template', 'test')][string]$ProjectSettings = 'template',
    [ValidateSet('on', 'off')][string]$Far = 'on',
    [string]$FarGlass = 'on',
    [ValidateSet('on', 'off')][string]$LightsOff = 'on',
    [ValidateSet('on', 'off')][string]$NearLights = 'on',
    [ValidateSet('on', 'off')][string]$CloudsOff = 'on',
    [ValidateSet('on', 'off')][string]$Hzb = 'on',
    [ValidateSet('pcg', 'python')][string]$Placement = 'pcg',
    [string]$PerfProject = '',
    [switch]$Resend,
    [int]$HlodMinutes = 60,
    [switch]$NoStreaming,
    [switch]$DryRun
)

# Measures a level of many Plynth buildings in a real Unreal Editor with no window: a copy of the test project, the
# sample projects sent once each, then engines/unreal/tests/perf/city_500.py builds a World Partition level with
# the copies on a grid and measures frame time, draw calls and memory, empty and full with every copy loaded, and
# what one copy of each building draws (meshes, Nanite, instances, lights). Then, unless -NoStreaming, the editor
# quits, the HLOD builder of World Partition builds the saved level's HLODs, and a second editor session simulates
# the level so it streams with its normal loading range, measuring a street camera and the same roof cameras. The
# sends use the link's Nanite and distance version switches given by -Nanite and -Lods, and its doors and windows
# setting given by -Openings (near: real door and window actors only near the player, counted in both sessions; the
# streaming session makes the copy nearest each camera the one they watch). -Far (plynth budget far) and -FarGlass (the
# link's far glass distance: on, off or metres) are both on by default, as in a new project, so the Unreal sends make
# the far version at its default swap distance and the far glass at 60 m; -Far off and -FarGlass off measure without. The CSV profiles hold the GPU time of every render pass, the fixed camera over the full city
# writes one ProfileGPU tree to the editor log, and with -LightsOff on (the default) the city is measured once more
# with the copies' own lights hidden, so the cost of Plynth's lights shows on its own. With -NearLights on (the
# default) it is measured once more with only the lights each copy's near lights component keeps in the scene in the
# game, those of the copies near the camera, and the lights in the scene are counted at the fixed camera (the editor does
# not run the component, so the level script stands in for it with the same rule); the streaming session, which does run
# it, counts them too. With -CloudsOff on (the default)
# it is measured once more with the template's volumetric cloud hidden, so the buildings' own cost reads apart from the
# sky. With -Hzb on (the default) it is measured once more with r.HZBOcclusion 1, which tests the pieces without Nanite
# in one pass instead of one hardware occlusion query each, and the editor's own value is put back after it. Each
# measure with the buildings also lists their unique materials and how many mesh components draw without Nanite, without
# distance field lighting and without collision, counted once the copies are placed. -Placement pcg (the default)
# scatters the copies with a PCG graph on the same grid spots, with Python placement as the fallback; python places
# them from Python only. The project copy gets the PCG plugin. With -PerfProject <folder> the run keeps one project
# there instead of a fresh copy in the run folder, so its derived data and compiled shaders stay between runs: it is
# made on the first run, each run removes only the last run's level, and the buildings sent before are used again
# unless plynth.com, the samples, the Unreal scripts or the send switches changed (perf_project.py) or -Resend is
# given. With -ProjectSettings
# template the project copy gets the renderer settings of Unreal's own templates (no baked lighting, shader
# model 6, virtual shadow maps); test keeps the test project's, which has shader model 5 only, so no Nanite. The editor is
# -Editor, else the Unreal Engine 5 that -Engine names (a version such as 5.9 or an install folder), else the newest one
# installed; the engine's version is part of the kept project's send key. The editor runs at below normal priority, and the whole run stops after
# TimeoutMinutes. Every answer, profile and report lands in one run folder, with perf.json and perf.md holding the
# numbers. The editor starts with no frame rate limit every time (no smoothing, fixed frame rate or vsync, t.MaxFPS
# 1000, written into the project's ini by perf_project.py uncap and given on the command line), and a step fails when
# the empty level's frame time sits at a cap while the GPU and the game thread idle. With -DryRun the level script runs
# against the stand-in editor of the Python tests instead, and nothing else is started. Works in Windows PowerShell 5.1.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$sourceProject = Join-Path $repo 'engines\unreal\tests\PlynthLinkTest'
$perfScripts = Join-Path $repo 'engines\unreal\tests\perf'
$utf8 = New-Object System.Text.UTF8Encoding($false)
$script:steps = New-Object System.Collections.ArrayList
$script:answerCount = 0
$script:deadline = (Get-Date).AddMinutes($TimeoutMinutes)
. (Join-Path $PSScriptRoot 'template-rendering.ps1')
. (Join-Path $PSScriptRoot 'perf-editor.ps1')
. (Join-Path $PSScriptRoot 'find-engine.ps1')
$Samples = @($Samples | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

# Finds plynth.com in the build folder.
function Find-Plynth {
    $places = @((Join-Path $Build "app\$Config\plynth.com"), (Join-Path $Build 'app\plynth.com'), (Join-Path $Build 'plynth.com'))
    foreach ($place in $places) {
        if (Test-Path $place) { return (Resolve-Path $place).Path }
    }
    throw "plynth.com was not found in $Build. Build Plynth first or give it with -Plynth."
}

# Runs one plynth command with the scratch folders, saves its answer in the run folder and gives it back.
function Invoke-Plynth([string]$name, [string[]]$arguments, [int]$minutes = $StepMinutes) {
    $minutes = Get-MinutesLeft $minutes
    $script:answerCount++
    $stem = '{0:D2}-{1}' -f $script:answerCount, $name
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $script:plynthExe
    $info.Arguments = (@($arguments | ForEach-Object { ConvertTo-Argument $_ })) -join ' '
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.CreateNoWindow = $true
    $info.StandardOutputEncoding = $utf8
    $info.StandardErrorEncoding = $utf8
    $info.WorkingDirectory = $script:run
    foreach ($key in $script:plynthEnv.Keys) { $info.EnvironmentVariables[$key] = $script:plynthEnv[$key] }
    Write-Host "      plynth $($info.Arguments)"
    $process = [System.Diagnostics.Process]::Start($info)
    $out = $process.StandardOutput.ReadToEndAsync()
    $err = $process.StandardError.ReadToEndAsync()
    $timedOut = -not $process.WaitForExit($minutes * 60000)
    if ($timedOut) { Stop-Tree $process.Id }
    $process.WaitForExit()
    $text = $out.Result
    $file = Join-Path $script:answers "$stem.json"
    [System.IO.File]::WriteAllText($file, $text, $utf8)
    if ($err.Result) { [System.IO.File]::WriteAllText((Join-Path $script:answers "$stem.stderr.txt"), $err.Result, $utf8) }
    $answer = $null
    $line = @($text -split "`r?`n" | Where-Object { $_.Trim().StartsWith('{') }) | Select-Object -Last 1
    if ($line) {
        try { $answer = $line | ConvertFrom-Json } catch { $answer = $null }
    }
    $code = if ($timedOut) { -1 } else { $process.ExitCode }
    return [pscustomobject]@{ Name = $stem; Exit = $code; TimedOut = $timedOut; Answer = $answer; File = $file; Minutes = $minutes }
}

# Says in a few words why a plynth answer is not ok.
function Get-AnswerProblem($call) {
    if ($call.TimedOut) { return "no answer after $($call.Minutes) minutes" }
    if ($null -eq $call.Answer) { return "no JSON answer, exit code $($call.Exit)" }
    if ((Get-Value $call.Answer 'ok') -eq $true) { return '' }
    $problem = Get-Value $call.Answer 'error'
    if ($problem) { return "$(Get-Value $problem 'code'): $(Get-Value $problem 'message')" }
    return "not ok, exit code $($call.Exit)"
}

# Copies a sample project into the run folder with the starter level off, so every send stays in one level.
function Copy-Sample([string]$sample) {
    $source = Join-Path $repo "samples\projects\$sample"
    if (-not (Test-Path $source)) { throw "There is no sample project $sample." }
    $target = Join-Path $script:samplesFolder $sample
    Copy-Item -Recurse $source $target
    $set = Invoke-Plynth "$sample-starter-off" @('link', 'unreal', 'set', '--starter-level', 'off', '--nanite', $Nanite, '--lods', $Lods, '--openings', $Openings, '--far-glass', $FarGlass, '--project', $target) 5
    $problem = Get-AnswerProblem $set
    if ($problem) { Add-Step "${sample}: link unreal set --starter-level off --nanite $Nanite --lods $Lods --openings $Openings --far-glass $FarGlass" $false $problem }
    $farAnswer = Invoke-Plynth "$sample-far-$Far" @('budget', 'far', '--enabled', $Far, '--project', $target) 5
    $problem = Get-AnswerProblem $farAnswer
    if ($problem) { Add-Step "${sample}: budget far --enabled $Far" $false $problem }
    return (Resolve-Path $target).Path
}

# Gives the key of this run's sends: plynth.com, the sample projects, the Unreal scripts and the send switches.
function Get-SendKey {
    $pairs = New-Object System.Collections.ArrayList
    foreach ($sample in $Samples) { [void]$pairs.Add(@($sample, (Join-Path $repo "samples\projects\$sample"))) }
    $inputs = [ordered]@{ plynth = $script:plynthExe
        samples = $pairs
        scripts = @((Join-Path $repo 'engines\unreal\plynth_link.py'), (Join-Path $repo 'engines\unreal\plynth_unreal'))
        switches = [ordered]@{ nanite = $Nanite; lods = $Lods; openings = $Openings; far = $Far; far_glass = $FarGlass
            engine = (Get-EditorVersion) } }
    $file = Join-Path $script:run 'send-key-inputs.json'
    [System.IO.File]::WriteAllText($file, (ConvertTo-Json -Depth 5 $inputs), $utf8)
    return [string](Get-Value (Invoke-PerfProject @('key', $file)) 'key')
}

# Gives the project the run uses: a fresh copy of the test project in the run folder, or with -PerfProject the kept
# project, made there on the first run and cleared of the last run's level on the others.
function Initialize-Project {
    if (-not $PerfProject) {
        Copy-Item -Recurse $sourceProject $script:run
        $project = (Resolve-Path (Join-Path $script:run 'PlynthLinkTest')).Path
        Set-EngineAssociation (Join-Path $project 'PlynthLinkTest.uproject') $Editor
        if ($ProjectSettings -eq 'template') { Set-TemplateRendering $project }
        Enable-ProjectPlugin $project 'PCG'
        Install-LinkPlugin $project (Join-Path $repo 'engines\unreal\PlynthLink') (Get-EditorVersion)
        Invoke-PerfProject @('uncap', $project) | Out-Null
        return $project
    }
    $project = New-Folder $PerfProject
    if (-not (Test-Path (Join-Path $project 'PlynthLinkTest.uproject'))) {
        Copy-Item -Recurse (Join-Path $sourceProject '*') $project
        if ($ProjectSettings -eq 'template') { Set-TemplateRendering $project }
        Add-Step 'the kept perf project is made' $true $project
    }
    Enable-ProjectPlugin $project 'PCG'
    Install-LinkPlugin $project (Join-Path $repo 'engines\unreal\PlynthLink') (Get-EditorVersion)
    Set-EngineAssociation (Join-Path $project 'PlynthLinkTest.uproject') $Editor
    Invoke-PerfProject @('uncap', $project) | Out-Null
    Invoke-PerfProject @('init', $project, $ProjectSettings) | Out-Null
    $removed = @(Get-List (Get-Value (Invoke-PerfProject @('clear-level', $project)) 'removed'))
    Write-Host "      kept project $project, the last run's level folders removed: $($removed.Count)"
    return $project
}

# Builds the HLODs of the saved city level with World Partition's builder, with the editor closed, at below normal
# priority. Gives an empty text when it worked, else why not.
function Invoke-HlodBuild([string]$level) {
    $commandlet = Join-Path (Split-Path $Editor) 'UnrealEditor-Cmd.exe'
    if (-not (Test-Path $commandlet)) { return "UnrealEditor-Cmd.exe was not found beside $Editor" }
    $arguments = @((Join-Path $script:project 'PlynthLinkTest.uproject'), $level, '-run=WorldPartitionBuilderCommandlet',
        '-Builder=WorldPartitionHLODsBuilder', '-AllowCommandletRendering', '-unattended', '-nosplash', '-nopause',
        ('-abslog=' + (Join-Path $script:logs 'hlod.log')))
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $commandlet
    $info.Arguments = (@($arguments | ForEach-Object { ConvertTo-Argument $_ })) -join ' '
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $script:run
    [System.IO.File]::WriteAllText((Join-Path $script:logs 'hlod-command.txt'), "$commandlet $($info.Arguments)", $utf8)
    $proc = [System.Diagnostics.Process]::Start($info)
    $until = (Get-Date).AddMinutes((Get-MinutesLeft $HlodMinutes))
    while (-not $proc.HasExited -and (Get-Date) -lt $until) { Set-TreeLimit $proc.Id; Start-Sleep -Seconds 3 }
    if (-not $proc.HasExited) { Stop-Tree $proc.Id; return "no end after $HlodMinutes minutes" }
    if ($proc.ExitCode -ne 0) { return "exit code $($proc.ExitCode), see logs\hlod.log" }
    return ''
}

# Gives one line about one camera phase of one measure: frame time from the editor's own frames and the profile.
function Get-PhaseLine([string]$name, $phase) {
    if (-not $phase) { return "${name}: not measured" }
    $frames = Get-Value $phase 'frame_ms'
    $csv = Get-Value $phase 'csv'
    $parts = @("${name}: $(Get-Value $phase 'frames') frames, frame $(Format-Number (Get-Value $frames 'avg') 2) ms avg, $(Format-Number (Get-Value $frames 'p95') 2) ms p95, $(Format-Number (Get-Value $phase 'fps') 1) fps")
    if ($csv) {
        $engineFrame = Get-Value $csv 'frame_ms'
        if ($engineFrame) { $parts += "engine frame $(Format-Number (Get-Value $engineFrame 'avg') 2) ms" }
        foreach ($pair in @(@('gpu_ms', 'GPU', 'ms'), @('game_thread_ms', 'game thread', 'ms'), @('render_thread_ms', 'render thread', 'ms'), @('draw_calls', 'draw calls', ''), @('occlusion_draw_calls', 'of them occlusion tests', ''), @('shadow_draw_calls', 'shadow draws', ''), @('translucency_draw_calls', 'translucent draws', ''), @('lights', 'lights', ''), @('primitives', 'triangles', ''))) {
            $value = Get-Value $csv $pair[0]
            if ($value) {
                $decimals = if ($pair[2]) { 2 } else { 0 }
                $parts += "$($pair[1]) $(Format-Number (Get-Value $value 'avg') $decimals)$(if ($pair[2]) { ' ms' })"
            }
        }
    } else {
        $parts += 'no CSV profile'
    }
    return ($parts -join ', ')
}

# Gives one line with the GPU time of the costliest render passes of one camera phase, from its CSV profile, or null
# when the profile has no GPU pass columns. The whole frame's total is left out.
function Get-GpuPassLine([string]$name, $phase, [int]$top = 12) {
    $passes = Get-Value (Get-Value $phase 'csv') 'gpu_passes'
    if (-not $passes) { return $null }
    $sorted = @($passes.PSObject.Properties | Where-Object { $_.Name -ne 'Total' } |
        Sort-Object -Property @{ Expression = { [double](Get-Value $_.Value 'avg') } } -Descending | Select-Object -First $top)
    $parts = @($sorted | ForEach-Object { "$($_.Name) $(Format-Number (Get-Value $_.Value 'avg') 2) ms" })
    return "${name} GPU by pass: $($parts -join ', ')"
}

# Gives the lines of perf.md on what the copies hold: their mesh components, those hidden for good (never drawn, so
# never tested), those drawn without Nanite, without distance field lighting and without collision, the reasons of
# those drawn without Nanite, and their unique materials, material instances and shared instances. None without a
# census.
function Get-CensusLines($census) {
    if (-not $census) { return @() }
    $lines = @("- $(Get-Value $census 'components') mesh components in $(Get-Value $census 'copies') copies, $(Get-Value $census 'hidden') of them hidden for good ($(Get-Value $census 'hidden_not_nanite') of those without Nanite, never drawn and never tested), $(Get-Value $census 'not_nanite') drawn without Nanite, $(Get-Value $census 'no_distance_field') without distance field lighting, $(Get-Value $census 'no_collision') without collision")
    $reasons = Get-Value $census 'not_nanite_by_reason'
    if ($reasons) {
        $parts = @($reasons.PSObject.Properties | ForEach-Object { "$($_.Name) $($_.Value)" })
        if ($parts.Count) { $lines += "- drawn without Nanite by reason: $($parts -join ', ')" }
    }
    $lines += "- $(Get-Value $census 'materials') unique materials, $(Get-Value $census 'material_instances') of them material instances, $(Get-Value $census 'shared_material_instances') shared between buildings"
    return $lines
}

# Gives the line of perf.md that counts the lights the near lights keep in the scene: at the fixed camera as the engine
# holds them and as the rule gives them, and the fewest, mean and most along the fly path.
function Get-NearLightsLine($near) {
    if (-not $near) { return '- near lights: not counted' }
    $fly = Get-Value $near 'fly'
    return "- near lights: $(Get-Value $near 'registered_fixed') of $(Get-Value $near 'lights') lights in the scene at the fixed camera ($(Get-Value $near 'rule_fixed') by the rule), $(Get-Value $fly 'fewest') to $(Get-Value $fly 'most') along the fly path (mean $(Get-Value $fly 'mean')), $(Get-Value $near 'copies') copies with the component, max draw distance scale $(Get-Value $near 'draw_scale')"
}

# Writes perf.json and perf.md in the run folder from the level script's result, the sends and the memory notes,
# copies the profiles and memory reports beside them, records the steps and gives the lines of perf.md.
function Write-PerfReport($city, [string]$out) {
    $files = New-Folder (Join-Path $out 'files')
    $measures = Get-Value $city 'measures'
    foreach ($label in 'empty', 'city', 'city_lights_off', 'city_near_lights', 'city_no_clouds', 'city_hzb') {
        $measure = Get-Value $measures $label
        foreach ($phase in 'fixed', 'fly') {
            $file = Get-Value (Get-Value $measure $phase) 'csv_file'
            if ($file -and (Test-Path $file)) { Copy-Item $file (Join-Path $files "$label-$phase$([System.IO.Path]::GetExtension($file))") }
        }
        $report = Get-Value (Get-Value $measure 'memory') 'file'
        if ($report -and (Test-Path $report)) { Copy-Item $report (Join-Path $files "$label.memreport") }
    }
    $whole = [ordered]@{ engine_version = $script:engineVersion; samples = $Samples; sends = $script:sends; city = $city; editor_memory = $script:memory; dry_run = [bool]$DryRun }
    [System.IO.File]::WriteAllText((Join-Path $script:run 'perf.json'), ($whole | ConvertTo-Json -Depth 12), $utf8)

    $shares = @(Get-List (Get-Value $city 'per_blueprint'))
    $names = @(Get-List (Get-Value $city 'blueprints') | ForEach-Object { ($_ -split '/')[-1] })
    $mix = @(for ($i = 0; $i -lt $names.Count; $i++) { "$($names[$i]) x$(if ($i -lt $shares.Count) { $shares[$i] } else { '?' })" }) -join ', '
    $lines = @("# $(Get-Value $city 'placed') Plynth buildings in one World Partition level", '',
        "Unreal $($script:engineVersion), editor viewport without a window, every copy loaded (no streaming, no HLOD). $(Get-Value $city 'count') Blueprint copies of $mix on a grid $(Format-Number (Get-Value $city 'grid_m') 0) m across, $(Format-Number (Get-Value $city 'spacing_m') 1) m apart, random turns (seed $(Get-Value $city 'seed')).",
        "The open world template's landscape is taken out ($(Get-Value $city 'landscape_removed') landscape actors), so no copy stands inside its hills, and a flat ground $(Format-Number (Get-Value $city 'ground_m') 0) m across lies under the grid.",
        "Each state measured for $MeasureSeconds s from a fixed camera over a corner and $MeasureSeconds s on a fly path across the roofs; memory from memreport -full and the editor process.", '')
    foreach ($label in 'empty', 'city', 'city_lights_off', 'city_near_lights', 'city_no_clouds', 'city_hzb') {
        $measure = Get-Value $measures $label
        if ($label -ne 'empty' -and $label -ne 'city' -and -not $measure) { continue }
        $title = switch ($label) {
            'empty' { 'Empty level' }
            'city' { "$(Get-Value $city 'placed') buildings" }
            'city_lights_off' { "$(Get-Value $city 'placed') buildings with their $(Get-Value $city 'lights_hidden') lights hidden" }
            'city_near_lights' { "$(Get-Value $city 'placed') buildings with only the lights their near lights keep in the scene" }
            'city_hzb' { "$(Get-Value $city 'placed') buildings with r.HZBOcclusion 1 (one occlusion pass instead of a query for each piece without Nanite)" }
            default { "$(Get-Value $city 'placed') buildings with the template's volumetric cloud hidden ($(Get-Value $city 'clouds_hidden') cloud components)" }
        }
        $lines += "## $title"
        foreach ($pair in @(@('fixed', 'fixed camera'), @('fly', 'fly path'))) {
            $phase = Get-Value $measure $pair[0]
            $lines += '- ' + (Get-PhaseLine $pair[1] $phase)
            $gpu = Get-GpuPassLine $pair[1] $phase
            if ($gpu) { $lines += "  - $gpu" }
        }
        if (Get-Value (Get-Value $measure 'fixed') 'profile_gpu') { $lines += '- a ProfileGPU tree of one frame of the fixed camera is in logs/editor.log' }
        if ($label -eq 'city_near_lights') { $lines += Get-NearLightsLine (Get-Value $city 'near_lights') }
        if ($label -ne 'empty') { $lines += Get-CensusLines (Get-Value $city 'census') }
        if ($label -eq 'empty' -or $label -eq 'city') {
            $memory = Get-Value $measure 'memory'
            $process = if ($script:memory.Contains("measure-$label")) { $script:memory["measure-$label"] } else { $null }
            $lines += "- memory: process $(Format-Number (Get-Value $memory 'process_physical_mb') 0) MB (peak $(Format-Number (Get-Value $memory 'process_physical_peak_mb') 0) MB), textures $(Format-Number (Get-Value $memory 'textures_mb') 0) MB, editor private bytes $(Format-Number $(if ($process) { $process.private_mb }) 0) MB"
        }
        $lines += ''
    }
    $empty = Get-Value (Get-Value $measures 'empty') 'memory'
    $full = Get-Value (Get-Value $measures 'city') 'memory'
    $before = Get-Value $empty 'process_physical_mb'
    $after = Get-Value $full 'process_physical_mb'
    if ($null -ne $before -and $null -ne $after) { $lines += "The buildings add $(Format-Number ($after - $before) 0) MB to the process." }
    $placing = Get-Value $city 'placement'
    $placedBy = if ((Get-Value $placing 'used') -eq 'pcg') { 'a PCG graph' } elseif ((Get-Value $placing 'note')) { "Python, as PCG did not ($(Get-Value $placing 'note'))" } else { 'Python' }
    $lines += "Placing the copies with $placedBy took $(Format-Number (Get-Value $city 'place_seconds') 1) s; shaders and textures were ready $(Format-Number (Get-Value $city 'wait_for_rendering_seconds') 1) s after."
    $settingsUsed = Get-Value $city 'editor_settings'
    $lines += "Editor setting Use Less CPU when in Background: $(Get-Value $settingsUsed 'throttle_cpu_when_not_foreground') (also set off on the command line)."
    $lines += "Frame rate limits: smoothing $(Get-Value $settingsUsed 'smooth_frame_rate'), fixed frame rate $(Get-Value $settingsUsed 'use_fixed_frame_rate'), editor vsync $(Get-Value $settingsUsed 'enable_v_sync'), console $((@(Get-List (Get-Value $settingsUsed 'console')) | Where-Object { $_ -like 't.MaxFPS*' -or $_ -like 'r.VSync*' }) -join ', ') (also in the project ini and on the command line)."
    $project = Get-Value $city 'project'
    $kept = if ($PerfProject) { "Kept project $PerfProject$(if (@($script:sends.Values | Where-Object { $_.Contains('reused') }).Count -gt 0) { ', buildings of an earlier send used again' } else { ', buildings sent in this run' })." } else { 'Fresh project copy in the run folder.' }
    $lines += $kept
    $lines += "Link switches of the sends: Nanite $Nanite, distance versions $Lods, doors and windows $Openings, far version $Far, far glass $FarGlass. Project renderer settings: $ProjectSettings (baked lighting allowed $(Get-Value $project 'static_lighting'), shader model 6 $(Get-Value $project 'shader_model_6'), r.HZBOcclusion $(Get-Value $project 'hzb_occlusion'))."
    $levelCounts = Get-Value $city 'level_counts'
    $lines += "The level holds $(Get-Value $levelCounts 'actors') actors in the editor, with $(Get-Value $levelCounts 'real_openings') real door and window actors in the copies."
    $costs = Get-Value $city 'per_blueprint_cost'
    if ($costs) {
        $lines += ''
        $lines += '## What one copy draws'
        foreach ($path in @(Get-List (Get-Value $city 'blueprints'))) {
            $cost = Get-Value $costs $path
            if (-not $cost) { $lines += "- $(($path -split '/')[-1]): not counted"; continue }
            $lines += "- $(($path -split '/')[-1]): $(Get-Value $cost 'meshes') mesh components ($(Get-Value $cost 'nanite') Nanite, $(Get-Value $cost 'static') static, $(Get-Value $cost 'no_shadow') without shadow, $(Get-Value $cost 'instanced') instanced with $(Get-Value $cost 'instances') instances, $(Get-Value $cost 'still_openings') of them still doors and windows, $(Get-Value $cost 'hidden') hidden for good, $(Get-Value $cost 'parts') parts of which $(Get-Value $cost 'merged') merged small parts, $(Get-Value $cost 'kit') kit pieces), $(Get-Value $cost 'child_actors') door and window actors with $(Get-Value $cost 'child_meshes') meshes ($(Get-Value $cost 'child_nanite') Nanite), $(Get-Value $cost 'nanite_mesh_assets') of $(Get-Value $cost 'mesh_assets') mesh assets Nanite, $(Get-Value $cost 'lights') lights ($(Get-Value $cost 'shadowed_lights') with shadows, $(Get-Value $cost 'faded_lights') fading out)"
        }
    }
    foreach ($note in @(Get-List (Get-Value $city 'notes'))) { $lines += "Skipped engine call: $note" }
    [System.IO.File]::WriteAllText((Join-Path $script:run 'perf.md'), (($lines -join "`r`n") + "`r`n"), $utf8)

    $ok = (Get-Value $city 'ok') -eq $true
    $scriptError = Get-Value $city 'error'
    Add-Step 'the level script ends without an error' $ok "$(if ($scriptError) { $scriptError } else { 'ok' })"
    $placed = Get-Value $city 'placed'
    Add-Step "the level holds $Count copies" ($placed -eq $Count) "$placed placed, World Partition $(Get-Value $city 'world_partition')"
    foreach ($label in 'empty', 'city') {
        $measure = Get-Value $measures $label
        $measured = $measure -and (Get-Value $measure 'fixed') -and (Get-Value $measure 'fly')
        $hasMemory = $measured -and $null -ne (Get-Value (Get-Value $measure 'memory') 'process_physical_mb')
        $hasProfile = $measured -and (Get-Value (Get-Value $measure 'fixed') 'csv') -and (Get-Value (Get-Value $measure 'fly') 'csv')
        Add-Step "${label}: frame times, profile and memory are measured" ($measured -and $hasMemory -and $hasProfile) "frames $([bool]$measured), profile $([bool]$hasProfile), memory $([bool]$hasMemory)"
    }
    # An empty level that draws at 60, 120, 30 or 64 frames a second while the GPU and game thread idle is held by a limit,
    # and every frame rate of the run would be that limit, not the buildings.
    $capNotes = @()
    $capped = $false
    $emptyMeasure = Get-Value $measures 'empty'
    foreach ($phaseName in 'fixed', 'fly') {
        $cap = Get-Value (Get-Value $emptyMeasure $phaseName) 'frame_cap'
        if (-not $cap -or (Get-Value $cap 'measured') -ne $true) { $capped = $true; $capNotes += "${phaseName}: not measured"; continue }
        $at = Get-Value $cap 'cap_ms'
        if ($null -ne $at) {
            $capped = $true
            $capNotes += "${phaseName}: $(Get-Value $cap 'source') frame $(Format-Number (Get-Value $cap 'frame_ms') 2) ms sits at the $(Format-Number $at 2) ms cap, GPU $(Format-Number (Get-Value $cap 'gpu_ms') 2) ms, game thread $(Format-Number (Get-Value $cap 'game_thread_ms') 2) ms"
        } else {
            $capNotes += "${phaseName}: no cap"
        }
    }
    Add-Step 'empty: the frame time sits at no frame rate cap' (-not $capped) ($capNotes -join '; ')
    $cityFixed = Get-Value (Get-Value $measures 'city') 'fixed'
    $cityPasses = Get-Value (Get-Value $cityFixed 'csv') 'gpu_passes'
    $passCount = if ($cityPasses) { @($cityPasses.PSObject.Properties).Count } else { 0 }
    Add-Step 'city: the profile gives the GPU time of each render pass' ($passCount -gt 0) "$passCount GPU pass columns"
    if ($LightsOff -eq 'on') {
        $dark = Get-Value $measures 'city_lights_off'
        $measured = $dark -and (Get-Value (Get-Value $dark 'fixed') 'csv') -and (Get-Value (Get-Value $dark 'fly') 'csv')
        $hidden = Get-Value $city 'lights_hidden'
        $gpuLit = Get-Value (Get-Value (Get-Value $cityFixed 'csv') 'gpu_ms') 'avg'
        $gpuDark = Get-Value (Get-Value (Get-Value (Get-Value $dark 'fixed') 'csv') 'gpu_ms') 'avg'
        Add-Step "city with the copies' lights hidden: frame times and profile are measured" ([bool]$measured -and $hidden -gt 0) "$hidden lights hidden and $(Get-Value $city 'lights_shown') shown again, fixed camera GPU $(Format-Number $gpuLit 2) ms with them, $(Format-Number $gpuDark 2) ms without"
    }
    if ($NearLights -eq 'on') {
        $few = Get-Value $measures 'city_near_lights'
        $measured = $few -and (Get-Value (Get-Value $few 'fixed') 'csv') -and (Get-Value (Get-Value $few 'fly') 'csv')
        $near = Get-Value $city 'near_lights'
        $inScene = Get-Value $near 'registered_fixed'
        $all = Get-Value $near 'lights'
        $counted = $null -ne $inScene -and $inScene -eq (Get-Value $near 'rule_fixed') -and $inScene -lt $all
        $gpuFew = Get-Value (Get-Value (Get-Value (Get-Value $few 'fixed') 'csv') 'gpu_ms') 'avg'
        Add-Step "city with the near lights: frame times are measured and only the lights near the camera stay in the scene" ([bool]$measured -and $counted) "$inScene of $all lights in the scene at the fixed camera, $(Get-Value $near 'copies') copies with the component, fixed camera GPU $(Format-Number $gpuFew 2) ms"
    }
    if ($CloudsOff -eq 'on') {
        $clear = Get-Value $measures 'city_no_clouds'
        $measured = $clear -and (Get-Value (Get-Value $clear 'fixed') 'csv') -and (Get-Value (Get-Value $clear 'fly') 'csv')
        $hidden = Get-Value $city 'clouds_hidden'
        $gpuSky = Get-Value (Get-Value (Get-Value $cityFixed 'csv') 'gpu_ms') 'avg'
        $gpuClear = Get-Value (Get-Value (Get-Value (Get-Value $clear 'fixed') 'csv') 'gpu_ms') 'avg'
        Add-Step "city with the template's cloud hidden: frame times and profile are measured" ([bool]$measured -and $hidden -gt 0) "$hidden cloud components hidden and $(Get-Value $city 'clouds_shown') shown again, fixed camera GPU $(Format-Number $gpuSky 2) ms with it, $(Format-Number $gpuClear 2) ms without"
    }
    if ($Hzb -eq 'on') {
        $tested = Get-Value $measures 'city_hzb'
        $measured = $tested -and (Get-Value (Get-Value $tested 'fixed') 'csv') -and (Get-Value (Get-Value $tested 'fly') 'csv')
        $queries = Get-Value (Get-Value (Get-Value $cityFixed 'csv') 'occlusion_draw_calls') 'avg'
        $left = Get-Value (Get-Value (Get-Value (Get-Value $tested 'fixed') 'csv') 'occlusion_draw_calls') 'avg'
        Add-Step 'city with r.HZBOcclusion 1: frame times and profile are measured' ([bool]$measured -and (Get-Value $city 'hzb_set') -eq $true) "fixed camera occlusion tests $(Format-Number $queries 0) with hardware queries, $(Format-Number $left 0) with one pass, r.HZBOcclusion $(Get-Value $city 'hzb_before') put back"
    }
    $census = Get-Value $city 'census'
    Add-Step 'the components and materials of the copies are counted' ($null -ne $census -and (Get-Value $census 'copies') -eq (Get-Value $city 'placed')) "$(Get-Value $census 'copies') copies, $(Get-Value $census 'components') mesh components, $(Get-Value $census 'materials') unique materials"
    # The editor draws nothing in some window states; more draw calls with the buildings than without shows it drew them.
    $drawEmpty = Get-Value (Get-Value (Get-Value (Get-Value (Get-Value $measures 'empty') 'fixed') 'csv') 'draw_calls') 'avg'
    $drawCity = Get-Value (Get-Value (Get-Value (Get-Value (Get-Value $measures 'city') 'fixed') 'csv') 'draw_calls') 'avg'
    $drew = $null -ne $drawEmpty -and $null -ne $drawCity -and $drawCity -gt $drawEmpty
    Add-Step 'the viewport drew the buildings' $drew "draw calls empty $(Format-Number $drawEmpty 0), with buildings $(Format-Number $drawCity 0)"
    if ($Openings -eq 'near') {
        $real = Get-Value $levelCounts 'real_openings'
        Add-Step 'the editor holds no door or window actors of the copies' ($real -eq 0) "$real real door and window actors, $(Get-Value $levelCounts 'actors') actors in the level"
    }
    return $lines
}

# Adds the streaming session to perf.json and perf.md: the street and roof cameras with World Partition streaming and
# HLODs, and how many copies and HLOD actors were loaded at each. Records the steps and gives the new lines.
function Write-StreamReport($stream, [string]$out) {
    $files = New-Folder (Join-Path $out 'files')
    $measures = Get-Value $stream 'measures'
    foreach ($label in 'street', 'above') {
        $measure = Get-Value $measures $label
        foreach ($phase in 'fixed', 'fly') {
            $file = Get-Value (Get-Value $measure $phase) 'csv_file'
            if ($file -and (Test-Path $file)) { Copy-Item $file (Join-Path $files "stream-$label-$phase$([System.IO.Path]::GetExtension($file))") }
        }
    }
    $wholePath = Join-Path $script:run 'perf.json'
    $whole = Read-Json $wholePath
    if ($whole) {
        $whole | Add-Member -NotePropertyName 'stream' -NotePropertyValue $stream -Force
        [System.IO.File]::WriteAllText($wholePath, ($whole | ConvertTo-Json -Depth 14), $utf8)
    }
    $lines = @('', '## Streaming with HLODs',
        "The saved level simulated in the editor, so World Partition loads the copies within its normal loading range of the camera and shows the HLODs beyond. Street camera at 1.7 m in the street at x $(Format-Number (Get-Value $stream 'street_x_m') 1) m, standing then travelling 200 m; above the roofs the same cameras as the all loaded measure.")
    $counts = Get-Value $stream 'counts'
    foreach ($label in 'street', 'above') {
        $measure = Get-Value $measures $label
        $count = Get-Value $counts $label
        $title = if ($label -eq 'street') { 'street' } else { 'above the roofs' }
        $lines += "- ${title}: $(Get-Value $count 'copies') copies and $(Get-Value $count 'hlod_actors') HLOD actors loaded, $(Get-Value $count 'actors') actors in all; $(Get-Value $count 'near_copies') copies near the watched copy $(Get-Value (Get-Value (Get-Value $stream 'watch') $label) 'watcher') with $(Get-Value $count 'real_openings') real door and window actors; $(Get-Value $count 'registered_lights') of their $(Get-Value $count 'lights') lights in the scene"
        $lines += '  - ' + (Get-PhaseLine 'standing' (Get-Value $measure 'fixed'))
        $lines += '  - ' + (Get-PhaseLine 'moving' (Get-Value $measure 'fly'))
    }
    foreach ($note in @(Get-List (Get-Value $stream 'notes'))) { $lines += "Skipped engine call: $note" }
    [System.IO.File]::AppendAllText((Join-Path $script:run 'perf.md'), (($lines -join "`r`n") + "`r`n"), $utf8)
    $ok = (Get-Value $stream 'ok') -eq $true
    $scriptError = Get-Value $stream 'error'
    Add-Step 'the streaming session ends without an error' $ok "$(if ($scriptError) { $scriptError } else { 'ok' })"
    foreach ($label in 'street', 'above') {
        $measure = Get-Value $measures $label
        $measured = $measure -and (Get-Value (Get-Value $measure 'fixed') 'csv') -and (Get-Value (Get-Value $measure 'fly') 'csv')
        Add-Step "streaming ${label}: frame times and profile are measured" ([bool]$measured) "profile $([bool]$measured)"
        if ($Openings -eq 'near') {
            $count = Get-Value $counts $label
            $nearCopies = Get-Value $count 'near_copies'
            $realDoors = Get-Value $count 'real_openings'
            Add-Step "streaming ${label}: only the copies near the watched one have real doors and windows" ($nearCopies -ge 1 -and $nearCopies -lt (Get-Value $count 'copies') -and $realDoors -gt 0) "$nearCopies of $(Get-Value $count 'copies') copies near, $realDoors real door and window actors"
        }
        if ($NearLights -eq 'on') {
            $count = Get-Value $counts $label
            $inScene = Get-Value $count 'registered_lights'
            $loaded = Get-Value $count 'lights'
            Add-Step "streaming ${label}: the near lights keep only the lights near the watched copy in the scene" ($null -ne $inScene -and $inScene -lt $loaded) "$inScene of $loaded loaded lights in the scene"
        }
    }
    return $lines
}

Initialize-LinkRun
$script:editorProcess = $null
$script:memory = [ordered]@{}
$script:sends = [ordered]@{}
$script:engineVersion = ''

if (-not $DryRun) {
    if (-not $Build -and -not $Plynth) { throw 'Give the build folder with -Build, or plynth.com with -Plynth.' }
    $Editor = Resolve-UnrealEditor $Editor $Engine
    if (-not (Test-Path $Editor)) { throw "UnrealEditor.exe was not found at $Editor." }
    if (-not (Test-Path (Join-Path $sourceProject 'PlynthLinkTest.uproject'))) { throw "The test project is missing in $sourceProject." }
    $script:plynthExe = if ($Plynth) { (Resolve-Path $Plynth).Path } else { Find-Plynth }
}
if (-not $RunFolder) {
    if (-not $Tools) { $Tools = Find-ToolsFolder }
    $RunFolder = Join-Path (Resolve-Path $Tools).Path "runs\perf\$(Get-Date -Format 'yyyyMMdd-HHmmss')"
}
$script:run = New-Folder $RunFolder
$script:answers = New-Folder (Join-Path $script:run 'answers')
$script:logs = New-Folder (Join-Path $script:run 'logs')
$out = New-Folder (Join-Path $script:run 'perf')
Write-Host "Run folder: $script:run"

$failedSteps = 0
try {
    if ($DryRun) {
        # The level script against the stand-in editor, then the same report as a real run.
        $script:engineVersion = 'stand-in'
        $fake = Join-Path $repo 'tests\unreal\python\fake_city_500.py'
        $ErrorActionPreference = 'Continue'
        $text = & $Python -I $fake $out 2>&1 | Out-String
        $code = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        [System.IO.File]::WriteAllText((Join-Path $script:logs 'dry-run.txt'), $text, $utf8)
        Add-Step 'the level script runs against the stand-in editor' ($code -eq 0) $text.Trim()
        $city = Read-Json (Join-Path $out 'city.json')
        if (-not $city) { throw 'stop' }
        Write-PerfReport $city $out | ForEach-Object { Write-Host $_ }
        $stream = Read-Json (Join-Path $out 'stream.json')
        if ($stream -and -not $NoStreaming) { Write-StreamReport $stream $out | ForEach-Object { Write-Host $_ } }
        throw 'stop'
    }

    $script:samplesFolder = New-Folder (Join-Path $script:run 'samples')
    $scripts = New-Folder (Join-Path $script:run 'scripts')
    $scratch = @{}
    foreach ($name in 'config', 'appdata', 'local', 'profile', 'temp') { $scratch[$name] = New-Folder (Join-Path $script:run $name) }
    $toolsFolder = if ($Tools) { (Resolve-Path $Tools).Path } else { Find-ToolsFolder }
    $private = New-Folder (Join-Path $toolsFolder 'blender-private')
    foreach ($name in 'config', 'scripts', 'extensions', 'datafiles', 'xdg') { New-Folder (Join-Path $private $name) | Out-Null }

    $script:project = Initialize-Project
    # The editor runs a copy of the shipped scripts and the level script, so compiled Python files never land in the source tree.
    Copy-Item (Join-Path $repo 'engines\unreal\plynth_link.py') $scripts
    Copy-Item -Recurse (Join-Path $repo 'engines\unreal\plynth_unreal') $scripts
    Copy-Item (Join-Path $perfScripts 'city_500.py') $scripts
    Copy-Item (Join-Path $perfScripts 'perf_numbers.py') $scripts
    Get-ChildItem -Recurse -Directory $scripts -Filter '__pycache__' | Remove-Item -Recurse -Force

    $script:plynthEnv = [ordered]@{
        PLYNTH_CONFIG_DIR = $scratch['config']
        APPDATA = $scratch['appdata']
        LOCALAPPDATA = $scratch['local']
        USERPROFILE = $scratch['profile']
        HOME = $scratch['profile']
        TEMP = $scratch['temp']
        TMP = $scratch['temp']
        BLENDER_USER_RESOURCES = $private
        BLENDER_USER_CONFIG = Join-Path $private 'config'
        BLENDER_USER_SCRIPTS = Join-Path $private 'scripts'
        BLENDER_USER_EXTENSIONS = Join-Path $private 'extensions'
        BLENDER_USER_DATAFILES = Join-Path $private 'datafiles'
        XDG_DATA_HOME = Join-Path $private 'xdg'
        PLYNTH_BLENDER_PRIVATE = $private
        PLYNTH_UNREAL_SCRIPTS = $scripts
    }
    if ($Blender) { $script:plynthEnv['PLYNTH_BLENDER'] = (Resolve-Path $Blender).Path }
    Write-Host "Plynth: $script:plynthExe"
    Write-Host "Editor: $Editor"

    $sendKey = ''
    $reuse = $null
    if ($PerfProject) {
        $sendKey = Get-SendKey
        $resendArgs = @('check', $script:project, $sendKey) + $(if ($Resend) { @('--resend') } else { @() })
        $reuse = Invoke-PerfProject $resendArgs
    }
    $reusing = $reuse -and (Get-Value $reuse 'reuse') -eq $true
    if ($PerfProject) { Add-Step "the kept project's buildings are $(if ($reusing) { 'used again' } else { 'sent again' })" $true (Get-Value $reuse 'why') }

    if (-not $reusing) {
        # The sample projects use the sample furniture and materials, so the run gets its own library with them.
        $init = Invoke-Plynth 'library-init' @('library', 'init', (Join-Path $script:run 'library'), '--use') 5
        $problem = Get-AnswerProblem $init
        Add-Step 'a scratch library is made and used' (-not $problem) $problem
        if ($problem) { throw 'stop' }
        $added = Invoke-Plynth 'samples-add' @('samples', 'add')
        $problem = Get-AnswerProblem $added
        Add-Step 'the samples are added to it' (-not $problem) $problem
        if ($problem) { throw 'stop' }
    }

    $script:editorProcess = Start-Editor
    Add-Step 'start the editor' $true "process $($script:editorProcess.Id)"
    $waitStart = Get-Date
    $script:nodeId = Wait-Link (Get-MinutesLeft $FirstStartMinutes)
    $waited = '{0:N1} minutes' -f ((Get-Date) - $waitStart).TotalMinutes
    if (-not $script:nodeId) {
        $why = if ($script:editorProcess.HasExited) { "the editor ended with code $($script:editorProcess.ExitCode)" } else { "no pong in $waited" }
        Add-Step 'the editor has Plynth Link loaded' $false $why
        throw 'stop'
    }
    Add-Step 'the editor has Plynth Link loaded' $true "node $($script:nodeId) after $waited"
    Add-MemorySample 'after-start'

    $blueprints = @()
    if ($reusing) {
        $blueprints = @(Get-List (Get-Value $reuse 'blueprints'))
        $script:engineVersion = Get-EditorVersion
        foreach ($blueprint in $blueprints) { $script:sends[($blueprint -split '/')[-1]] = [ordered]@{ blueprint = $blueprint; reused = $true } }
    }
    foreach ($sample in $(if ($reusing) { @() } else { $Samples })) {
        $copy = Copy-Sample $sample
        $built = Invoke-Plynth "$sample-build" @('build', '--project', $copy)
        $problem = Get-AnswerProblem $built
        Add-Step "${sample}: build" (-not $problem) $problem
        if ($problem) { continue }
        Set-TreeLimit $script:editorProcess.Id
        $send = Invoke-Plynth "$sample-send" @('link', 'unreal', 'send', '--project', $copy, '--editor', $script:nodeId)
        $problem = Get-AnswerProblem $send
        $result = Get-Value $send.Answer 'result'
        $blueprint = Get-Value $result 'blueprint'
        if (-not $problem -and -not $blueprint) { $problem = 'the result names no Blueprint' }
        # The answer is the link report: the whole send in elapsed_ms, the editor's part in timing.editor_ms.
        $elapsed = Get-Value $result 'elapsed_ms'
        $editorMs = Get-Value (Get-Value $result 'timing') 'editor_ms'
        Add-Step "${sample}: send" (-not $problem) $(if ($problem) { $problem } else { "$blueprint in $(Format-Seconds $elapsed) s, editor $(Format-Seconds $editorMs) s" })
        if ($problem) { continue }
        if (-not $script:engineVersion) { $script:engineVersion = ([string](Get-Value (Get-Value $result 'target') 'engine_version') -split '-')[0] }
        $script:sends[$sample] = [ordered]@{ blueprint = $blueprint; elapsed_ms = $elapsed; editor_ms = $editorMs; changed_meshes = Get-Value $result 'changed_meshes' }
        $blueprints += $blueprint
    }
    Add-MemorySample 'after-sends'
    if ($blueprints.Count -eq 0) {
        Add-Step 'at least one building reached the editor' $false 'no send gave a Blueprint'
        throw 'stop'
    }
    # Only a run whose every sample reached the editor is kept for the next run.
    if ($PerfProject -and -not $reusing -and $blueprints.Count -eq $Samples.Count) {
        Invoke-PerfProject (@('record', $script:project, $sendKey) + $blueprints) | Out-Null
    }

    $settings = [ordered]@{ blueprints = $blueprints; out = ($out -replace '\\', '/'); count = $Count; seed = $Seed
        warmup_seconds = $WarmupSeconds; measure_seconds = $MeasureSeconds; lights_off = ($LightsOff -eq 'on')
        near_lights = ($NearLights -eq 'on'); clouds_off = ($CloudsOff -eq 'on'); hzb = ($Hzb -eq 'on'); placement = $Placement }
    $settingsFile = Join-Path $script:run 'perf-settings.json'
    [System.IO.File]::WriteAllText($settingsFile, ($settings | ConvertTo-Json -Depth 4), $utf8)
    $folder = $scripts -replace '\\', '/'
    $code = "import sys`nsys.dont_write_bytecode = True`nif '$folder' not in sys.path: sys.path.insert(0, '$folder')`nimport city_500`ncity_500.run('$($settingsFile -replace '\\', '/')')`n"
    $started = Invoke-EditorPython $code
    if (-not $started) { Write-Host '      the level script gave no answer within a minute; waiting for its files' }
    $city = Wait-City $out
    if (-not $city) {
        $why = if ($script:editorProcess.HasExited) { "the editor ended with code $($script:editorProcess.ExitCode)" } else { "no city.json before the $TimeoutMinutes minute limit" }
        Add-Step 'the level script ends without an error' $false $why
        throw 'stop'
    }
    Write-PerfReport $city $out | ForEach-Object { Write-Host $_ }

    if (-not $NoStreaming) {
        if ((Get-Value $city 'saved_level') -ne $true) {
            Add-Step 'the city level is saved for the streaming session' $false 'the level script could not save it'
            throw 'stop'
        }
        $quit = Stop-EditorCleanly 5
        if (-not $quit) { Stop-Tree $script:editorProcess.Id }
        Add-Step 'the first editor session quits before the HLOD build' $quit "exit code $(if ($script:editorProcess.HasExited) { $script:editorProcess.ExitCode } else { 'none' })"
        $hlod = Invoke-HlodBuild (Get-Value $city 'level')
        Add-Step 'World Partition builds the HLODs of the city level' (-not $hlod) $(if ($hlod) { $hlod } else { 'ok' })
        if ($hlod) { throw 'stop' }
        $script:editorProcess = Start-Editor 'editor-stream'
        $script:nodeId = Wait-Link (Get-MinutesLeft $FirstStartMinutes)
        if (-not $script:nodeId) {
            Add-Step 'the second editor session answers' $false 'no pong'
            throw 'stop'
        }
        Add-Step 'the second editor session answers' $true "node $($script:nodeId)"
        $code = "import sys`nsys.dont_write_bytecode = True`nif '$folder' not in sys.path: sys.path.insert(0, '$folder')`nimport city_500`ncity_500.stream('$($settingsFile -replace '\\', '/')')`n"
        $started = Invoke-EditorPython $code
        if (-not $started) { Write-Host '      the streaming script gave no answer within a minute; waiting for its files' }
        $stream = Wait-City $out 'stream.json'
        if (-not $stream) {
            Add-Step 'the streaming session ends without an error' $false 'no stream.json'
            throw 'stop'
        }
        Write-StreamReport $stream $out | ForEach-Object { Write-Host $_ }
    }
} catch {
    if ($_.Exception.Message -ne 'stop') { Add-Step 'the run' $false "stopped: $($_.Exception.Message)" }
} finally {
    if ($script:editorProcess) {
        $quit = $false
        try { $quit = Stop-EditorCleanly 5 } catch { $quit = $false }
        if ($quit) {
            Add-Step 'the editor quits cleanly' $true "exit code $($script:editorProcess.ExitCode)"
        } else {
            if (-not $script:editorProcess.HasExited) { Stop-Tree $script:editorProcess.Id }
            Add-Step 'the editor quits cleanly' $false 'it had to be stopped'
        }
    }
    $failedSteps = Write-Summary
}

if ($failedSteps -gt 0) { exit 1 }
