# The editor side of the Unreal perf runners, shared by run-perf.ps1 and run-packaged-perf.ps1, which dot source it:
# the run's steps and time limit, starting the test editor offscreen at below normal priority, finding it on the test
# group of the Python plugin's remote execution, running Python in it and quitting it, and the small readers and
# formatters both reports use. The functions read the runner's own parameters (-Editor, -Endpoint, -Affinity,
# -TimeoutMinutes, -Python) and its run folders. Works in Windows PowerShell 5.1.

# Reads the test group's address and port from -Endpoint and gives the run its own client id. The Unreal default port
# 6766, which everyday editors use, is refused.
function Initialize-RemoteGroup {
    $parts = $Endpoint -split ':'
    if ($parts.Count -ne 2) { throw "The endpoint $Endpoint is not group:port." }
    $script:groupAddress = [System.Net.IPAddress]::Parse($parts[0])
    $script:groupPort = [int]$parts[1]
    if ($script:groupPort -eq 6766) { throw 'Port 6766 is the Unreal default that everyday editors use. The test editor needs its own port.' }
    $script:bindAddress = [System.Net.IPAddress]::Loopback
    $script:clientId = [guid]::NewGuid().ToString()
    $script:nodeId = ''
}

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

# Starts the editor offscreen on the run's copy of the test project, with Unreal's normal user folders.
function Start-Editor([string]$logName = 'editor') {
    $section = '[/Script/PythonScriptPlugin.PythonScriptPluginSettings]'
    $settings = @('bRemoteExecution=True', "RemoteExecutionMulticastGroupEndpoint=$Endpoint",
        'RemoteExecutionMulticastBindAddress=127.0.0.1', 'RemoteExecutionMulticastTtl=0')
    $ini = '-ini:Engine:' + ((@($settings | ForEach-Object { $section + ':' + $_ })) -join ',')
    # Frame rate smoothing, a fixed frame rate and vsync each hold the editor at a set rate, and with t.MaxFPS at 0 the
    # editor caps itself at the top of its smoothing range even with smoothing off. The project ini holds the same
    # (perf_project.py uncap); the range itself has commas, which a command line entry cannot hold.
    $ini += ',[/Script/Engine.Engine]:bSmoothFrameRate=False'
    foreach ($entry in @('[/Script/Engine.Engine]:bUseFixedFrameRate=False', '[/Script/UnrealEd.EditorEngine]:bSmoothFrameRate=False',
            '[/Script/UnrealEd.EditorEngine]:bUseFixedFrameRate=False', '[ConsoleVariables]:t.MaxFPS=1000',
            '[ConsoleVariables]:r.VSync=0', '[ConsoleVariables]:r.VSyncEditor=0')) { $ini += ",$entry" }
    # An editor without a window never has focus, and with this setting on it stops drawing its viewports.
    $throttle = '-ini:EditorSettings:[/Script/UnrealEd.EditorPerformanceSettings]:bThrottleCPUWhenNotForeground=False' +
        ',[/Script/UnrealEd.EditorPerformanceSettings]:bEnableVSync=False'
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

# Prints the table of every step and saves it in the run folder, and gives the number of failed steps.
function Write-Summary([string]$title = 'Unreal perf run') {
    $lines = @('', $title, "Run folder: $script:run", '')
    foreach ($step in $script:steps) { $lines += ("{0,-4}  {1}  {2}" -f $step.Result.ToUpper(), $step.Step, $step.Note) }
    $failed = @($script:steps | Where-Object { $_.Result -ne 'pass' }).Count
    $lines += ''
    $lines += "$($script:steps.Count - $failed) of $($script:steps.Count) steps passed."
    $lines | ForEach-Object { Write-Host $_ }
    [System.IO.File]::WriteAllText((Join-Path $script:run 'summary.txt'), (($lines -join "`r`n") + "`r`n"), $utf8)
    [System.IO.File]::WriteAllText((Join-Path $script:run 'summary.json'), (ConvertTo-Json -Depth 4 @($script:steps)), $utf8)
    return $failed
}
