# The test editor side of the Plynth Link plugin, dot sourced by run-headless.ps1 and perf-editor.ps1: putting the
# plugin into the run's copy of the test project, waiting until the editor this run started has it loaded (its
# Saved/PlynthLink/link.json names the editor's process), running Python in it over the plugin's connection and
# quitting it. The functions read $script:project, $script:editorProcess, $utf8 and Set-TreeLimit of the runner.
# Works in Windows PowerShell 5.1.

# Copies Plynth Link into the project, with the prebuilt module for the editor's engine version when there is one,
# and switches it and Unreal's Python plugin on in the project file, as Install Plynth Link does.
function Install-LinkPlugin([string]$project, [string]$plugin, [string]$engineVersion) {
    $target = Join-Path $project 'Plugins\PlynthLink'
    if (Test-Path $target) { Remove-Item -Recurse -Force $target }
    New-Item -ItemType Directory -Force $target | Out-Null
    foreach ($item in Get-ChildItem $plugin) {
        if (@('Binaries', 'Intermediate', 'Saved', 'Prebuilt') -contains $item.Name) { continue }
        Copy-Item -Recurse $item.FullName $target
    }
    $minor = ($engineVersion -split '\.')[0..1] -join '.'
    $prebuilt = Join-Path $plugin "Prebuilt\$minor"
    if (Test-Path (Join-Path $prebuilt 'Binaries\Win64\UnrealEditor-PlynthLink.dll')) {
        Copy-Item -Recurse (Join-Path $prebuilt 'Binaries') $target
        Get-ChildItem -Recurse $target -Filter '*.pdb' | Remove-Item -Force
    }
    $file = @(Get-ChildItem $project -Filter '*.uproject')[0].FullName
    $doc = [System.IO.File]::ReadAllText($file) | ConvertFrom-Json
    $plugins = @()
    if ($doc.PSObject.Properties.Name -contains 'Plugins') { $plugins = @($doc.Plugins) }
    foreach ($name in @('PlynthLink', 'PythonScriptPlugin')) {
        $plugins = @($plugins | Where-Object { $_.Name -ne $name }) + @([pscustomobject]@{ Name = $name; Enabled = $true })
    }
    $doc | Add-Member -NotePropertyName 'Plugins' -NotePropertyValue $plugins -Force
    [System.IO.File]::WriteAllText($file, ($doc | ConvertTo-Json -Depth 6), $utf8)
}

# Reads the project's link.json when it names the editor this run started, or gives null.
function Read-LinkFile {
    $file = Join-Path $script:project 'Saved\PlynthLink\link.json'
    if (-not (Test-Path $file)) { return $null }
    try { $link = [System.IO.File]::ReadAllText($file) | ConvertFrom-Json } catch { return $null }
    if ([int]$link.pid -ne $script:editorProcess.Id) { return $null }
    return $link
}

# Sends one request line to the plugin and gives the answers it sends back, one object each, until the connection
# ends or a pong, result or error comes. Gives an empty list when the plugin cannot be reached.
function Invoke-LinkRequest($request, [int]$seconds) {
    $link = Read-LinkFile
    if (-not $link) { return @() }
    $request.token = [string]$link.token
    $answers = New-Object System.Collections.ArrayList
    $client = New-Object System.Net.Sockets.TcpClient
    try {
        $client.Connect('127.0.0.1', [int]$link.port)
        $stream = $client.GetStream()
        $stream.ReadTimeout = $seconds * 1000
        $bytes = $utf8.GetBytes(($request | ConvertTo-Json -Compress -Depth 5) + "`n")
        $stream.Write($bytes, 0, $bytes.Length)
        $reader = New-Object System.IO.StreamReader($stream, $utf8)
        while ($true) {
            $line = $reader.ReadLine()
            if ($null -eq $line) { break }
            $answer = $line | ConvertFrom-Json
            [void]$answers.Add($answer)
            if (@('pong', 'result', 'error') -contains $answer.type) { break }
        }
    } catch {
    } finally {
        $client.Close()
    }
    return $answers.ToArray()
}

# Waits until the editor this run started has Plynth Link loaded and answering, and gives its process id as the
# link lists it, or empty on timeout.
function Wait-Link([int]$minutes) {
    $until = (Get-Date).AddMinutes($minutes)
    $started = Get-Date
    $lastNote = $started
    while ((Get-Date) -lt $until) {
        if ($script:editorProcess.HasExited) { return '' }
        Set-TreeLimit $script:editorProcess.Id
        $pong = @(Invoke-LinkRequest ([ordered]@{ type = 'ping' }) 5 | Where-Object { $_.type -eq 'pong' })
        if ($pong.Count -gt 0) { return [string]$script:editorProcess.Id }
        Start-Sleep -Seconds 5
        if (((Get-Date) - $lastNote).TotalMinutes -ge 1) {
            $lastNote = Get-Date
            Write-Host ("      waiting for the editor, {0:N0} minutes so far" -f ((Get-Date) - $started).TotalMinutes)
        }
    }
    return ''
}

# Runs Python in the test editor through the plugin and gives True when it answered that it worked. A command that
# runs longer than the wait gives False here but goes on in the editor. With $quitting the editor may close the
# connection instead of answering, which counts as worked.
function Invoke-EditorPython([string]$code, [bool]$quitting = $false, [int]$seconds = 60) {
    if (-not $script:nodeId -or $script:editorProcess.HasExited) { return $false }
    $mode = if ($quitting) { 'ExecuteStatement' } else { 'ExecuteFile' }
    $answers = @(Invoke-LinkRequest ([ordered]@{ type = 'python'; mode = $mode; command = $code }) $seconds)
    if ($quitting) { return $true }
    $result = @($answers | Where-Object { $_.type -eq 'result' })
    return $result.Count -gt 0 -and $result[0].success -eq $true
}

# Asks the editor to quit through the plugin, then waits for it to end.
function Stop-EditorCleanly([int]$minutes) {
    if ($script:editorProcess.HasExited) { return $true }
    if (-not $script:nodeId) { return $false }
    [void](Invoke-EditorPython 'import unreal; unreal.SystemLibrary.quit_editor()' $true 10)
    return $script:editorProcess.WaitForExit($minutes * 60000)
}
