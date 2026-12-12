# Finds the Unreal Engine 5 the test runners start, shared by run-headless.ps1, run-perf.ps1 and run-packaged-perf.ps1,
# which dot source it. Without -Editor or -Engine they take the newest Unreal Engine 5 installed on this PC, from the
# registry, the Epic Games launcher's list and the default Epic Games folder. Works in Windows PowerShell 5.1.

# Gives the version of an install folder from its Engine\Build\Build.version file, or $null when it has none.
function Get-UnrealVersionAt([string]$root) {
    $file = Join-Path $root 'Engine\Build\Build.version'
    if (-not (Test-Path -LiteralPath $file)) { return $null }
    try {
        $doc = [System.IO.File]::ReadAllText($file) | ConvertFrom-Json
        return New-Object System.Version -ArgumentList @([int]$doc.MajorVersion, [int]$doc.MinorVersion, [int]$doc.PatchVersion)
    } catch {
        return $null
    }
}

# Gives every folder that may hold an Unreal Engine install: the registry keys the launcher writes, the launcher's list of
# installs and the UE_5.* folders under the default Epic Games folder.
function Get-UnrealCandidateRoots {
    $roots = New-Object System.Collections.ArrayList
    foreach ($key in 'HKLM:\SOFTWARE\EpicGames\Unreal Engine', 'HKLM:\SOFTWARE\WOW6432Node\EpicGames\Unreal Engine') {
        if (-not (Test-Path $key)) { continue }
        foreach ($sub in @(Get-ChildItem $key -ErrorAction SilentlyContinue)) {
            $value = (Get-ItemProperty $sub.PSPath -ErrorAction SilentlyContinue)
            if ($value -and $value.PSObject.Properties['InstalledDirectory']) { [void]$roots.Add([string]$value.InstalledDirectory) }
        }
    }
    $programData = if ($env:ProgramData) { $env:ProgramData } else { 'C:\ProgramData' }
    $launcher = Join-Path $programData 'Epic\UnrealEngineLauncher\LauncherInstalled.dat'
    if (Test-Path -LiteralPath $launcher) {
        try {
            $list = [System.IO.File]::ReadAllText($launcher) | ConvertFrom-Json
            foreach ($entry in @($list.InstallationList)) {
                if ($entry -and $entry.PSObject.Properties['AppName'] -and ([string]$entry.AppName) -like 'UE_*') {
                    [void]$roots.Add([string]$entry.InstallLocation)
                }
            }
        } catch { }
    }
    $programFiles = if ($env:ProgramFiles) { $env:ProgramFiles } else { 'C:\Program Files' }
    # The launcher's default folder, and the user folder it offers when Program Files is not writable.
    $folders = @((Join-Path $programFiles 'Epic Games'))
    if ($env:USERPROFILE) { $folders += (Join-Path $env:USERPROFILE 'Epic Games') }
    foreach ($epic in $folders) {
        if (-not (Test-Path -LiteralPath $epic)) { continue }
        foreach ($folder in @(Get-ChildItem -LiteralPath $epic -Directory -Filter 'UE_5.*' -ErrorAction SilentlyContinue)) {
            [void]$roots.Add($folder.FullName)
        }
    }
    return @($roots)
}

# Gives the Unreal Engine 5 installs among the given folders, newest first, each with its root, UnrealEditor.exe and
# version. A folder without UnrealEditor.exe or Build.version is left out, and each install is listed once.
function Get-UnrealInstalls([string[]]$roots) {
    $found = @{}
    foreach ($root in @($roots | Where-Object { $_ })) {
        $full = [System.IO.Path]::GetFullPath($root.TrimEnd('\', '/'))
        if ($found.ContainsKey($full.ToLowerInvariant())) { continue }
        $editor = Join-Path $full 'Engine\Binaries\Win64\UnrealEditor.exe'
        if (-not (Test-Path -LiteralPath $editor)) { continue }
        $version = Get-UnrealVersionAt $full
        if (-not $version -or $version.Major -ne 5) { continue }
        $found[$full.ToLowerInvariant()] = [pscustomobject]@{ Root = $full; Editor = $editor; Version = $version }
    }
    return @($found.Values | Sort-Object -Property Version -Descending)
}

# Gives the UnrealEditor.exe a run starts. -Editor wins when given. -Engine takes a version such as 5.9, an install
# folder or an UnrealEditor.exe. Without either, the newest Unreal Engine 5 found is used. $roots replaces the folders
# searched, for the tests of this file.
function Resolve-UnrealEditor([string]$editor, [string]$engine, [string[]]$roots = $null) {
    if ($editor) { return $editor }
    if ($engine -and (Test-Path -LiteralPath $engine -PathType Leaf)) { return (Resolve-Path -LiteralPath $engine).Path }
    if ($engine -and (Test-Path -LiteralPath $engine -PathType Container)) {
        $installs = @(Get-UnrealInstalls @($engine))
        if ($installs.Count -eq 0) { throw "No Unreal Engine 5 install with UnrealEditor.exe was found in $engine." }
        return $installs[0].Editor
    }
    if ($null -eq $roots) { $roots = Get-UnrealCandidateRoots }
    $installs = @(Get-UnrealInstalls $roots)
    if ($engine) {
        $installs = @($installs | Where-Object { "$($_.Version.Major).$($_.Version.Minor)" -eq $engine -or "$($_.Version)" -eq $engine })
        if ($installs.Count -eq 0) { throw "Unreal Engine $engine is not installed. Give an install folder with -Engine, or UnrealEditor.exe with -Editor." }
    }
    if ($installs.Count -eq 0) {
        throw 'No Unreal Engine 5 install was found. Give a version or an install folder with -Engine, or UnrealEditor.exe with -Editor.'
    }
    return $installs[0].Editor
}

# Gives the engine association a project needs for the engine of an UnrealEditor.exe, major.minor as the launcher writes
# it, for example 5.9. Empty when the engine's version cannot be read.
function Get-EngineAssociation([string]$editor) {
    $version = Get-UnrealVersionAt (Split-Path (Split-Path (Split-Path (Split-Path $editor))))
    if (-not $version) { return '' }
    return "$($version.Major).$($version.Minor)"
}

# Writes the engine association of a project file for the engine of an UnrealEditor.exe, so the editor opens the copy as
# its own project and never asks to convert it. Leaves the file alone when the version cannot be read.
function Set-EngineAssociation([string]$projectFile, [string]$editor) {
    $association = Get-EngineAssociation $editor
    if (-not $association) { return }
    $doc = [System.IO.File]::ReadAllText($projectFile) | ConvertFrom-Json
    $doc | Add-Member -NotePropertyName 'EngineAssociation' -NotePropertyValue $association -Force
    [System.IO.File]::WriteAllText($projectFile, ($doc | ConvertTo-Json -Depth 6), (New-Object System.Text.UTF8Encoding($false)))
}
