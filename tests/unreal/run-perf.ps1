param(
    [string]$Build = '',
    [string]$Editor = 'C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe',
    [string]$Config = 'Debug',
    [string]$Plynth = '',
    [string]$Tools = '',
    [string]$Blender = '',
    [string]$Endpoint = '239.0.0.1:6866',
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
# with the copies' own lights hidden, so the cost of Plynth's lights shows on its own. -Placement pcg (the default)
# scatters the copies with a PCG graph on the same grid spots, with Python placement as the fallback; python places
# them from Python only. The project copy gets the PCG plugin. With -PerfProject <folder> the run keeps one project
# there instead of a fresh copy in the run folder, so its derived data and compiled shaders stay between runs: it is
# made on the first run, each run removes only the last run's level, and the buildings sent before are used again
# unless plynth.com, the samples, the Unreal scripts or the send switches changed (perf_project.py) or -Resend is
# given. With -ProjectSettings
# template the project copy gets the renderer settings of Unreal 5.8's own templates (no baked lighting, shader
# model 6, virtual shadow maps); test keeps the test project's, which has shader model 5 only, so no Nanite. The editor runs at below normal priority, and the whole run stops after
# TimeoutMinutes. Every answer, profile and report lands in one run folder, with perf.json and perf.md holding the
# numbers. With -DryRun the level script runs against the stand-in editor of the Python tests instead, and nothing
# else is started. Works in Windows PowerShell 5.1.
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
$Samples = @($Samples | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

# Records one step of the run with its result and a short note, and prints it.
function Add-Step([string]$name, [bool]$passed, [string]$note) {
    $result = if ($passed) { 'pass' } else { 'fail' }
    [void]$script:steps.Add([pscustomobject]@{ Step = $name; Result = $result; Note = $note })
    Write-Host ("{0,-4}  {1}  {2}" -f $result.ToUpper(), $name, $note)
}

# Gives the whole minutes left before the run's time limit, at least one.
function Get-MinutesLeft([int]$most) {
    $left = [int][Math]::Floor(($script:deadline - (Get-Date)).TotalMinutes)
    if ($left -lt 1) { throw "the run went past its limit of $TimeoutMinutes minutes" }
    return [Math]::Min($most, $left)
}

# Finds the notes tools folder: beside the checkout, or beside the main checkout when this is a worktree.
function Find-ToolsFolder {
    $here = Join-Path $repo 'notes\tools'
    if (Test-Path $here) { return $here }
    $common = ''
    try { $common = git -C $repo rev-parse --path-format=absolute --git-common-dir } catch { $common = '' }
    if ($LASTEXITCODE -eq 0 -and $common) {
        $main = Join-Path (Split-Path ($common.Trim() -replace '/', '\')) 'notes\tools'
        if (Test-Path $main) { return $main }
    }
    throw 'The notes tools folder was not found. Give it with -Tools or -RunFolder.'
}

# Finds plynth.com in the build folder.
function Find-Plynth {
    $places = @((Join-Path $Build "app\$Config\plynth.com"), (Join-Path $Build 'app\plynth.com'), (Join-Path $Build 'plynth.com'))
    foreach ($place in $places) {
        if (Test-Path $place) { return (Resolve-Path $place).Path }
    }
    throw "plynth.com was not found in $Build. Build Plynth first or give it with -Plynth."
}

# Makes a folder when it is missing and gives its full path.
function New-Folder([string]$path) {
    New-Item -ItemType Directory -Force $path | Out-Null
    return (Resolve-Path $path).Path
}

# Quotes one command line argument the way Windows programs read it.
function ConvertTo-Argument([string]$text) {
    if ($text -ne '' -and $text -notmatch '[\s"]') { return $text }
    $escaped = $text -replace '(\\*)"', '$1$1\"'
    $escaped = $escaped -replace '(\\+)$', '$1$1'
    return '"' + $escaped + '"'
}

# Gives a list without empty entries, also for a missing value.
function Get-List($value) {
    return @($value | Where-Object { $null -ne $_ })
}

# Reads a value of an object, or gives null when it has no such value.
function Get-Value($object, [string]$name) {
    if ($null -eq $object) { return $null }
    $property = $object.PSObject.Properties[$name]
    if ($property) { return $property.Value }
    return $null
}

# Stops a program and every program it started.
function Stop-Tree([int]$id) {
    $ErrorActionPreference = 'Continue'
    & taskkill.exe /T /F /PID $id *> $null
    $global:LASTEXITCODE = 0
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

# Runs one command of perf_project.py and gives its answer, or throws with its error.
function Invoke-PerfProject([string[]]$arguments) {
    $ErrorActionPreference = 'Continue'
    $text = & $Python -I (Join-Path $PSScriptRoot 'perf_project.py') @arguments 2>&1 | Out-String
    $ErrorActionPreference = 'Stop'
    $line = @($text -split "`r?`n" | Where-Object { $_.Trim().StartsWith('{') }) | Select-Object -Last 1
    $answer = if ($line) { $line | ConvertFrom-Json } else { $null }
    if (-not $answer -or (Get-Value $answer 'ok') -ne $true) {
        $why = if ($answer) { Get-Value $answer 'error' } else { $text.Trim() }
        throw "perf_project.py $($arguments[0]): $why"
    }
    return $answer
}

# Gives the key of this run's sends: plynth.com, the sample projects, the Unreal scripts and the send switches.
function Get-SendKey {
    $pairs = New-Object System.Collections.ArrayList
    foreach ($sample in $Samples) { [void]$pairs.Add(@($sample, (Join-Path $repo "samples\projects\$sample"))) }
    $inputs = [ordered]@{ plynth = $script:plynthExe
        samples = $pairs
        scripts = @((Join-Path $repo 'engines\unreal\plynth_link.py'), (Join-Path $repo 'engines\unreal\plynth_unreal'))
        switches = [ordered]@{ nanite = $Nanite; lods = $Lods; openings = $Openings; far = $Far; far_glass = $FarGlass } }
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
        if ($ProjectSettings -eq 'template') { Set-TemplateRendering $project }
        Enable-ProjectPlugin $project 'PCG'
        return $project
    }
    $project = New-Folder $PerfProject
    if (-not (Test-Path (Join-Path $project 'PlynthLinkTest.uproject'))) {
        Copy-Item -Recurse (Join-Path $sourceProject '*') $project
        if ($ProjectSettings -eq 'template') { Set-TemplateRendering $project }
        Add-Step 'the kept perf project is made' $true $project
    }
    Enable-ProjectPlugin $project 'PCG'
    Invoke-PerfProject @('init', $project, $ProjectSettings) | Out-Null
    $removed = @(Get-List (Get-Value (Invoke-PerfProject @('clear-level', $project)) 'removed'))
    Write-Host "      kept project $project, the last run's level folders removed: $($removed.Count)"
    return $project
}

# Gives the engine version from the editor's Build.version file, for a run that sends nothing.
function Get-EditorVersion {
    $file = Join-Path (Split-Path (Split-Path (Split-Path $Editor))) 'Build\Build.version'
    $version = Read-Json $file
    if (-not $version) { return '' }
    return "$(Get-Value $version 'MajorVersion').$(Get-Value $version 'MinorVersion').$(Get-Value $version 'PatchVersion')"
}

# Turns a plugin on in a project file, unless it is on already.
function Enable-ProjectPlugin([string]$project, [string]$name) {
    $file = Join-Path $project 'PlynthLinkTest.uproject'
    $doc = [System.IO.File]::ReadAllText($file) | ConvertFrom-Json
    $plugins = @(Get-List (Get-Value $doc 'Plugins'))
    if (@($plugins | Where-Object { (Get-Value $_ 'Name') -eq $name -and (Get-Value $_ 'Enabled') -eq $true }).Count -gt 0) { return }
    $plugins = @($plugins | Where-Object { (Get-Value $_ 'Name') -ne $name }) + @([pscustomobject]@{ Name = $name; Enabled = $true })
    $doc | Add-Member -NotePropertyName 'Plugins' -NotePropertyValue $plugins -Force
    [System.IO.File]::WriteAllText($file, ($doc | ConvertTo-Json -Depth 6), $utf8)
}

# Builds one remote execution message of Unreal's Python plugin.
function New-RemoteMessage([string]$type, [string]$dest, $data) {
    $message = [ordered]@{ version = 1; magic = 'ue_py'; type = $type; source = $script:clientId }
    if ($dest) { $message.dest = $dest }
    if ($null -ne $data) { $message.data = $data }
    return $utf8.GetBytes(($message | ConvertTo-Json -Compress -Depth 5))
}

# Opens the multicast socket of the test group, on this PC only.
function Open-RemoteSocket {
    $ip = [System.Net.Sockets.SocketOptionLevel]::IP
    $socket = New-Object System.Net.Sockets.Socket([System.Net.Sockets.AddressFamily]::InterNetwork,
        [System.Net.Sockets.SocketType]::Dgram, [System.Net.Sockets.ProtocolType]::Udp)
    $socket.SetSocketOption([System.Net.Sockets.SocketOptionLevel]::Socket, [System.Net.Sockets.SocketOptionName]::ReuseAddress, $true)
    $socket.Bind((New-Object System.Net.IPEndPoint($script:bindAddress, $script:groupPort)))
    $socket.SetSocketOption($ip, [System.Net.Sockets.SocketOptionName]::AddMembership,
        (New-Object System.Net.Sockets.MulticastOption($script:groupAddress, $script:bindAddress)))
    $socket.SetSocketOption($ip, [System.Net.Sockets.SocketOptionName]::MulticastInterface, $script:bindAddress.GetAddressBytes())
    $socket.SetSocketOption($ip, [System.Net.Sockets.SocketOptionName]::MulticastTimeToLive, 0)
    $socket.SetSocketOption($ip, [System.Net.Sockets.SocketOptionName]::MulticastLoopback, $true)
    $socket.ReceiveTimeout = 1000
    return $socket
}

# Sends one message to the test group.
function Send-Remote($socket, [string]$type, [string]$dest, $data) {
    $bytes = New-RemoteMessage $type $dest $data
    [void]$socket.SendTo($bytes, (New-Object System.Net.IPEndPoint($script:groupAddress, $script:groupPort)))
}

# Says whether a pong comes from the editor this run started, by its project folder.
function Test-OurEditor($data) {
    $root = Get-Value $data 'project_root'
    if ($root) {
        $seen = ($root -replace '\\', '/').TrimEnd('/')
        $expected = ($script:project -replace '\\', '/').TrimEnd('/')
        return $seen -ieq $expected
    }
    return (Get-Value $data 'project_name') -eq 'PlynthLinkTest'
}

# Pings the test group until the editor this run started answers, and gives its node id, or empty on timeout.
function Wait-Pong([int]$minutes) {
    $until = (Get-Date).AddMinutes($minutes)
    $started = Get-Date
    $lastNote = $started
    $buffer = New-Object byte[] 65536
    $socket = Open-RemoteSocket
    try {
        while ((Get-Date) -lt $until) {
            if ($script:editorProcess.HasExited) { return '' }
            Set-TreeLimit $script:editorProcess.Id
            Send-Remote $socket 'ping' '' $null
            $wait = (Get-Date).AddSeconds(5)
            while ((Get-Date) -lt $wait) {
                $count = 0
                try { $count = $socket.Receive($buffer) } catch [System.Net.Sockets.SocketException] { $count = 0 }
                if ($count -le 0) { continue }
                $message = $null
                try { $message = $utf8.GetString($buffer, 0, $count) | ConvertFrom-Json } catch { continue }
                if ((Get-Value $message 'magic') -ne 'ue_py' -or (Get-Value $message 'type') -ne 'pong') { continue }
                if ((Get-Value $message 'dest') -ne $script:clientId) { continue }
                if (Test-OurEditor (Get-Value $message 'data')) { return [string](Get-Value $message 'source') }
            }
            if (((Get-Date) - $lastNote).TotalMinutes -ge 1) {
                $lastNote = Get-Date
                Write-Host ("      waiting for the editor, {0:N0} minutes so far" -f ((Get-Date) - $started).TotalMinutes)
            }
        }
        return ''
    } finally {
        $socket.Close()
    }
}

# Runs Python in the test editor through a remote execution command and gives True when it answered that it
# worked. A command that runs longer than a minute gives False here but goes on in the editor. With $quitting
# the editor may close the connection instead of answering, which counts as worked.
function Invoke-EditorPython([string]$code, [bool]$quitting = $false) {
    if (-not $script:nodeId -or $script:editorProcess.HasExited) { return $false }
    $listener = New-Object System.Net.Sockets.TcpListener([System.Net.IPAddress]::Loopback, 0)
    $listener.Start()
    $socket = Open-RemoteSocket
    $client = $null
    $worked = $false
    try {
        $port = $listener.LocalEndpoint.Port
        Send-Remote $socket 'open_connection' $script:nodeId @{ command_ip = '127.0.0.1'; command_port = $port }
        $accept = $listener.AcceptTcpClientAsync()
        if ($accept.Wait(30000)) {
            $client = $accept.Result
            $stream = $client.GetStream()
            $stream.ReadTimeout = 60000
            $mode = if ($quitting) { 'ExecuteStatement' } else { 'ExecuteFile' }
            $command = @{ command = $code; unattended = $true; exec_mode = $mode }
            $bytes = New-RemoteMessage 'command' $script:nodeId $command
            $stream.Write($bytes, 0, $bytes.Length)
            $buffer = New-Object byte[] 65536
            $text = ''
            try {
                while ($true) {
                    $count = $stream.Read($buffer, 0, $buffer.Length)
                    if ($count -le 0) { break }
                    $text += $utf8.GetString($buffer, 0, $count)
                    $reply = $null
                    try { $reply = $text | ConvertFrom-Json } catch { continue }
                    $worked = (Get-Value (Get-Value $reply 'data') 'success') -eq $true
                    break
                }
            } catch {
                $worked = $false
            }
            if ($quitting) { $worked = $true }
        }
        Send-Remote $socket 'close_connection' $script:nodeId $null
    } finally {
        if ($client) { $client.Close() }
        $socket.Close()
        $listener.Stop()
    }
    return $worked
}

# Asks the editor to quit through a remote execution command, then waits for it to end.
function Stop-EditorCleanly([int]$minutes) {
    if ($script:editorProcess.HasExited) { return $true }
    if (-not $script:nodeId) { return $false }
    [void](Invoke-EditorPython 'import unreal; unreal.SystemLibrary.quit_editor()' $true)
    return $script:editorProcess.WaitForExit($minutes * 60000)
}

# Puts a process and every process below it at below normal priority, and on the run's cores when -Affinity is
# given. The editor starts helper processes of its own, so this is repeated while the run waits for it.
function Set-TreeLimit([int]$id) {
    $ids = @($id)
    $all = @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId -ErrorAction SilentlyContinue)
    for ($i = 0; $i -lt $ids.Count; $i++) {
        foreach ($child in @($all | Where-Object { $_.ParentProcessId -eq $ids[$i] })) { $ids += [int]$child.ProcessId }
    }
    foreach ($one in $ids) {
        try {
            $p = [System.Diagnostics.Process]::GetProcessById($one)
            if ($Affinity -ne 0) { $p.ProcessorAffinity = [IntPtr]$Affinity }
            $p.PriorityClass = 'BelowNormal'
        } catch { }
    }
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

# Starts the editor offscreen on the run's copy of the test project, with Unreal's normal user folders.
function Start-Editor([string]$logName = 'editor') {
    $section = '[/Script/PythonScriptPlugin.PythonScriptPluginSettings]'
    $settings = @('bRemoteExecution=True', "RemoteExecutionMulticastGroupEndpoint=$Endpoint",
        'RemoteExecutionMulticastBindAddress=127.0.0.1', 'RemoteExecutionMulticastTtl=0')
    $ini = '-ini:Engine:' + ((@($settings | ForEach-Object { $section + ':' + $_ })) -join ',')
    # The engine's frame rate smoothing would cap the editor at 62 frames a second whatever t.MaxFPS says.
    $ini += ',[/Script/Engine.Engine]:bSmoothFrameRate=False'
    # An editor without a window never has focus, and with this setting on it stops drawing its viewports.
    $throttle = '-ini:EditorSettings:[/Script/UnrealEd.EditorPerformanceSettings]:bThrottleCPUWhenNotForeground=False'
    $arguments = @((Join-Path $script:project 'PlynthLinkTest.uproject'), '-RenderOffscreen', '-unattended', '-nosplash',
        '-nopause', '-nosound', $ini, $throttle, ('-abslog=' + (Join-Path $script:logs "$logName.log")))
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $Editor
    $info.Arguments = (@($arguments | ForEach-Object { ConvertTo-Argument $_ })) -join ' '
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.WorkingDirectory = $script:run
    # Unreal keeps its shader cache in its normal user folders, so the editor never gets the scratch folders.
    $info.EnvironmentVariables['APPDATA'] = [Environment]::GetFolderPath('ApplicationData')
    $info.EnvironmentVariables['LOCALAPPDATA'] = [Environment]::GetFolderPath('LocalApplicationData')
    $info.EnvironmentVariables['USERPROFILE'] = [Environment]::GetFolderPath('UserProfile')
    foreach ($key in @($info.EnvironmentVariables.Keys)) {
        if ($key -like 'PLYNTH_*' -or $key -like 'BLENDER_*') { $info.EnvironmentVariables.Remove($key) }
    }
    [System.IO.File]::WriteAllText((Join-Path $script:logs "$logName-command.txt"), "$Editor $($info.Arguments)", $utf8)
    $proc = [System.Diagnostics.Process]::Start($info)
    for ($i = 0; $i -lt 10; $i++) { Set-TreeLimit $proc.Id; Start-Sleep -Milliseconds 300 }
    return $proc
}

# Reads a JSON file, or gives null when it is missing or half written.
function Read-Json([string]$path) {
    if (-not (Test-Path $path)) { return $null }
    try { return ([System.IO.File]::ReadAllText($path) | ConvertFrom-Json) } catch { return $null }
}

# Waits for the level script to write its result file, city.json unless another is named, noting the editor's memory
# every few seconds for each stage the script reports. Gives the result, or null when the editor ended or the time ran
# out.
function Wait-City([string]$out, [string]$name = 'city.json') {
    $last = ''
    while ((Get-Date) -lt $script:deadline) {
        $result = Read-Json (Join-Path $out $name)
        if ($result) { return $result }
        if ($script:editorProcess.HasExited) { return $null }
        $progress = Read-Json (Join-Path $out 'progress.json')
        $stage = if ($progress) { [string](Get-Value $progress 'stage') } else { 'starting' }
        if ($stage -ne $last) { Write-Host "      level script: $stage"; $last = $stage }
        Add-MemorySample $stage
        Set-TreeLimit $script:editorProcess.Id
        Start-Sleep -Seconds 3
    }
    return $null
}

# Notes the editor's private and working set memory in megabytes, keeping the largest seen in each stage.
function Add-MemorySample([string]$stage) {
    try {
        $script:editorProcess.Refresh()
        $private = [Math]::Round($script:editorProcess.PrivateMemorySize64 / 1MB, 1)
        $working = [Math]::Round($script:editorProcess.WorkingSet64 / 1MB, 1)
    } catch { return }
    if (-not $script:memory.Contains($stage)) { $script:memory[$stage] = [ordered]@{ private_mb = 0.0; working_set_mb = 0.0; samples = 0 } }
    $entry = $script:memory[$stage]
    $entry['private_mb'] = [Math]::Max($entry['private_mb'], $private)
    $entry['working_set_mb'] = [Math]::Max($entry['working_set_mb'], $working)
    $entry['samples'] = $entry['samples'] + 1
}

# Formats a number for the report with the given decimals, or a dash when there is none.
function Format-Number($value, [int]$decimals = 1) {
    if ($null -eq $value) { return '-' }
    return ([double]$value).ToString("F$decimals", [System.Globalization.CultureInfo]::InvariantCulture)
}

# Formats milliseconds as seconds for the report, or a dash when there are none.
function Format-Seconds($milliseconds) {
    if ($null -eq $milliseconds) { return '-' }
    return Format-Number ([double]$milliseconds / 1000.0) 1
}

# Gives one line about one camera phase of one measure: frame time from the editor's own frames and the profile.
function Get-PhaseLine([string]$name, $phase) {
    if (-not $phase) { return "${name}: not measured" }
    $frames = Get-Value $phase 'frame_ms'
    $csv = Get-Value $phase 'csv'
    $parts = @("${name}: $(Get-Value $phase 'frames') frames, frame $(Format-Number (Get-Value $frames 'avg') 2) ms avg, $(Format-Number (Get-Value $frames 'p95') 2) ms p95, $(Format-Number (Get-Value $phase 'fps') 1) fps")
    if ($csv) {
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

# Writes perf.json and perf.md in the run folder from the level script's result, the sends and the memory notes,
# copies the profiles and memory reports beside them, records the steps and gives the lines of perf.md.
function Write-PerfReport($city, [string]$out) {
    $files = New-Folder (Join-Path $out 'files')
    $measures = Get-Value $city 'measures'
    foreach ($label in 'empty', 'city', 'city_lights_off') {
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
    foreach ($label in 'empty', 'city', 'city_lights_off') {
        $measure = Get-Value $measures $label
        if ($label -eq 'city_lights_off' -and -not $measure) { continue }
        $title = switch ($label) { 'empty' { 'Empty level' } 'city' { "$(Get-Value $city 'placed') buildings" } default { "$(Get-Value $city 'placed') buildings with their $(Get-Value $city 'lights_hidden') lights hidden" } }
        $lines += "## $title"
        foreach ($pair in @(@('fixed', 'fixed camera'), @('fly', 'fly path'))) {
            $phase = Get-Value $measure $pair[0]
            $lines += '- ' + (Get-PhaseLine $pair[1] $phase)
            $gpu = Get-GpuPassLine $pair[1] $phase
            if ($gpu) { $lines += "  - $gpu" }
        }
        if (Get-Value (Get-Value $measure 'fixed') 'profile_gpu') { $lines += '- a ProfileGPU tree of one frame of the fixed camera is in logs/editor.log' }
        if ($label -ne 'city_lights_off') {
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
    $project = Get-Value $city 'project'
    $kept = if ($PerfProject) { "Kept project $PerfProject$(if (@($script:sends.Values | Where-Object { $_.Contains('reused') }).Count -gt 0) { ', buildings of an earlier send used again' } else { ', buildings sent in this run' })." } else { 'Fresh project copy in the run folder.' }
    $lines += $kept
    $lines += "Link switches of the sends: Nanite $Nanite, distance versions $Lods, doors and windows $Openings, far version $Far, far glass $FarGlass. Project renderer settings: $ProjectSettings (baked lighting allowed $(Get-Value $project 'static_lighting'), shader model 6 $(Get-Value $project 'shader_model_6'))."
    $levelCounts = Get-Value $city 'level_counts'
    $lines += "The level holds $(Get-Value $levelCounts 'actors') actors in the editor, with $(Get-Value $levelCounts 'real_openings') real door and window actors in the copies."
    $costs = Get-Value $city 'per_blueprint_cost'
    if ($costs) {
        $lines += ''
        $lines += '## What one copy draws'
        foreach ($path in @(Get-List (Get-Value $city 'blueprints'))) {
            $cost = Get-Value $costs $path
            if (-not $cost) { $lines += "- $(($path -split '/')[-1]): not counted"; continue }
            $lines += "- $(($path -split '/')[-1]): $(Get-Value $cost 'meshes') mesh components ($(Get-Value $cost 'nanite') Nanite, $(Get-Value $cost 'static') static, $(Get-Value $cost 'no_shadow') without shadow, $(Get-Value $cost 'instanced') instanced with $(Get-Value $cost 'instances') instances, $(Get-Value $cost 'still_openings') of them still doors and windows), $(Get-Value $cost 'child_actors') door and window actors with $(Get-Value $cost 'child_meshes') meshes ($(Get-Value $cost 'child_nanite') Nanite), $(Get-Value $cost 'nanite_mesh_assets') of $(Get-Value $cost 'mesh_assets') mesh assets Nanite, $(Get-Value $cost 'lights') lights ($(Get-Value $cost 'shadowed_lights') with shadows, $(Get-Value $cost 'faded_lights') fading out)"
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
        $lines += "- ${title}: $(Get-Value $count 'copies') copies and $(Get-Value $count 'hlod_actors') HLOD actors loaded, $(Get-Value $count 'actors') actors in all; $(Get-Value $count 'near_copies') copies near the watched copy $(Get-Value (Get-Value (Get-Value $stream 'watch') $label) 'watcher') with $(Get-Value $count 'real_openings') real door and window actors"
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
    }
    return $lines
}

# Prints the table of every step and saves it in the run folder, and gives the number of failed steps.
function Write-Summary {
    $lines = @('', 'Unreal perf run', "Run folder: $script:run", '')
    foreach ($step in $script:steps) { $lines += ("{0,-4}  {1}  {2}" -f $step.Result.ToUpper(), $step.Step, $step.Note) }
    $failed = @($script:steps | Where-Object { $_.Result -ne 'pass' }).Count
    $lines += ''
    $lines += "$($script:steps.Count - $failed) of $($script:steps.Count) steps passed."
    $lines | ForEach-Object { Write-Host $_ }
    [System.IO.File]::WriteAllText((Join-Path $script:run 'summary.txt'), (($lines -join "`r`n") + "`r`n"), $utf8)
    [System.IO.File]::WriteAllText((Join-Path $script:run 'summary.json'), (ConvertTo-Json -Depth 4 @($script:steps)), $utf8)
    return $failed
}

$parts = $Endpoint -split ':'
if ($parts.Count -ne 2) { throw "The endpoint $Endpoint is not group:port." }
$script:groupAddress = [System.Net.IPAddress]::Parse($parts[0])
$script:groupPort = [int]$parts[1]
if ($script:groupPort -eq 6766) { throw 'Port 6766 is the Unreal default that everyday editors use. The test editor needs its own port.' }
$script:bindAddress = [System.Net.IPAddress]::Loopback
$script:clientId = [guid]::NewGuid().ToString()
$script:nodeId = ''
$script:editorProcess = $null
$script:memory = [ordered]@{}
$script:sends = [ordered]@{}
$script:engineVersion = ''

if (-not $DryRun) {
    if (-not $Build -and -not $Plynth) { throw 'Give the build folder with -Build, or plynth.com with -Plynth.' }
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
        PLYNTH_UNREAL_MULTICAST = $Endpoint
        PLYNTH_UNREAL_SCRIPTS = $scripts
    }
    if ($Blender) { $script:plynthEnv['PLYNTH_BLENDER'] = (Resolve-Path $Blender).Path }
    Write-Host "Plynth: $script:plynthExe"
    Write-Host "Editor: $Editor on $Endpoint"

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
    $script:nodeId = Wait-Pong (Get-MinutesLeft $FirstStartMinutes)
    $waited = '{0:N1} minutes' -f ((Get-Date) - $waitStart).TotalMinutes
    if (-not $script:nodeId) {
        $why = if ($script:editorProcess.HasExited) { "the editor ended with code $($script:editorProcess.ExitCode)" } else { "no pong in $waited" }
        Add-Step 'the editor answers on the test group' $false $why
        throw 'stop'
    }
    Add-Step 'the editor answers on the test group' $true "node $($script:nodeId) after $waited"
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
        warmup_seconds = $WarmupSeconds; measure_seconds = $MeasureSeconds; lights_off = ($LightsOff -eq 'on'); placement = $Placement }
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
        $script:nodeId = Wait-Pong (Get-MinutesLeft $FirstStartMinutes)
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
