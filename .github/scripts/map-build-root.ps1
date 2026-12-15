param(
    [Parameter(Mandatory)][string]$Tree
)

# Makes the folder the build machine worked in point at this runner's folder. The build tree, the CTest files and
# the test programs hold absolute paths of the build machine, which differ when the build ran on another kind of
# runner. Nothing happens when both are the same.
function Set-BuildRoot {
    $file = Join-Path $Tree 'build-root.txt'
    if (-not (Test-Path $file)) {
        'The build tree names no build folder, so nothing is mapped.'
        return
    }
    $buildRoot = (Get-Content -Raw $file).Trim()
    $here = Split-Path -Parent $env:GITHUB_WORKSPACE
    if ([string]::Equals($buildRoot.TrimEnd('\', '/'), $here.TrimEnd('\', '/'), [System.StringComparison]::OrdinalIgnoreCase)) {
        "The build ran in $here too, so nothing is mapped."
        return
    }
    if (Test-Path $buildRoot) { throw "$buildRoot already exists on this runner, so it cannot point at $here." }
    New-Item -ItemType Directory -Force (Split-Path -Parent $buildRoot) | Out-Null
    New-Item -ItemType Junction -Path $buildRoot -Target $here | Out-Null
    "$buildRoot now points at $here."
}

# Makes the Python folder the tests name point at this runner's Python. The tests call the build machine's Python
# by its full path, and a runner image update can bring another Python version.
function Set-PythonFolder {
    $python = Get-Command python -ErrorAction SilentlyContinue
    if (-not $python) { $python = Get-Command python3 -ErrorAction SilentlyContinue }
    $wanted = Get-ChildItem -Path $Tree -Recurse -Filter CTestTestfile.cmake |
        Select-String -Pattern '[A-Za-z]:/hostedtoolcache/windows/Python/[^/"]+/x64/python3?\.exe' -AllMatches |
        ForEach-Object { $_.Matches.Value } | Sort-Object -Unique
    foreach ($exe in $wanted) {
        if (Test-Path $exe) { continue }
        $name = Split-Path -Leaf $exe
        if (-not $python) { throw "The tests need $exe and this runner has no Python on PATH." }
        $folder = Split-Path -Parent $exe
        $target = Split-Path -Parent $python.Source
        if (-not (Test-Path (Join-Path $target $name))) { throw "$target has no $name." }
        if (Test-Path $folder) { throw "$folder exists on this runner but has no $name." }
        New-Item -ItemType Directory -Force (Split-Path -Parent $folder) | Out-Null
        New-Item -ItemType Junction -Path $folder -Target $target | Out-Null
        "$folder now points at $target."
    }
}

$ErrorActionPreference = 'Stop'
Set-BuildRoot
Set-PythonFolder
