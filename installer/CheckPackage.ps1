param(
    [Parameter(Mandatory)][string]$Stage,
    [switch]$Release
)

# Checks a staged folder before it becomes an installer. Every problem prints one line, then it exits 1.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
. (Join-Path $PSScriptRoot 'PackageRules.ps1')
$Stage = (Resolve-Path $Stage).Path
$problems = [System.Collections.Generic.List[string]]::new()

# Records one problem, shown as an error line on GitHub.
function Add-Problem([string]$text) {
    $problems.Add($text)
    Write-Host "::error::$text"
}

$packageFile = Join-Path $Stage 'package.json'
if (-not (Test-Path $packageFile)) { throw 'package.json is missing' }
$package = Get-Content -Raw $packageFile | ConvertFrom-Json
if ($package.format -ne 'plynth-package' -or $package.version -ne 1) { Add-Problem 'package.json has the wrong format' }
if ($Release -and $package.trial) { Add-Problem 'a trial stage cannot be a release' }
if ($package.app_version -ne (Get-ProjectVersion $root)) { Add-Problem "package.json says $($package.app_version), the project says $(Get-ProjectVersion $root)" }

# The programs carry the product name and the project version in their file properties.
foreach ($program in 'plynth.exe', 'plynth.com', 'cli/plynth.com') {
    $file = Join-Path $Stage $program
    if (-not (Test-Path $file)) { continue }
    $info = (Get-Item $file).VersionInfo
    $name = "$($info.ProductName)" -replace '^[\s\x00]+|[\s\x00]+$', ''
    $product = "$($info.ProductVersion)" -replace '^[\s\x00]+|[\s\x00]+$', ''
    $fileVersion = "$($info.FileVersion)" -replace '^[\s\x00]+|[\s\x00]+$', ''
    $company = "$($info.CompanyName)" -replace '^[\s\x00]+|[\s\x00]+$', ''
    $want = Get-ProjectVersion $root
    if ($name -ne 'Plynth') { Add-Problem "$program has the product name '$name', not Plynth" }
    if ($product -ne $want) { Add-Problem "$program has the product version '$product', the project is $want" }
    if ($fileVersion -ne "$want.0") { Add-Problem "$program has the file version '$fileVersion', the project is $want.0" }
    if (-not $company) { Add-Problem "$program has no company name in its file properties" }
}

foreach ($required in $script:RequiredFiles) {
    if (Test-Path (Join-Path $Stage $required)) { continue }
    if ($package.trial -and $script:LaterFiles -contains $required) { continue }
    Add-Problem "required file missing: $required"
}

$listed = @{}
foreach ($entry in $package.files) { $listed[$entry.path] = $entry.sha256 }
$present = @{}
foreach ($file in Get-ChildItem -Recurse -Force $Stage) {
    $relative = [System.IO.Path]::GetRelativePath($Stage, $file.FullName).Replace('\', '/')
    if ($file.Attributes -band [System.IO.FileAttributes]::ReparsePoint) { Add-Problem "link in the package: $relative" }
    if ($file.PSIsContainer) { continue }
    if ($relative -eq 'package.json') { continue }
    $present[$relative] = $true
    if ($relative.Length -gt 140) { Add-Problem "path longer than 140 characters: $relative" }
    if (Test-Never $file.Name) { Add-Problem "file that must never ship: $relative" }
    if (-not $listed.ContainsKey($relative)) { Add-Problem "file not in package.json: $relative"; continue }
    $hash = (Get-FileHash -Algorithm SHA256 $file.FullName).Hash.ToLowerInvariant()
    if ($hash -ne $listed[$relative]) { Add-Problem "file changed since staging: $relative" }
    if ($file.Extension -in '.md', '.txt', '.json', '.py', '.qml', '.toml', '.cfg', '.ini', '.xml', '.html') {
        $text = Get-Content -Raw -LiteralPath $file.FullName
        if ($text -match '(?i)[a-z]:\\users\\|[a-z]:/users/|d:\\a\\plynth|d:/a/plynth') { Add-Problem "local path in text file: $relative" }
    }
}
foreach ($path in $listed.Keys) {
    if (-not $present.ContainsKey($path)) { Add-Problem "listed in package.json but missing: $path" }
}

# Every import of every program and library must resolve inside the package, to Windows or to the C++ runtime.
$system = Join-Path $env:SystemRoot 'System32'
$binaries = Get-ChildItem -Recurse -File $Stage -Include *.exe, *.com, *.dll
$names = @{}
foreach ($b in $binaries) { $names[$b.Name.ToLowerInvariant()] = $true }
foreach ($b in $binaries) {
    $relative = [System.IO.Path]::GetRelativePath($Stage, $b.FullName).Replace('\', '/')
    # The prebuilt Plynth Link module loads inside Unreal and imports Unreal's own modules, so only its build is checked.
    if ($relative -like 'unreal/PlynthLink/Prebuilt/*') {
        $output = & dumpbin /nologo /dependents $b.FullName
        $debug = @($output | Where-Object { $script:DebugRuntimeNames -contains $_.Trim().ToLowerInvariant() })
        if ($debug.Count -gt 0) { Add-Problem "$relative is a Debug build: it imports $($debug[0].Trim())" }
        $text = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($b.FullName))
        if ($text -match '[A-Za-z]:\\(Users|Projects)\\') { Add-Problem "$relative names a folder of the PC that built it" }
        continue
    }
    $output = & dumpbin /nologo /dependents $b.FullName
    if ($LASTEXITCODE -ne 0) { Add-Problem "dumpbin could not read $relative"; continue }
    $imports = $output | Where-Object { $_ -match '^\s+\S+\.(dll|DLL|exe)\s*$' } | ForEach-Object { $_.Trim() }
    foreach ($import in $imports) {
        $lower = $import.ToLowerInvariant()
        if ($script:DebugRuntimeNames -contains $lower) { Add-Problem "$relative is a Debug build: it imports $import"; continue }
        if ($names.ContainsKey($lower)) { continue }
        $runtime = $false
        foreach ($pattern in $script:RuntimeNames) { if ($lower -like $pattern) { $runtime = $true } }
        if ($runtime) { continue }
        if (Test-Path (Join-Path $system $import)) { continue }
        Add-Problem "$relative imports $import, which is not in the package or in Windows"
    }
}
$global:LASTEXITCODE = 0

# No key or signature file, no test server and no test key may ship. A release holds exactly the trusted keys.
foreach ($file in Get-ChildItem -Recurse -File $Stage) {
    $relative = [System.IO.Path]::GetRelativePath($Stage, $file.FullName).Replace('\', '/')
    $stream = [System.IO.File]::OpenRead($file.FullName)
    try {
        $head = New-Object byte[] 32
        $read = $stream.Read($head, 0, $head.Length)
    } finally { $stream.Dispose() }
    if ([System.Text.Encoding]::ASCII.GetString($head, 0, $read) -like 'untrusted comment:*') {
        Add-Problem "key or signature file in the package: $relative"
    }
}
$testKeys = @(Get-TestKeys $root)
$trusted = @(Get-TrustedKeys $root)
foreach ($b in $binaries) {
    $relative = [System.IO.Path]::GetRelativePath($Stage, $b.FullName).Replace('\', '/')
    $text = [System.Text.Encoding]::Latin1.GetString([System.IO.File]::ReadAllBytes($b.FullName))
    if ($text.Contains('cpp-httplib', [System.StringComparison]::Ordinal)) { Add-Problem "$relative holds the test server cpp-httplib" }
    foreach ($key in $testKeys) {
        if ($text.Contains($key, [System.StringComparison]::Ordinal)) { Add-Problem "$relative holds a test key: $key" }
    }
    if ($relative -eq 'plynth.exe') {
        foreach ($m in [regex]::Matches($text, 'RW[A-Za-z0-9+/]{54}')) {
            if ((Test-PublicKeyLine $m.Value) -and $trusted -notcontains $m.Value) { Add-Problem "plynth.exe holds a key that is not trusted: $($m.Value)" }
        }
        if ($Release) {
            foreach ($key in $trusted) {
                if (-not $text.Contains($key, [System.StringComparison]::Ordinal)) { Add-Problem "plynth.exe lacks the trusted key $key" }
            }
        }
    }
}

$logo =(Get-FileHash -Algorithm SHA256 (Join-Path $root 'app/resources/logo.png')).Hash.ToLowerInvariant()
$expected = (Get-Content (Join-Path $PSScriptRoot 'logo.sha256') -TotalCount 1).Trim().ToLowerInvariant()
if ($logo -ne $expected) { Add-Problem 'app/resources/logo.png differs from the recorded hash' }

if ($problems.Count -gt 0) {
    "The package check found $($problems.Count) problems." | Out-File -FilePath $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
    exit 1
}
"Package check passed: $($present.Count) files, $(@($binaries).Count) programs and libraries."
