param(
    [Parameter(Mandatory)][string]$Tree
)

# Makes the folder the build machine worked in point at this runner's folder. The build tree, the CTest files and
# the test programs hold absolute paths of the build machine, which differ when the build ran on another kind of
# runner. Nothing happens when both are the same.
$ErrorActionPreference = 'Stop'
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
