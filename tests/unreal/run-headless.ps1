param(
    [Parameter(Mandatory)][string]$Build,
    [string]$Editor = '',
    [string]$Engine = '',
    [string]$Config = 'Debug',
    [string]$Plynth = '',
    [string]$Tools = '',
    [string]$Blender = '',
    [string]$Endpoint = '239.0.0.1:6866',
    [int]$Affinity = 0,
    [string[]]$Samples = @('house', 'apartment', 'modern-villa'),
    [string]$ChangeSample = 'house',
    [string]$NightSample = 'modern-villa',
    [int]$FirstStartMinutes = 90,
    [int]$StepMinutes = 40,
    [switch]$LookOnly,
    [switch]$InteriorLayers,
    [switch]$PackedLevel,
    [switch]$FarProxy,
    [switch]$NightInteriors,
    [switch]$LeafGlass,
    [switch]$SaveLook,
    [switch]$LampLab,
    [ValidateSet('test', 'template')][string]$ProjectSettings = 'test'
)

# Runs the Unreal Engine link against a real Unreal Editor with no window: a copy of the test project, every
# sample project sent with the self check, a second send after a plan change that also swaps the engine's own
# material onto one wall slot and checks it is kept, night pictures of the villa with its glowing light strips,
# Pack with materials off, and last the starter level with its own picture. With -LampLab the lamp lab sample is
# added, its lamps get their bulb slots, and it is checked at night lamp by lamp (plynth_lamp_lab.py). With
# -ProjectSettings template the project copy gets the renderer settings of Unreal's own templates (no baked lighting,
# shader model 6, virtual shadow maps), so
# Nanite draws; test keeps the test project's, which has shader model 5 only. The editor is -Editor, else the Unreal
# Engine 5 that -Engine names (a version such as 5.9 or an install folder), else the newest one installed. Every answer,
# report and screenshot lands in one run folder. Works in Windows PowerShell 5.1.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$sourceProject = Join-Path $repo 'engines\unreal\tests\PlynthLinkTest'
$utf8 = New-Object System.Text.UTF8Encoding($false)
$script:steps = New-Object System.Collections.ArrayList
$script:answerCount = 0
. (Join-Path $PSScriptRoot 'template-rendering.ps1')
. (Join-Path $PSScriptRoot 'find-engine.ps1')
$Samples = @($Samples | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
# With -LampLab the lamp lab sample is sent too, and checked at night (issue 296).
if ($LampLab -and $Samples -notcontains 'lamp-lab') { $Samples += 'lamp-lab' }

# Records one step of the run with its result and a short note, and prints it.
function Add-Step([string]$name, [bool]$passed, [string]$note) {
    $result = if ($passed) { 'pass' } else { 'fail' }
    [void]$script:steps.Add([pscustomobject]@{ Step = $name; Result = $result; Note = $note })
    Write-Host ("{0,-4}  {1}  {2}" -f $result.ToUpper(), $name, $note)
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
    throw 'The notes tools folder was not found. Give it with -Tools.'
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

# Stops a program and every program it started.
function Stop-Tree([int]$id) {
    $ErrorActionPreference = 'Continue'
    & taskkill.exe /T /F /PID $id *> $null
    $global:LASTEXITCODE = 0
}

# Runs one plynth command with the scratch folders, saves its answer in the run folder and gives it back.
function Invoke-Plynth([string]$name, [string[]]$arguments, [int]$minutes = $StepMinutes) {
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
    return [pscustomobject]@{ Name = $stem; Exit = $code; TimedOut = $timedOut; Answer = $answer; File = $file }
}

# Says in a few words why a plynth answer is not ok.
function Get-AnswerProblem($call) {
    if ($call.TimedOut) { return "no answer after $StepMinutes minutes" }
    if ($null -eq $call.Answer) { return "no JSON answer, exit code $($call.Exit)" }
    if ((Get-Value $call.Answer 'ok') -eq $true) { return '' }
    $problem = Get-Value $call.Answer 'error'
    if ($problem) { return "$(Get-Value $problem 'code'): $(Get-Value $problem 'message')" }
    return "not ok, exit code $($call.Exit)"
}

# Reads a value of an object, or gives null when it has no such value.
function Get-Value($object, [string]$name) {
    if ($null -eq $object) { return $null }
    $property = $object.PSObject.Properties[$name]
    if ($property) { return $property.Value }
    return $null
}

# Copies the link's own report, job, result and editor log of one project into the run folder.
function Save-LinkFiles([string]$project, [string]$stem) {
    $folder = Join-Path $project 'build\links\unreal'
    if (-not (Test-Path $folder)) { return }
    $target = New-Folder (Join-Path $script:answers "$stem-link")
    Get-ChildItem -File $folder | Where-Object { $_.Extension -in '.json', '.log', '.txt' } | Copy-Item -Destination $target
}

# Checks the answer of one send with the self check and gives pass or fail with a note.
function Test-Send($call, [string]$shot) {
    $problem = Get-AnswerProblem $call
    if ($problem) { return @{ Passed = $false; Note = $problem } }
    $result = Get-Value $call.Answer 'result'
    if (Get-Value $result 'skipped') { return @{ Passed = $false; Note = "skipped: $(Get-Value $result 'skipped_reason')" } }
    $checks = @(Get-List (Get-Value $result 'checks'))
    $failed = @($checks | Where-Object { $_.status -eq 'fail' })
    $warned = @($checks | Where-Object { $_.status -eq 'warning' })
    $actors = @(Get-List (Get-Value $result 'actors'))
    $notes = @("$($checks.Count) checks, $($warned.Count) warnings, $($failed.Count) failed", "$($actors.Count) actors")
    foreach ($check in $failed) { $notes += "$($check.id) failed: $($check.message)" }
    $hasShot = Test-Path $shot
    if (-not $hasShot) { $notes += 'no screenshot' }
    $passed = $checks.Count -gt 0 -and $failed.Count -eq 0 -and $hasShot
    return @{ Passed = $passed; Note = ($notes -join '; ') }
}

# Copies a sample project into the run folder, with a new project name when one is given.
function Copy-Sample([string]$sample, [string]$folderName, [string]$newName = '', [string]$starter = 'off') {
    $source = Join-Path $repo "samples\projects\$sample"
    if (-not (Test-Path $source)) { throw "There is no sample project $sample." }
    $target = Join-Path $script:samplesFolder $folderName
    Copy-Item -Recurse $source $target
    if ($newName) {
        # Each copy needs its own name, so its building gets its own folder in the Unreal project.
        $file = Join-Path $target 'project.json'
        $text = [System.IO.File]::ReadAllText($file)
        $pattern = New-Object System.Text.RegularExpressions.Regex('(?m)^(\s*"name"\s*:\s*)"[^"]*"')
        $text = $pattern.Replace($text, '$1"' + $newName + '"', 1)
        [System.IO.File]::WriteAllText($file, $text, $utf8)
    }
    # The starter level opens its own level on the first send, so the lit test level would no longer be shown.
    $set = Invoke-Plynth "$folderName-starter-$starter" @('link', 'unreal', 'set', '--starter-level', $starter, '--project', $target) 5
    $problem = Get-AnswerProblem $set
    if ($problem) { Add-Step "${folderName}: link unreal set --starter-level $starter" $false $problem }
    return (Resolve-Path $target).Path
}

# Builds one project copy and records the step.
function Invoke-Build([string]$label, [string]$project) {
    $call = Invoke-Plynth "$label-build" @('build', '--project', $project)
    $problem = Get-AnswerProblem $call
    Add-Step "${label}: build" (-not $problem) $problem
    return $call
}

# Sends one project copy to the test editor with the self check and a screenshot, and records the step. Every
# sample lands at the origin, so the other buildings are moved out of sight first and this one's actors, when
# an earlier send placed them, back to the origin.
function Invoke-Send([string]$label, [string]$project, [string[]]$extra = @()) {
    Set-TreeLimit $script:editorProcess.Id
    $shot = Join-Path $script:shots "$label.png"
    $keep = if ($script:buildingTags.ContainsKey($project)) { $script:buildingTags[$project] } else { '' }
    $parked = Invoke-EditorPython ($script:parkCode -replace 'KEEP_TAG', $keep)
    if (-not $parked) { Write-Host '      the other buildings could not be moved out of sight' }
    $call = Invoke-Plynth "$label-send" (@('link', 'unreal', 'send', '--project', $project, '--editor', $script:nodeId, '--self-check', '--screenshot', $shot) + $extra)
    Save-LinkFiles $project $call.Name
    $job = Join-Path $project 'build/links/unreal/unreal_job.json'
    if (Test-Path $job) {
        $tag = Get-Value (Get-Value ([System.IO.File]::ReadAllText($job) | ConvertFrom-Json) 'level') 'tag'
        if ($tag) { $script:buildingTags[$project] = $tag }
    }
    $check = Test-Send $call $shot
    Add-Step "${label}: send with the self check" $check.Passed $check.Note
    return $call
}

# Gives the assets of a send that are still there after it, of the kinds named.
function Get-Assets($call, [string[]]$kinds) {
    $assets = Get-List (Get-Value (Get-Value $call.Answer 'result') 'assets')
    return @($assets | Where-Object { $_.action -ne 'removed' -and $kinds -contains $_.kind })
}

# Gives the actors of a send that are still in the level after it.
function Get-Actors($call) {
    $actors = Get-List (Get-Value (Get-Value $call.Answer 'result') 'actors')
    return @($actors | Where-Object { $_.action -ne 'removed' })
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

# Says whether a pong comes from the editor this run started, by its project folder or name.
function Test-OurEditor($data) {
    $root = Get-Value $data 'project_root'
    if ($root) {
        $seen = ($root -replace '\\', '/').TrimEnd('/')
        $expected = ($script:project -replace '\\', '/').TrimEnd('/')
        return ($seen -ieq $expected) -or $seen.EndsWith("$stamp/PlynthLinkTest", [System.StringComparison]::OrdinalIgnoreCase)
    }
    return (Get-Value $data 'project_name') -eq 'PlynthLinkTest'
}

# Pings the test group until the editor this run started answers, and gives its node id, or empty on timeout.
function Wait-Pong([int]$minutes) {
    $deadline = (Get-Date).AddMinutes($minutes)
    $started = Get-Date
    $lastNote = $started
    $buffer = New-Object byte[] 65536
    $socket = Open-RemoteSocket
    try {
        while ((Get-Date) -lt $deadline) {
            if ($script:editorProcess.HasExited) { return '' }
            Set-TreeLimit $script:editorProcess.Id
            Send-Remote $socket 'ping' '' $null
            $until = (Get-Date).AddSeconds(5)
            while ((Get-Date) -lt $until) {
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

# Runs Python in the test editor through a remote execution command and gives True when it worked. With
# $quitting the editor may close the connection instead of answering, which counts as worked.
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

# Pins a process and every process below it to the run's cores at below normal priority. The editor starts helper
# processes of its own, so this is repeated while the run waits for it and after each step that talks to it.
function Set-TreeLimit([int]$id) {
    if ($Affinity -eq 0) { return }
    $ids = @($id)
    $all = @(Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId -ErrorAction SilentlyContinue)
    for ($i = 0; $i -lt $ids.Count; $i++) {
        foreach ($child in @($all | Where-Object { $_.ParentProcessId -eq $ids[$i] })) { $ids += [int]$child.ProcessId }
    }
    foreach ($one in $ids) {
        try {
            $p = [System.Diagnostics.Process]::GetProcessById($one)
            $p.ProcessorAffinity = [IntPtr]$Affinity
            $p.PriorityClass = 'BelowNormal'
        } catch { }
    }
}

# Starts the editor offscreen on the run's copy of the test project, with Unreal's normal user folders.
function Start-Editor {
    $section = '[/Script/PythonScriptPlugin.PythonScriptPluginSettings]'
    $settings = @('bRemoteExecution=True', "RemoteExecutionMulticastGroupEndpoint=$Endpoint",
        'RemoteExecutionMulticastBindAddress=127.0.0.1', 'RemoteExecutionMulticastTtl=0')
    $ini = '-ini:Engine:' + ((@($settings | ForEach-Object { $section + ':' + $_ })) -join ',')
    $arguments = @((Join-Path $script:project 'PlynthLinkTest.uproject'), '-RenderOffscreen', '-unattended', '-nosplash',
        '-nopause', '-nosound', $ini, ('-abslog=' + (Join-Path $script:logs 'editor.log')))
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
    [System.IO.File]::WriteAllText((Join-Path $script:logs 'editor-command.txt'), "$Editor $($info.Arguments)", $utf8)
    $proc = [System.Diagnostics.Process]::Start($info)
    for ($i = 0; $i -lt 10; $i++) { Set-TreeLimit $proc.Id; Start-Sleep -Milliseconds 300 }
    return $proc
}

# At night the strips and lit windows burn out to white, but lights that wash the walls make far more: the 0.6.0 run
# with real lumens had 15 percent of the night street picture white, the fake interiors night picture 1 percent.
$script:NightWhiteLimit = 4.0

# Measures a night picture. The sky (top fifth) must be dark, which a daylight picture never is, and the picture
# as a whole must be neither black nor washed out, with few pixels burnt out to white. The close picture, whose top
# is the soffit and not the sky, is read without the sky test. The strips are checked on their own by Measure-StripReading,
# because in this wide view they are only a few pixels.
function Measure-NightPicture([string]$path, [bool]$withSky = $true) {
    if (-not (Test-Path $path)) { return @{ Passed = $false; Note = "no picture at $path" } }
    Add-Type -AssemblyName System.Drawing
    $bitmap = New-Object System.Drawing.Bitmap $path
    try {
        $skyEnd = [int]($bitmap.Height * 0.2)
        $sum = 0.0
        $count = 0
        $skySum = 0.0
        $skyCount = 0
        $white = 0
        for ($y = 0; $y -lt $bitmap.Height; $y += 2) {
            for ($x = 0; $x -lt $bitmap.Width; $x += 2) {
                $pixel = $bitmap.GetPixel($x, $y)
                $value = 0.2126 * $pixel.R + 0.7152 * $pixel.G + 0.0722 * $pixel.B
                $sum += $value
                $count++
                if ($y -lt $skyEnd) { $skySum += $value; $skyCount++ }
                if ($value -ge 250) { $white++ }
            }
        }
        $mean = $sum / [Math]::Max(1, $count)
        $sky = $skySum / [Math]::Max(1, $skyCount)
        $whitePercent = 100.0 * $white / [Math]::Max(1, $count)
        $skyDark = (-not $withSky) -or $sky -le 30
        $passed = $skyDark -and $mean -ge 6 -and $mean -le 120 -and $whitePercent -le $script:NightWhiteLimit
        return @{ Passed = $passed; Note = ('sky brightness {0:N1} (at most 30), mean {1:N1}, white {2:N2}% (at most {3})' -f $sky, $mean, $whitePercent, $script:NightWhiteLimit) }
    } finally { $bitmap.Dispose() }
}

# The lit windows of the fake interiors night picture must glow warm and stay under white. Lit pixels are those at
# 120 or more on a dark night that the building's night light made at least NightWindowGain brighter than the unlit
# picture of the same view (night_picture's <name>-unlit.png: its lights off, NightAmount 0), so moonlit trims and
# walls, the same in both, do not count; at most NightWindowWhiteLimit percent of them may be near white (every
# channel at 235 or more) and their red must be at least NightWindowWarmth above their blue. In an earlier run before
# the warm glow 17 percent were near white and red was 25 above blue. The night pictures from NightWindowDistances
# metres show the building as it draws there: room lights (50 m), the far glass twin (120 m) and the far version (300 m).
$script:NightWindowWhiteLimit = 8.0
$script:NightWindowWarmth = 40.0
$script:NightWindowGain = 24.0
$script:NightWindowDistances = @(50, 120, 300)

function Measure-NightWindows([string]$path) {
    if (-not (Test-Path $path)) { return @{ Passed = $false; Note = "no picture at $path" } }
    $unlitPath = $path.Substring(0, $path.Length - 4) + '-unlit.png'
    if (-not (Test-Path $unlitPath)) { return @{ Passed = $false; Note = "no unlit picture at $unlitPath" } }
    Add-Type -AssemblyName System.Drawing
    $bitmap = New-Object System.Drawing.Bitmap $path
    $unlit = New-Object System.Drawing.Bitmap $unlitPath
    try {
        $lit = 0; $white = 0; $red = 0.0; $blue = 0.0; $glow = 0.0
        for ($y = 0; $y -lt $bitmap.Height; $y += 2) {
            for ($x = 0; $x -lt $bitmap.Width; $x += 2) {
                $pixel = $bitmap.GetPixel($x, $y)
                $bright = 0.2126 * $pixel.R + 0.7152 * $pixel.G + 0.0722 * $pixel.B
                if ($bright -lt 120) { continue }
                $before = $unlit.GetPixel($x, $y)
                $gain = $bright - (0.2126 * $before.R + 0.7152 * $before.G + 0.0722 * $before.B)
                if ($gain -lt $script:NightWindowGain) { continue }
                $lit++
                $glow += $gain
                $red += $pixel.R; $blue += $pixel.B
                if ([Math]::Min($pixel.R, [Math]::Min($pixel.G, $pixel.B)) -ge 235) { $white++ }
            }
        }
        if ($lit -eq 0) { return @{ Passed = $false; Note = 'no lit window in the picture' } }
        $whitePercent = 100.0 * $white / $lit
        $warmth = ($red - $blue) / $lit
        $passed = $whitePercent -le $script:NightWindowWhiteLimit -and $warmth -ge $script:NightWindowWarmth
        return @{ Passed = $passed; Lit = $lit; Glow = $glow; Note = ('{0} lit samples, {1:N1}% near white (at most {2}), red {3:N1} above blue (at least {4})' -f $lit, $whitePercent, $script:NightWindowWhiteLimit, $warmth, $script:NightWindowWarmth) }
    } finally { $bitmap.Dispose(); $unlit.Dispose() }
}

# The room switch (0.6.0): with the lights of one room turned off by SetRoomLights, that room's windows go dark and the
# other rooms stay lit, near by, where the room lights fade and on the far glass twin: the lit samples of each view must
# fall to at most RoomOffShare of what they were and stay at least RoomOffKept of it. The far version is not switched
# room by room; it dims as a whole by the share of the rooms with lights that are off, so its glow (the brightness the
# night adds, summed) must fall to at most RoomOffDim of what it was and stay at least RoomOffKept of it.
$script:RoomOffShare = 0.9
$script:RoomOffKept = 0.2
$script:RoomOffDim = 0.97

function Measure-RoomOff([string]$before, [string]$after, [bool]$dims = $false) {
    $lit = Measure-NightWindows $before
    $off = Measure-NightWindows $after
    if (-not $lit.ContainsKey('Lit') -or -not $off.ContainsKey('Lit')) { return @{ Passed = $false; Note = "lit: $($lit.Note); room off: $($off.Note)" } }
    if ($dims) {
        $passed = $off.Glow -le $lit.Glow * $script:RoomOffDim -and $off.Glow -ge $lit.Glow * $script:RoomOffKept
        return @{ Passed = $passed; Note = ('glow {0:N0} with every room on, {1:N0} with one room off (from {2:N0} to {3:N0}); {4} and {5} lit samples' -f $lit.Glow, $off.Glow, ($lit.Glow * $script:RoomOffKept), ($lit.Glow * $script:RoomOffDim), $lit.Lit, $off.Lit) }
    }
    $passed = $off.Lit -le $lit.Lit * $script:RoomOffShare -and $off.Lit -ge $lit.Lit * $script:RoomOffKept
    return @{ Passed = $passed; Note = ('{0} lit samples with every room on, {1} with one room off (from {2:N0} to {3:N0})' -f $lit.Lit, $off.Lit, ($lit.Lit * $script:RoomOffKept), ($lit.Lit * $script:RoomOffShare)) }
}

# A lived-in night street shows warm lamp light: rooms behind the windows and the washes of downlights and soffits.
# At least WarmLightLimit percent of the close night picture must be lit and warm (red 120 or more and at least 40
# above blue). The 0.6.0 run with lamps at half a percent at night scored 0.05 percent.
$script:WarmLightLimit = 3.0

function Measure-WarmLight([string]$path) {
    if (-not (Test-Path $path)) { return @{ Passed = $false; Note = "no picture at $path" } }
    Add-Type -AssemblyName System.Drawing
    $bitmap = New-Object System.Drawing.Bitmap $path
    try {
        $count = 0; $warm = 0
        for ($y = 0; $y -lt $bitmap.Height; $y += 2) {
            for ($x = 0; $x -lt $bitmap.Width; $x += 2) {
                $pixel = $bitmap.GetPixel($x, $y)
                $count++
                if ($pixel.R -ge 120 -and ($pixel.R - $pixel.B) -ge 40) { $warm++ }
            }
        }
        $percent = 100.0 * $warm / [Math]::Max(1, $count)
        return @{ Passed = ($percent -ge $script:WarmLightLimit); Note = ('{0:N2}% of the picture lit and warm (at least {1})' -f $percent, $script:WarmLightLimit) }
    } finally { $bitmap.Dispose() }
}

# Reads the strip reading the night capture wrote beside the picture. The camera was aimed at a light strip with
# nothing else drawn, so the glowing samples and the peak are the strip's own emissive output: at least 8 of the
# samples at 200 or more and a peak of at least 200.
function Measure-StripReading([string]$path) {
    if (-not (Test-Path $path)) { return @{ Passed = $false; Note = "no strip reading at $path" } }
    $reading = Get-Content -Raw $path | ConvertFrom-Json
    if (-not $reading.found) { return @{ Passed = $false; Note = 'the building has no light strip actor in the level' } }
    $passed = $reading.bright -ge 8 -and $reading.peak -ge 200
    return @{ Passed = $passed; Note = ('strip {0} aimed at {5}: {1} of {2} samples glowing, peak {3:N0}, mean {4:N1}' -f $reading.actor, $reading.bright, $reading.samples, $reading.peak, $reading.mean, $reading.aim) }
}

# Measures a daylight picture of the starter level. It must be lit: a mean brightness of at least 60 of 255, where
# the old unlit level scored 28. It must show ground: the bottom fifth of the picture must be bright enough
# and far from the dark blue the empty level shows in every corner.
function Measure-DayPicture([string]$path) {
    if (-not (Test-Path $path)) { return @{ Passed = $false; Note = "no picture at $path" } }
    Add-Type -AssemblyName System.Drawing
    $bitmap = New-Object System.Drawing.Bitmap $path
    try {
        $sum = 0.0; $count = 0
        $groundSum = 0.0; $groundCount = 0
        $groundR = 0.0; $groundG = 0.0; $groundB = 0.0
        $groundStart = [int]($bitmap.Height * 0.8)
        for ($y = 0; $y -lt $bitmap.Height; $y += 4) {
            for ($x = 0; $x -lt $bitmap.Width; $x += 4) {
                $pixel = $bitmap.GetPixel($x, $y)
                $light = 0.2126 * $pixel.R + 0.7152 * $pixel.G + 0.0722 * $pixel.B
                $sum += $light
                $count++
                if ($y -ge $groundStart) {
                    $groundSum += $light; $groundCount++
                    $groundR += $pixel.R; $groundG += $pixel.G; $groundB += $pixel.B
                }
            }
        }
        $mean = $sum / [Math]::Max(1, $count)
        $n = [Math]::Max(1, $groundCount)
        $ground = $groundSum / $n
        $away = [Math]::Sqrt([Math]::Pow($groundR / $n - 4, 2) + [Math]::Pow($groundG / $n - 20, 2) + [Math]::Pow($groundB / $n - 57, 2))
        $lit = $mean -ge 60
        $hasGround = $ground -ge 40 -and $away -ge 60
        return @{ Passed = ($lit -and $hasGround); Note = ('mean brightness {0:N1} (at least 60), lower fifth brightness {1:N1} (at least 40), {2:N0} away from the empty level blue (at least 60)' -f $mean, $ground, $away) }
    } finally { $bitmap.Dispose() }
}

# The part of a street picture the look check reads, as left, top, right and bottom fractions, by sample: the
# building's front without the sky, whose clouds change from run to run.
$script:lookBoxes = @{ 'house' = @(0.32, 0.25, 0.68, 0.78); 'modern-villa' = @(0.17, 0.25, 0.79, 0.85) }
$script:lookDefaultBox = @(0.25, 0.25, 0.75, 0.80)
# The look check fails when the cells differ from the reference by more than this on average, or when one cell in
# ten differs by more than LookWorstLimit. The references are the mean of two good runs, which differ by up to 18
# on average where Lumen settles the shaded walls differently; the engine's grid material on the trims, opaque
# glass or dark metallic brick differ by about 70 or more.
$script:LookMeanLimit = 30.0
$script:LookWorstLimit = 60.0

# Returns the mean colour of each cell of a 8 by 6 grid over the box of a picture, as a list of [r, g, b].
function Get-LookCells([string]$path, $box) {
    Add-Type -AssemblyName System.Drawing
    $bitmap = New-Object System.Drawing.Bitmap $path
    try {
        $cells = New-Object System.Collections.ArrayList
        $left = [int]($box[0] * $bitmap.Width); $top = [int]($box[1] * $bitmap.Height)
        $right = [int]($box[2] * $bitmap.Width); $bottom = [int]($box[3] * $bitmap.Height)
        for ($row = 0; $row -lt 6; $row++) {
            for ($col = 0; $col -lt 8; $col++) {
                $x0 = $left + [int](($right - $left) * $col / 8); $x1 = $left + [int](($right - $left) * ($col + 1) / 8)
                $y0 = $top + [int](($bottom - $top) * $row / 6); $y1 = $top + [int](($bottom - $top) * ($row + 1) / 6)
                $r = 0.0; $g = 0.0; $b = 0.0; $n = 0
                for ($y = $y0; $y -lt $y1; $y += 4) {
                    for ($x = $x0; $x -lt $x1; $x += 4) {
                        $pixel = $bitmap.GetPixel($x, $y)
                        $r += $pixel.R; $g += $pixel.G; $b += $pixel.B; $n++
                    }
                }
                $n = [Math]::Max(1, $n)
                [void]$cells.Add(@([Math]::Round($r / $n, 1), [Math]::Round($g / $n, 1), [Math]::Round($b / $n, 1)))
            }
        }
        return ,$cells
    } finally { $bitmap.Dispose() }
}

# Saves the look of a street picture as the reference of its sample: the box and the colour of each cell.
function Save-LookReference([string]$picture, [string]$reference) {
    if (-not (Test-Path $picture)) { return @{ Passed = $false; Note = "no picture at $picture" } }
    $sample = [System.IO.Path]::GetFileNameWithoutExtension($reference) -replace '-street$', ''
    $box = if ($script:lookBoxes.ContainsKey($sample)) { $script:lookBoxes[$sample] } else { $script:lookDefaultBox }
    $cells = Get-LookCells $picture $box
    $json = ConvertTo-Json -Depth 4 -Compress ([ordered]@{ sample = $sample; box = $box; cells = $cells })
    New-Folder (Split-Path $reference) | Out-Null
    [System.IO.File]::WriteAllText($reference, $json + "`n", $utf8)
    return @{ Passed = $true; Note = $reference }
}

# Compares a street picture with the stored reference of its sample, cell by cell. It fails when textures are
# missing (the engine's grid or a default texture shows), glass is opaque or surfaces are far too dark or light.
function Measure-Look([string]$picture, [string]$reference) {
    if (-not (Test-Path $picture)) { return @{ Passed = $false; Note = "no picture at $picture" } }
    $stored = [System.IO.File]::ReadAllText($reference) | ConvertFrom-Json
    $cells = Get-LookCells $picture @($stored.box)
    $distances = @()
    for ($i = 0; $i -lt $cells.Count; $i++) {
        $want = @($stored.cells)[$i]; $got = $cells[$i]
        $distances += [Math]::Sqrt([Math]::Pow($got[0] - $want[0], 2) + [Math]::Pow($got[1] - $want[1], 2) + [Math]::Pow($got[2] - $want[2], 2))
    }
    $sorted = @($distances | Sort-Object)
    $mean = ($distances | Measure-Object -Average).Average
    $worst = $sorted[[int][Math]::Floor($sorted.Count * 0.9)]
    $passed = $mean -le $script:LookMeanLimit -and $worst -le $script:LookWorstLimit
    return @{ Passed = $passed; Note = ('colour distance {0:N1} on average (at most {1}), {2:N1} at the worst tenth (at most {3})' -f $mean, $script:LookMeanLimit, $worst, $script:LookWorstLimit) }
}

# The glare check fails when the building's own lights wash out its front by day: the brightest tenth of the look box
# of the street picture with the lights on may be at most GlareTopLimit brighter than the same box with them off, and
# at most GlareClipLimit percent more of its pixels may burn out to white. In the 0.6.0 run with real lumens beside a
# 12 lux sun the modern villa scored 19.4 brighter and 7.0 percent more white; a run without glare differs by about 1.
$script:GlareTopLimit = 8.0
$script:GlareClipLimit = 1.0

# Returns the brightness of the brightest tenth of a box of a picture and the percent of it burnt out to white.
function Get-Highlights([string]$path, $box) {
    Add-Type -AssemblyName System.Drawing
    $bitmap = New-Object System.Drawing.Bitmap $path
    try {
        $values = New-Object System.Collections.Generic.List[double]
        $left = [int]($box[0] * $bitmap.Width); $top = [int]($box[1] * $bitmap.Height)
        $right = [int]($box[2] * $bitmap.Width); $bottom = [int]($box[3] * $bitmap.Height)
        for ($y = $top; $y -lt $bottom; $y += 2) {
            for ($x = $left; $x -lt $right; $x += 2) {
                $pixel = $bitmap.GetPixel($x, $y)
                $values.Add(0.2126 * $pixel.R + 0.7152 * $pixel.G + 0.0722 * $pixel.B)
            }
        }
        $values.Sort()
        $n = [Math]::Max(1, $values.Count)
        $start = [int][Math]::Floor($n * 0.9)
        $sum = 0.0; $white = 0
        for ($i = $start; $i -lt $values.Count; $i++) { $sum += $values[$i] }
        foreach ($value in $values) { if ($value -ge 250) { $white++ } }
        return @{ Top = $sum / [Math]::Max(1, $values.Count - $start); White = 100.0 * $white / $n }
    } finally { $bitmap.Dispose() }
}

# Compares a street picture with the building's lights on against the same view with them off (see the limits above).
function Measure-Glare([string]$lit, [string]$off, [string]$sample) {
    if (-not (Test-Path $lit)) { return @{ Passed = $false; Note = "no picture at $lit" } }
    if (-not (Test-Path $off)) { return @{ Passed = $false; Note = "no picture at $off" } }
    $box = if ($script:lookBoxes.ContainsKey($sample)) { $script:lookBoxes[$sample] } else { $script:lookDefaultBox }
    $on = Get-Highlights $lit $box
    $without = Get-Highlights $off $box
    $top = $on.Top - $without.Top
    $white = $on.White - $without.White
    $passed = $top -le $script:GlareTopLimit -and $white -le $script:GlareClipLimit
    return @{ Passed = $passed; Note = ('brightest tenth {0:N1} with the lights on, {1:N1} off ({2:N1} more, at most {3}); white {4:N2}% on, {5:N2}% off ({6:N2} more, at most {7})' -f $on.Top, $without.Top, $top, $script:GlareTopLimit, $on.White, $without.White, $white, $script:GlareClipLimit) }
}

# Plays a sent sample in the editor with its real doors kept near (0.6.0): the still leaves hide and the building's
# glass hides their panes, a door opens and turns, the building stays near while it is open, and once it is shut and the
# building far the real doors go, the still leaves show and the panes show again, so the glass is never doubled or
# missing. Each check is read from the report the editor writes and recorded as a step. Without a building to play (its
# send failed or gave no tag) one failed step says so.
function Invoke-LeafGlass([string]$label, [string]$project, $sent) {
    $tag = $script:buildingTags[$project]
    $problem = if ($sent) { Get-AnswerProblem $sent } else { 'no send' }
    if ($problem -or -not $tag) {
        Add-Step "${label}: the play session ran every step" $false "no building to play: $(if ($problem) { $problem } else { 'the send gave no tag' })"
        return
    }
    $report = Join-Path $script:run "$label.json"
    $calls = @("plynth_test_level.leaf_glass_start(r'$tag', r'$report')", 'plynth_test_level.leaf_glass_near()',
        'plynth_test_level.leaf_glass_near()', 'plynth_test_level.leaf_glass_far_while_open()',
        'plynth_test_level.leaf_glass_still_open()', 'plynth_test_level.leaf_glass_end()')
    $ran = $true
    foreach ($call in $calls) {
        $ran = (Invoke-EditorPython "import plynth_test_level; $call") -and $ran
        # The play session takes a while to start; each later step waits for a few of the Openings checks.
        Start-Sleep -Seconds $(if ($call -like '*leaf_glass_start*') { 20 } else { 3 })
    }
    Add-Step "${label}: the play session ran every step" $ran $report
    if (Test-Path $report) {
        $found = [System.IO.File]::ReadAllText($report) | ConvertFrom-Json
        foreach ($entry in @(Get-List $found.steps)) {
            if ($entry.step -in @('near', 'open', 'far setup', 'far while open', 'far and shut')) {
                Add-Step "${label}: $($entry.step)" ([bool]$entry.passed) $entry.note
            }
        }
    }
}

# Gives every lamp of the lamp lab its bulb slot, so the import's bulb pieces place its lights, then checks with
# plynth assets lamps that each lamp was found fixed the right way round with its lights in its bulbs (issue 296).
function Set-LampLights {
    $lab = [System.IO.File]::ReadAllText((Join-Path $repo 'samples\projects\lamp-lab\lamps.json')) | ConvertFrom-Json
    $assets = @(@($lab.lamps) | ForEach-Object { $_.asset } | Select-Object -Unique)
    $failed = @()
    foreach ($asset in $assets) {
        $slots = @(@($lab.lamps) | Where-Object { $_.asset -eq $asset } | Select-Object -First 1).bulb_slots
        $arguments = @('assets', 'light', $asset)
        foreach ($slot in @($slots)) { $arguments += @('--bulb-slot', $slot) }
        $call = Invoke-Plynth "lamp-light-$asset" $arguments 5
        $problem = Get-AnswerProblem $call
        if ($problem) { $failed += "${asset}: $problem" }
    }
    Add-Step 'lamp lab: every lamp gets its bulb slot' ($failed.Count -eq 0) ($failed -join '; ')
    $report = Invoke-Plynth 'lamp-lab-report' (@('assets', 'lamps') + $assets) 5
    $problem = Get-AnswerProblem $report
    if ($problem) {
        Add-Step 'lamp lab: plynth assets lamps' $false $problem
        return
    }
    foreach ($entry in @(Get-List (Get-Value (Get-Value $report.Answer 'result') 'lamps'))) {
        $codes = @(Get-List $entry.problems | ForEach-Object { "$($_.code): $($_.message)" })
        Add-Step "lamp lab: $($entry.asset) is mounted right with its lights in its bulbs" ([bool]$entry.ok) ($codes -join '; ')
    }
}

# Sends the lamp lab again at night and runs plynth_lamp_lab.check in the editor: it finds each lamp's bulbs and
# lights, pictures each lamp from its fixed camera and writes lamp-lab.json, one step for each lamp. Then golden hour
# again.
function Invoke-LampLab([string]$project) {
    $label = 'lamp-lab-night'
    $dark = (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.night()') -and
        (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.finish()')
    Add-Step "${label}: the test level is set to night" $dark ''
    # Lights are scaled to the level's sun or moon at the send, so the lab is sent again at night.
    $sent = if ($dark) { Invoke-Send $label $project } else { $null }
    if ($sent -and -not (Get-AnswerProblem $sent)) {
        $keep = if ($script:buildingTags.ContainsKey($project)) { $script:buildingTags[$project] } else { '' }
        Invoke-EditorPython ($script:parkCode -replace 'KEEP_TAG', $keep) | Out-Null
        $job = Join-Path $project 'build/links/unreal/unreal_job.json'
        $lamps = Join-Path $project 'lamps.json'
        $out = New-Folder (Join-Path $script:shots 'lamp-lab')
        $ran = Invoke-EditorPython "import plynth_lamp_lab; plynth_lamp_lab.check(r'$job', r'$lamps', r'$out', r'$scripts')"
        $reportFile = Join-Path $out 'lamp-lab.json'
        Add-Step "${label}: the lamp lab check ran" ($ran -and (Test-Path $reportFile)) $reportFile
        if (Test-Path $reportFile) {
            $report = [System.IO.File]::ReadAllText($reportFile) | ConvertFrom-Json
            foreach ($entry in @(Get-List $report.lamps)) {
                Add-Step "${label}: $($entry.item) glows with its lights inside its bulbs" ([bool]$entry.passed) $entry.note
            }
        }
    }
    $back = (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.setup()') -and
        (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.finish()')
    Add-Step "${label}: the test level is back at golden hour" $back ''
}

# Prints the table of every step and saves it in the run folder, and gives the number of failed steps.
function Write-Summary {
    $lines = @('', 'Headless Unreal run', "Run folder: $script:run", '')
    foreach ($step in $script:steps) { $lines += ("{0,-4}  {1}  {2}" -f $step.Result.ToUpper(), $step.Step, $step.Note) }
    $failed = @($script:steps | Where-Object { $_.Result -ne 'pass' }).Count
    $lines += ''
    $lines += "$($script:steps.Count - $failed) of $($script:steps.Count) steps passed."
    $lines | ForEach-Object { Write-Host $_ }
    [System.IO.File]::WriteAllText((Join-Path $script:run 'summary.txt'), (($lines -join "`r`n") + "`r`n"), $utf8)
    $json = ConvertTo-Json -Depth 4 @($script:steps)
    [System.IO.File]::WriteAllText((Join-Path $script:run 'summary.json'), $json, $utf8)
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
$script:buildingTags = @{}
# Moves every building the link placed far below the floor, except the one tagged KEEP_TAG, which goes back to
# the origin where the link first placed it.
$script:parkCode = @'
import unreal
for actor in unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors():
    tags = [str(tag) for tag in actor.tags]
    if any(tag.startswith("Plynth:") for tag in tags):
        # The interior copy of the kept building stays with it.
        height = 0.0 if ("KEEP_TAG" in tags or "KEEP_TAG:Interior" in tags) else -100000.0
        actor.set_actor_location(unreal.Vector(0.0, 0.0, height), False, False)
'@

$Editor = Resolve-UnrealEditor $Editor $Engine
if (-not (Test-Path $Editor)) { throw "UnrealEditor.exe was not found at $Editor." }
if (-not (Test-Path (Join-Path $sourceProject 'PlynthLinkTest.uproject'))) { throw "The test project is missing in $sourceProject." }
$script:plynthExe = if ($Plynth) { (Resolve-Path $Plynth).Path } else { Find-Plynth }
if (-not $Tools) { $Tools = Find-ToolsFolder }
$Tools = (Resolve-Path $Tools).Path

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$script:run = New-Folder (Join-Path $Tools "runs\unreal\$stamp")
$script:answers = New-Folder (Join-Path $script:run 'answers')
$script:shots = New-Folder (Join-Path $script:run 'shots')
$lookFolder = Join-Path $PSScriptRoot 'look'
$script:logs = New-Folder (Join-Path $script:run 'logs')
$script:samplesFolder = New-Folder (Join-Path $script:run 'samples')
$scripts = New-Folder (Join-Path $script:run 'scripts')
$scratch = @{}
foreach ($name in 'config', 'appdata', 'local', 'profile', 'temp') { $scratch[$name] = New-Folder (Join-Path $script:run $name) }
$private = New-Folder (Join-Path $Tools 'blender-private')
foreach ($name in 'config', 'scripts', 'extensions', 'datafiles', 'xdg') { New-Folder (Join-Path $private $name) | Out-Null }

Copy-Item -Recurse $sourceProject $script:run
$script:project = (Resolve-Path (Join-Path $script:run 'PlynthLinkTest')).Path
Set-EngineAssociation (Join-Path $script:project 'PlynthLinkTest.uproject') $Editor
if ($ProjectSettings -eq 'template') { Set-TemplateRendering $script:project }

# The editor runs a copy of the shipped scripts, so compiled Python files never land in the source tree.
Copy-Item (Join-Path $repo 'engines\unreal\plynth_link.py') $scripts
Copy-Item -Recurse (Join-Path $repo 'engines\unreal\plynth_unreal') $scripts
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

Write-Host "Run folder: $script:run"
Write-Host "Plynth: $script:plynthExe"
Write-Host "Editor: $Editor on $Endpoint"
Write-Host "Project renderer settings: $ProjectSettings"

$failedSteps = 0
try {
    # The sample projects use the sample furniture and materials, so the run gets its own library with them.
    $library = Join-Path $script:run 'library'
    $init = Invoke-Plynth 'library-init' @('library', 'init', $library, '--use') 5
    $problem = Get-AnswerProblem $init
    Add-Step 'a scratch library is made and used' (-not $problem) $problem
    if ($problem) { throw 'stop' }
    $added = Invoke-Plynth 'samples-add' @('samples', 'add')
    $problem = Get-AnswerProblem $added
    Add-Step 'the samples are added to it' (-not $problem) $problem
    if ($problem) { throw 'stop' }
    if ($LampLab) { Set-LampLights }

    $script:editorProcess = Start-Editor
    Add-Step 'start the editor' $true "process $($script:editorProcess.Id)"

    $waitStart = Get-Date
    $script:nodeId = Wait-Pong $FirstStartMinutes
    $waited = '{0:N1} minutes' -f ((Get-Date) - $waitStart).TotalMinutes
    if (-not $script:nodeId) {
        $why = if ($script:editorProcess.HasExited) { "the editor ended with code $($script:editorProcess.ExitCode)" } else { "no pong in $FirstStartMinutes minutes" }
        Add-Step 'the editor answers on the test group' $false $why
        throw 'stop'
    }
    Add-Step 'the editor answers on the test group' $true "node $($script:nodeId) after $waited"
    $lit = (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.setup()') -and
        (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.finish()')
    Add-Step 'the test level is set up for golden hour pictures' $lit ''

    $first = @{}
    foreach ($sample in $Samples) { $first[$sample] = Copy-Sample $sample $sample }
    $anyProject = $first[$Samples[0]]

    $list = Invoke-Plynth 'link-list' @('link', 'list', '--project', $anyProject) 5
    if (Get-AnswerProblem $list) { $list = Invoke-Plynth 'link-list' @('link', 'list') 5 }
    $problem = Get-AnswerProblem $list
    Add-Step 'plynth link list' (-not $problem) $problem

    $status = Invoke-Plynth 'link-status' @('link', 'unreal', 'status', '--project', $anyProject) 5
    if (Get-AnswerProblem $status) { $status = Invoke-Plynth 'link-status' @('link', 'unreal', 'status') 5 }
    $problem = Get-AnswerProblem $status
    $sees = (-not $problem) -and ([System.IO.File]::ReadAllText($status.File)).Contains($script:nodeId)
    $note = if ($problem) { $problem } elseif ($sees) { 'the test editor is listed' } else { 'the test editor is not in the answer' }
    Add-Step 'plynth link unreal status finds the test editor' $sees $note

    $firstSends = @{}
    foreach ($sample in $Samples) {
        $built = Invoke-Build $sample $first[$sample]
        if (Get-AnswerProblem $built) { continue }
        $firstSends[$sample] = Invoke-Send $sample $first[$sample]
    }

    foreach ($sample in $Samples) {
        if (-not $firstSends.ContainsKey($sample)) { continue }
        # The look is read from pictures taken again with the building's own lights off, so strong strips by day do not
        # wash out the colours the reference holds. The send's own pictures, lights on, stay beside them.
        $keep = if ($script:buildingTags.ContainsKey($first[$sample])) { $script:buildingTags[$first[$sample]] } else { '' }
        Invoke-EditorPython ($script:parkCode -replace 'KEEP_TAG', $keep) | Out-Null
        $job = Join-Path $first[$sample] 'build/links/unreal/unreal_job.json'
        $dayShot = Join-Path $script:shots "$sample-day.png"
        Invoke-EditorPython "import plynth_test_level; plynth_test_level.day_picture(r'$job', r'$dayShot', r'$scripts')" | Out-Null
        $picture = Join-Path $script:shots "$sample-day-street.png"
        $reference = Join-Path $lookFolder "$sample-street.json"
        if ($SaveLook) {
            $saved = Save-LookReference $picture $reference
            Add-Step "${sample}: the street picture is saved as the look reference" $saved.Passed $saved.Note
        } elseif (Test-Path $reference) {
            $look = Measure-Look $picture $reference
            Add-Step "${sample}: the street picture looks like the reference" $look.Passed $look.Note
        }
        if (-not $SaveLook) {
            $glare = Measure-Glare (Join-Path $script:shots "$sample-street.png") $picture $sample
            Add-Step "${sample}: the lights do not glare on the street picture" $glare.Passed $glare.Note
        }
    }
    # With -LeafGlass the first sample is played with its real doors (Invoke-LeafGlass); with -NightInteriors too it is
    # played again after its send with fake interiors, below.
    if ($LeafGlass -and $firstSends.ContainsKey($Samples[0])) { Invoke-LeafGlass "$($Samples[0])-leaf-glass" $first[$Samples[0]] $firstSends[$Samples[0]] }
    # With -NightInteriors the first sample is sent again with fake interiors, then pictured by day and at night with
    # MPC_Plynth's NightAmount at 0 and 1 (issue 270). The send's shader permutation count is noted.
    if ($NightInteriors -and $firstSends.ContainsKey($Samples[0])) {
        $sample = $Samples[0]
        $label = "$sample-interiors"
        $set = Invoke-Plynth "$label-set" @('link', 'unreal', 'set', '--fake-interiors', 'on', '--project', $first[$sample]) 5
        $problem = Get-AnswerProblem $set
        Add-Step "${label}: link unreal set --fake-interiors on" (-not $problem) $problem
        $sent = if ($problem) { $null } else { Invoke-Send $label $first[$sample] }
        if ($sent -and -not (Get-AnswerProblem $sent)) {
            $count = Get-Value (Get-Value $sent.Answer 'result') 'shader_permutations'
            Add-Step "${label}: shader permutations" ($null -ne $count) "$count"
            $tag = $script:buildingTags[$first[$sample]]
            $dayShot = Join-Path $script:shots "$label-day.png"
            $nightShot = Join-Path $script:shots "$label-night.png"
            $day = Invoke-EditorPython "import plynth_test_level; plynth_test_level.night_picture(r'$tag', r'$dayShot', 0.0, r'$scripts')"
            Add-Step "${label}: day picture at NightAmount 0" ($day -and (Test-Path $dayShot)) $dayShot
            $dark = (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.night()') -and
                (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.finish()')
            # Lights are scaled to the level's sun or moon at the send, so a level turned to night is sent again, as a
            # user does; the day send's lamps are scaled to the golden hour sun and leave the rooms dark at night.
            $atNight = if ($dark) { Invoke-Send "$label-at-night" $first[$sample] } else { $null }
            $dark = $dark -and $atNight -and -not (Get-AnswerProblem $atNight)
            $lit = $dark -and (Invoke-EditorPython "import plynth_test_level; plynth_test_level.night_picture(r'$tag', r'$nightShot', 1.0, r'$scripts')")
            Add-Step "${label}: night picture at NightAmount 1" ($lit -and (Test-Path $nightShot)) $nightShot
            if ($lit) {
                $windows = Measure-NightWindows $nightShot
                Add-Step "${label}: the lit windows glow warm and under white" $windows.Passed $windows.Note
                # The same building framed from where the room lights would fade by the default 40 m light distance
                # (50 m), from where the far glass twin shows (120 m) and from where the far version shows (300 m):
                # the windows must glow warm at every distance, so nothing goes dark or pops on the way out.
                foreach ($metres in $script:NightWindowDistances) {
                    $farShot = Join-Path $script:shots "$label-night-${metres}m.png"
                    $made = Invoke-EditorPython "import plynth_test_level; plynth_test_level.night_picture(r'$tag', r'$farShot', 1.0, r'$scripts', $metres)"
                    $farWindows = if ($made) { Measure-NightWindows $farShot } else { @{ Passed = $false; Note = "no picture at $farShot" } }
                    Add-Step "${label}: the lit windows glow warm and under white at $metres m" $farWindows.Passed $farWindows.Note
                }
                # One room's lights off: its windows go dark at every distance while the other rooms stay lit.
                $stem = $nightShot.Substring(0, $nightShot.Length - 4)
                $distances = ($script:NightWindowDistances | ForEach-Object { "$_" }) -join ', '
                $room = Invoke-EditorPython "import plynth_test_level; plynth_test_level.room_off_pictures(r'$tag', r'$stem', r'$scripts', [$distances])"
                Add-Step "${label}: one room's lights turned off with SetRoomLights" ([bool]$room) "$stem-roomoff.json"
                foreach ($view in @('') + @($script:NightWindowDistances | ForEach-Object { "-${_}m" })) {
                    $metres = if ($view) { [int]$view.Substring(1, $view.Length - 2) } else { 0 }
                    $where = if ($view) { "at $metres m" } else { 'up close' }
                    # The far version shows beyond its swap distance, 200 m by default (the 300 m view).
                    $far = $metres -gt 200
                    $off = if ($room) { Measure-RoomOff "$stem$view.png" "$stem$view-roomoff.png" $far } else { @{ Passed = $false; Note = 'no room was turned off' } }
                    $what = if ($far) { 'the far version dims' } else { "that room's windows go dark $where and the others stay lit" }
                    Add-Step "${label}: $what$(if ($far) { " $where" })" $off.Passed $off.Note
                }
            }
            $back = (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.setup()') -and
                (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.finish()')
            Add-Step "${label}: the test level is back at golden hour" $back ''
            # The interior windows are masked so they hide the still leaves' panes too; the same play checks them.
            if ($LeafGlass) { Invoke-LeafGlass "$label-leaf-glass" $first[$sample] $sent }
        }
    }
    if ($LampLab -and $firstSends.ContainsKey('lamp-lab')) { Invoke-LampLab $first['lamp-lab'] }
    # With -LookOnly the run ends after the first sends and their pictures.
    if ($LookOnly) { throw 'stop' }

    if ($first.ContainsKey($ChangeSample) -and $firstSends.ContainsKey($ChangeSample)) {
        $label = "$ChangeSample-changed"
        $copy = $first[$ChangeSample]
        $plan = [System.IO.File]::ReadAllText((Join-Path $copy 'plan.json')) | ConvertFrom-Json
        # The top floor's wall: a wall raised under a floor above is held to its storey by the build (wall_above_storey).
        $floor = @($plan.floors)[-1]
        $wall = @($floor.walls)[0]
        $ceiling = Get-Value $floor 'ceiling_height'
        if (-not $ceiling) { $ceiling = 2.8 }
        $height = [string]::Format([System.Globalization.CultureInfo]::InvariantCulture, '{0:0.00}', [double]$ceiling + 0.4)
        $change = Invoke-Plynth "$label-wall-set" @('wall', 'set', $wall.id, '--height', $height, '--project', $copy)
        $problem = Get-AnswerProblem $change
        Add-Step "${label}: wall $($wall.id) raised to $height m" (-not $problem) $problem
        $built = Invoke-Build $label $copy
        if (-not (Get-AnswerProblem $built)) {
            $probeSlot = "Wall_$($wall.id)_Left"
            $second = Invoke-Send $label $copy @('--swap-probe', $probeSlot)
            if (-not (Get-AnswerProblem $second)) {
                $before = @(Get-Actors $firstSends[$ChangeSample] | ForEach-Object { $_.label } | Sort-Object)
                $after = @(Get-Actors $second | ForEach-Object { $_.label } | Sort-Object)
                $spawned = @(Get-Actors $second | Where-Object { $_.action -eq 'spawned' })
                $meshes = @(Get-Assets $second @('static_mesh'))
                $created = @($meshes | Where-Object { $_.action -eq 'created' })
                $updated = @($meshes | Where-Object { $_.action -eq 'updated' })
                $same = ($before -join '|') -eq ($after -join '|')
                $passed = $same -and $before.Count -gt 0 -and $spawned.Count -eq 0 -and $created.Count -eq 0
                $note = "$($after.Count) actors, same labels $same, $($spawned.Count) spawned; meshes $($updated.Count) updated, $($created.Count) created"
                Add-Step "${label}: actors kept and meshes updated in place" $passed $note
                $secondResult = Get-Value $second.Answer 'result'
                $kept = @(Get-List (Get-Value $secondResult 'user_slots') | Where-Object { $_.slot -ieq $probeSlot -and $_.state -eq 'kept' })
                $probeCheck = @(Get-List (Get-Value $secondResult 'checks') | Where-Object { $_.id -eq 'user_slots' })
                $probePassed = $kept.Count -gt 0 -and $probeCheck.Count -gt 0 -and $probeCheck[0].status -eq 'pass'
                $checkNote = if ($probeCheck.Count) { $probeCheck[0].status } else { 'missing' }
                Add-Step "${label}: the engine's own material on $probeSlot is kept" $probePassed "$($kept.Count) kept in the result, check $checkNote"
                $materialsFile = Get-Value (Get-Value $secondResult 'export') 'materials_file'
                Add-Step "${label}: the report names the materials file" ([bool]$materialsFile) "$materialsFile"
            }
        }
    }

    if ($first.ContainsKey($NightSample) -and $firstSends.ContainsKey($NightSample)) {
        $label = "$NightSample-night"
        $dark = (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.night()') -and
            (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.finish()')
        Add-Step "${label}: the test level is set to night" $dark ''
        if ($dark) {
            # The strip lights are made from the gameplay data file, which the samples leave off.
            $gameplay = Invoke-Plynth "$label-gameplay-on" @('link', 'unreal', 'set', '--gameplay', 'on', '--project', $first[$NightSample]) 5
            $problem = Get-AnswerProblem $gameplay
            if ($problem) { Add-Step "${label}: link unreal set --gameplay on" $false $problem }
            $night = Invoke-Send $label $first[$NightSample]
            if (-not (Get-AnswerProblem $night)) {
                # The strip lights are rect light components of the building's Blueprint, counted by their check.
                $stripCheck = @(Get-List (Get-Value (Get-Value $night.Answer 'result') 'checks') | Where-Object { $_.id -eq 'strip_lights' })
                $checkNote = if ($stripCheck.Count) { "check $($stripCheck[0].status): $($stripCheck[0].message)" } else { 'no strip_lights check' }
                $lightsPassed = $stripCheck.Count -gt 0 -and $stripCheck[0].status -eq 'pass' -and $stripCheck[0].message -notmatch ' 0 strip'
                Add-Step "${label}: the light strips have rect lights" $lightsPassed $checkNote
            }
            $strips = @(Get-Assets $firstSends[$NightSample] @('material_instance') | Where-Object { $_.path -match 'Light_?Strip' })
            Add-Step "${label}: the light strip has its own material instance" ($strips.Count -gt 0) 'look at the night picture: the strips must glow'
            # The street picture shows the sky; the close picture's top is the lit soffit since strips make light.
            $picture = Join-Path (Join-Path $script:run 'shots') "$label-street.png"
            $measured = Measure-NightPicture $picture
            Add-Step "${label}: the night picture is dark with a lit building" $measured.Passed $measured.Note
            $warm = Measure-WarmLight (Join-Path (Join-Path $script:run 'shots') "$label.png")
            Add-Step "${label}: the close night picture shows warm lamp light" $warm.Passed $warm.Note
            $closeWhite = Measure-NightPicture (Join-Path (Join-Path $script:run 'shots') "$label.png") $false
            Add-Step "${label}: the close night picture has little white" $closeWhite.Passed $closeWhite.Note
            $stripReading = Measure-StripReading (Join-Path (Join-Path $script:run 'shots') "$label-strip.json")
            Add-Step "${label}: a camera aimed at a light strip reads its glow" $stripReading.Passed $stripReading.Note
        }
        $lit = (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.setup()') -and
            (Invoke-EditorPython 'import plynth_test_level; plynth_test_level.finish()')
        Add-Step 'the test level is back at golden hour' $lit ''
    }

    # With -InteriorLayers the sample is sent with its inside set apart into a World Partition level: the result names the
    # interior Blueprint and the data layer, the self check's interior check passes, and a second send changes nothing.
    if ($InteriorLayers -and $first.ContainsKey($ChangeSample)) {
        $label = "$ChangeSample-interior"
        $partition = Invoke-EditorPython 'import plynth_test_level; plynth_test_level.open_partition_level()'
        Add-Step "${label}: a World Partition level is open" $partition ''
        if ($partition) {
            $interiorName = (Get-Value ([System.IO.File]::ReadAllText((Join-Path $repo "samples\projects\$ChangeSample\project.json")) | ConvertFrom-Json) 'name') + ' Interior'
            $copy = Copy-Sample $ChangeSample $label $interiorName
            $set = Invoke-Plynth "$label-set" @('link', 'unreal', 'set', '--split-interior', 'on', '--project', $copy) 5
            $problem = Get-AnswerProblem $set
            Add-Step "${label}: link unreal set --split-interior on" (-not $problem) $problem
            $built = if ($problem) { $null } else { Invoke-Build $label $copy }
            if ($built -and -not (Get-AnswerProblem $built)) {
                $send = Invoke-Send $label $copy
                if (-not (Get-AnswerProblem $send)) {
                    $result = Get-Value $send.Answer 'result'
                    $inside = Get-Value $result 'interior'
                    $check = @(Get-List (Get-Value $result 'checks') | Where-Object { $_.id -eq 'interior' })
                    $checkNote = if ($check.Count) { "check $($check[0].status): $($check[0].message)" } else { 'no interior check' }
                    $layer = if ($inside) { Get-Value $inside 'data_layer' } else { $null }
                    $passed = $inside -and $layer -and $check.Count -gt 0 -and $check[0].status -eq 'pass'
                    Add-Step "${label}: the interior is on the data layer" $passed "interior $(Get-Value $inside 'blueprint'), data layer $layer; $checkNote"
                    $again = Invoke-Send "$label-again" $copy
                    if (-not (Get-AnswerProblem $again)) {
                        $moved = @(Get-Actors $again | Where-Object { $_.action -in @('spawned', 'moved', 'removed') })
                        Add-Step "${label}: a second send leaves the copies alone" ($moved.Count -eq 0) "$($moved.Count) copies spawned, moved or removed"
                    }
                }
            }
        }
    }

    # With -PackedLevel the sample is sent with the packed level on: the result names BPP_<Building> and LV_<Building>_Packed,
    # the self check's packed check passes, a packed copy stands beside the building's copy, and a second send changes nothing.
    # An engine with no Python route for a Packed Level Actor makes the check fail with its plain sentence instead.
    if ($PackedLevel -and $first.ContainsKey($ChangeSample)) {
        $label = "$ChangeSample-packed"
        $packedName = (Get-Value ([System.IO.File]::ReadAllText((Join-Path $repo "samples\projects\$ChangeSample\project.json")) | ConvertFrom-Json) 'name') + ' Packed'
        $copy = Copy-Sample $ChangeSample $label $packedName
        $set = Invoke-Plynth "$label-set" @('link', 'unreal', 'set', '--packed-level', 'on', '--project', $copy) 5
        $problem = Get-AnswerProblem $set
        Add-Step "${label}: link unreal set --packed-level on" (-not $problem) $problem
        $built = if ($problem) { $null } else { Invoke-Build $label $copy }
        if ($built -and -not (Get-AnswerProblem $built)) {
            $send = Invoke-Send $label $copy
            if (-not (Get-AnswerProblem $send)) {
                $result = Get-Value $send.Answer 'result'
                $made = Get-Value $result 'packed'
                $check = @(Get-List (Get-Value $result 'checks') | Where-Object { $_.id -eq 'packed' })
                $checkNote = if ($check.Count) { "check $($check[0].status): $($check[0].message)" } else { 'no packed check' }
                $passed = $made -and $check.Count -gt 0 -and $check[0].status -eq 'pass'
                Add-Step "${label}: the packed level and its Blueprint are made" $passed "packed $(Get-Value $made 'blueprint'), level $(Get-Value $made 'level'); $checkNote"
                $beside = @(Get-Actors $send | Where-Object { $_.asset -like '*BPP_*' -and $_.action -in @('spawned', 'kept') })
                Add-Step "${label}: a packed copy stands beside the building's copy" ($beside.Count -gt 0) "$($beside.Count) packed copies"
                $again = Invoke-Send "$label-again" $copy
                if (-not (Get-AnswerProblem $again)) {
                    $moved = @(Get-Actors $again | Where-Object { $_.action -in @('spawned', 'moved', 'removed') })
                    Add-Step "${label}: a second send leaves the copies alone" ($moved.Count -eq 0) "$($moved.Count) copies spawned, moved or removed"
                }
            }
        }
    }

    # With -FarProxy the sample is sent with a far version and an HLOD layer into a World Partition level. The editor then
    # writes a report: the far swap distance on the leaf of every placed door and window copy, the HLOD property the far
    # version carries, any HLOD actor and a picture of the far mesh alone.
    if ($FarProxy -and $first.ContainsKey($ChangeSample)) {
        $label = "$ChangeSample-far"
        $partition = Invoke-EditorPython 'import plynth_test_level; plynth_test_level.open_partition_level("/Game/Plynth/TestLevels/L_FarPartition")'
        Add-Step "${label}: a World Partition level is open" $partition ''
        if ($partition) {
            $farName = (Get-Value ([System.IO.File]::ReadAllText((Join-Path $repo "samples\projects\$ChangeSample\project.json")) | ConvertFrom-Json) 'name') + ' Far'
            $copy = Copy-Sample $ChangeSample $label $farName
            $far = Invoke-Plynth "$label-far" @('budget', 'far', '--enabled', 'on', '--triangles', '3000', '--distance', '60', '--project', $copy) 5
            $problem = Get-AnswerProblem $far
            Add-Step "${label}: budget far --enabled on" (-not $problem) $problem
            $set = Invoke-Plynth "$label-set" @('link', 'unreal', 'set', '--hlod-layer', '/Game/Plynth/HLOD/HLOD_Far', '--project', $copy) 5
            $problem = Get-AnswerProblem $set
            Add-Step "${label}: link unreal set --hlod-layer" (-not $problem) $problem
            $built = if ($problem) { $null } else { Invoke-Build $label $copy }
            if ($built -and -not (Get-AnswerProblem $built)) {
                $send = Invoke-Send $label $copy
                if (-not (Get-AnswerProblem $send)) {
                    $result = Get-Value $send.Answer 'result'
                    $farPath = Join-Path $script:run "$label-far.json"
                    $farShot = Join-Path $script:shots "$label-farmesh.png"
                    $code = "import plynth_test_level; plynth_test_level.far_report(r'$($script:buildingTags[$copy])', r'$farPath', r'$farShot', r'$scripts')"
                    $reported = Invoke-EditorPython $code
                    Add-Step "${label}: the editor wrote the far report" ($reported -and (Test-Path $farPath)) $farPath
                    if ($reported -and (Test-Path $farPath)) {
                        $report = [System.IO.File]::ReadAllText($farPath) | ConvertFrom-Json
                        $leaves = @(Get-List $report.leaves)
                        $bad = @($leaves | Where-Object { [double]$_.max_draw_cm -le 0.0 -or [double]$_.max_draw_cm -gt 6001.0 })
                        Add-Step "${label}: every door and window leaf hides beyond the far distance" ($leaves.Count -gt 0 -and $bad.Count -eq 0) "$($leaves.Count) leaves, $($bad.Count) wrong, expected 1 to 6000 cm"
                        $flag = Get-Value $report 'hlod_property'
                        $others = @(Get-List (Get-Value $report 'others_in_hlod'))
                        Add-Step "${label}: only the far version goes into the HLOD mesh" ($flag -and $others.Count -eq 0) "property $flag, far $(Get-Value (Get-Value $report 'far') 'hlod'), $($others.Count) other meshes in HLOD"
                        Add-Step "${label}: a picture of the far mesh was saved" ([bool](Get-Value $report 'picture')) $farShot
                        $hlod = @(Get-List (Get-Value (Get-Value $report 'hlod') 'actors'))
                        Add-Step "${label}: an HLOD actor holds the far mesh" ($hlod.Count -gt 0) "$($hlod.Count) HLOD actors; look at the report, the editor may need a manual HLOD build"
                    }
                }
            }
        }
    }

    $baseName = Get-Value ([System.IO.File]::ReadAllText((Join-Path $repo "samples\projects\$ChangeSample\project.json")) | ConvertFrom-Json) 'name'
    $variants = @(
        @{ Label = "$ChangeSample-pack-off"; Name = "$baseName Pack Off"; Pack = 'off' }
    )
    foreach ($variant in $variants) {
        $label = $variant.Label
        $copy = Copy-Sample $ChangeSample $label $variant.Name
        $set = Invoke-Plynth "$label-set" @('link', 'unreal', 'set', '--pack-materials', $variant.Pack, '--project', $copy) 5
        $problem = Get-AnswerProblem $set
        Add-Step "${label}: link unreal set --pack-materials $($variant.Pack)" (-not $problem) $problem
        if ($problem) { continue }
        $built = Invoke-Build $label $copy
        if (Get-AnswerProblem $built) { continue }
        $send = Invoke-Send $label $copy
        if (Get-AnswerProblem $send) { continue }
        $result = Get-Value $send.Answer 'result'
        # The far version keeps its own picture, glow picture and material, which no materials file can replace.
        $made = @(Get-Assets $send @('texture', 'material', 'material_instance') | Where-Object { $_.path -notmatch '/(T_[^/]*_Far_(BaseColor|Glow)|M_[^/]*_Far)$' })
        $passed = (Get-Value $result 'pack_materials') -eq $false -and $made.Count -eq 0
        Add-Step "${label}: no texture or material asset" $passed "pack_materials $(Get-Value $result 'pack_materials'), $($made.Count) texture or material assets"
        # The building is one Blueprint; its check says every planned component is there as planned.
        $actors = @(Get-Actors $send)
        $blueprintCheck = @(Get-List (Get-Value $result 'checks') | Where-Object { $_.id -eq 'blueprint' })
        $checkNote = if ($blueprintCheck.Count) { "check $($blueprintCheck[0].status): $($blueprintCheck[0].message)" } else { 'no blueprint check' }
        $passed = $actors.Count -eq 1 -and $blueprintCheck.Count -gt 0 -and $blueprintCheck[0].status -eq 'pass'
        Add-Step "${label}: one Blueprint holds the building" $passed "$($actors.Count) actors; $checkNote"
    }

    # The starter level is checked last and on its own copy, because it opens its own level and ends the lit test level.
    $label = "$ChangeSample-starter"
    $starterName = "$baseName Starter"
    $copy = Copy-Sample $ChangeSample $label $starterName 'on'
    $saved = Invoke-EditorPython 'import plynth_test_level; plynth_test_level.save_all()'
    Add-Step "${label}: the test level is saved so the starter level can open" $saved ''
    $built = Invoke-Build $label $copy
    if (-not (Get-AnswerProblem $built)) {
        $send = Invoke-Send $label $copy
        if (-not (Get-AnswerProblem $send)) {
            $result = Get-Value $send.Answer 'result'
            $made = @(Get-Assets $send @('file') | Where-Object { $_.path -match '/L_[^/]*$' -and $_.action -eq 'created' })
            $check = @(Get-List (Get-Value $result 'checks') | Where-Object { $_.id -eq 'lighting' })
            $checkNote = if ($check.Count) { $check[0].status } else { 'missing' }
            $passed = $made.Count -gt 0 -and $check.Count -gt 0 -and $check[0].status -eq 'pass'
            Add-Step "${label}: the starter level is made and opened" $passed "$($made.Count) level files created, check $checkNote"
            $picture = Join-Path $script:shots "$label.png"
            $sky = Measure-DayPicture $picture
            Add-Step "${label}: the starter level picture is lit" $sky.Passed $sky.Note
        }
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
exit 0
