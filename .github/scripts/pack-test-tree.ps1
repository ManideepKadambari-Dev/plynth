param(
    [Parameter(Mandatory)][ValidateSet('Debug', 'Release')][string]$Config,
    [Parameter(Mandatory)][string]$Destination
)

# Copies what the test shards and the installer job need from the build folder, without the compiler's
# intermediate files. The copy is unpacked at the same path on another runner, because the CTest files hold
# absolute paths of the checkout.
$ErrorActionPreference = 'Stop'
$root = $env:GITHUB_WORKSPACE
$build = Join-Path $root 'out/build/msvc'
$other = if ($Config -eq 'Debug') { 'Release' } else { 'Debug' }
if (Test-Path $Destination) { Remove-Item -Recurse -Force $Destination }
New-Item -ItemType Directory -Force $Destination | Out-Null

# Copies one folder with everything in it. A robocopy code of 8 or more is an error.
function Copy-Folder([string]$from, [string]$to) {
    if (-not (Test-Path $from)) { return }
    robocopy $from $to /E /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "copying $from failed with code $LASTEXITCODE" }
    $global:LASTEXITCODE = 0
}

robocopy $build $Destination /E /XD CMakeFiles vcpkg_installed python-plain Testing blender-private $other `
    /XF *.obj *.pdb *.ilk *.lib *.exp *.pch *.res *.idb *.ninja .ninja_log .ninja_deps *.rsp *.tlog /NFL /NDL /NJH /NJS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "copying the build folder failed with code $LASTEXITCODE" }
$global:LASTEXITCODE = 0

# Catch2's script is run by CTest to list the tests. The share folders hold the copyright files the notices
# are made from, and vcpkg/info the list of installed ports. A Release copy also holds the libraries, whose
# names tell the signing step which programs are ours.
$vcpkg = Join-Path $build 'vcpkg_installed'
foreach ($triplet in Get-ChildItem -Directory $vcpkg | Where-Object Name -ne 'vcpkg') {
    $target = Join-Path $Destination "vcpkg_installed/$($triplet.Name)"
    Copy-Folder (Join-Path $triplet.FullName 'share') (Join-Path $target 'share')
    if ($Config -eq 'Release') { Copy-Folder (Join-Path $triplet.FullName 'bin') (Join-Path $target 'bin') }
}
Copy-Folder (Join-Path $vcpkg 'vcpkg/info') (Join-Path $Destination 'vcpkg_installed/vcpkg/info')

# The folder the checkout and Qt sit in, so a runner of another kind can map it (map-build-root.ps1).
Split-Path -Parent $root | Out-File -FilePath (Join-Path $Destination 'build-root.txt') -Encoding utf8

$bytes = (Get-ChildItem -Recurse -File $Destination | Measure-Object -Sum Length).Sum
"Test tree: $Config, $('{0:N0}' -f ($bytes / 1MB)) MB before compression." | Out-File -FilePath $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
'' | Out-File -FilePath $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
