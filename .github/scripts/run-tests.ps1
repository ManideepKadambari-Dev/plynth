param(
    [Parameter(Mandatory)][ValidateSet('debug', 'release')][string]$Preset,
    [Parameter(Mandatory)][string]$LogFolder,
    [int]$Shard = 0,
    [int]$ShardCount = 1,
    [string]$TestDir = (Join-Path $env:GITHUB_WORKSPACE 'out/build/msvc')
)

$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $LogFolder | Out-Null
$sharded = $ShardCount -gt 1
$suffix = if ($sharded) { "$Preset-$Shard" } else { $Preset }
$config = if ($Preset -eq 'debug') { 'Debug' } else { 'Release' }
$log = Join-Path $LogFolder "ctest-$suffix.log"
$junit = Join-Path $LogFolder "ctest-$suffix.xml"
$title = if ($Preset -eq 'debug') { 'Debug tests' } else { 'Release tests' }
if ($sharded) { $title += " (part $($Shard + 1) of $ShardCount)" }

# Sorts a CTest result word into failed, timed out, not run or crashed.
function Get-Kind([string]$status, [string]$output) {
    if ($status -eq 'Failed') {
        if ($output -match 'fatal error condition|SIGSEGV|SIGABRT|EXCEPTION_ACCESS_VIOLATION|Stack overflow') { return 'crashed' }
        return 'failed'
    }
    if ($status -eq 'Timeout') { return 'timed out' }
    if ($status -in 'Not Run', 'notrun', 'Disabled', 'BAD_COMMAND') { return 'not run' }
    if ($status -match 'SEGFAULT|ILLEGAL|INTERRUPT|NUMERICAL|OTHER_FAULT|Exception|aborted') { return 'crashed' }
    return 'other, see the log'
}

# Reads the failing tests from the JUnit file CTest writes, or from its log when that file is missing.
function Get-Problems {
    $found = @()
    if (Test-Path $junit) {
        [xml]$xml = Get-Content -Raw $junit
        foreach ($case in $xml.SelectNodes('//testcase')) {
            $status = $case.GetAttribute('status')
            if ($status -eq 'run') { continue }
            $node = $case.SelectSingleNode('failure|skipped')
            $word = if ($node) { $node.GetAttribute('message') } else { $status }
            $output = $case.SelectSingleNode('system-out')
            $text = if ($output) { $output.InnerText } else { '' }
            $kind = if ($word -match 'SKIP') { 'skipped' } elseif ($status -in 'notrun', 'disabled') { 'not run' } else { Get-Kind $word $text }
            $found += [pscustomobject]@{ Name = $case.GetAttribute('name'); Status = $word; Kind = $kind }
        }
        return $found
    }
    if (-not (Test-Path $log)) { return $found }
    $inList = $false
    foreach ($line in Get-Content $log) {
        if ($line -match '^The following tests FAILED:') { $inList = $true; continue }
        if (-not $inList) { continue }
        if ($line -match '^\s*\d+\s+-\s+(.+?)\s+\(([^)]+)\)\s*$') {
            $found += [pscustomobject]@{ Name = $Matches[1]; Status = $Matches[2]; Kind = Get-Kind $Matches[2] '' }
        } elseif ($line.Trim()) {
            $inList = $false
        }
    }
    return $found
}

# Writes the summary and the result file, then ends with the given code.
function Write-Result([string[]]$lines, [int]$code) {
    $lines | Out-File -FilePath $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
    $lines[2..($lines.Count - 1)] | Out-File -FilePath (Join-Path $LogFolder "result-$suffix.txt") -Encoding utf8
    exit $code
}

# Every test blender/CMakeLists.txt registers is named blender_, and the real Unreal test unreal_. The labels cannot
# be used: with tags as labels, the core tests tagged [blender] or [unreal] carry them too.
# The sweeps that build a turned plan at every degree take about ten minutes in Debug on a hosted runner.
$timeout = if ($Preset -eq 'debug') { '1500' } else { '600' }
# A full run starts the big Catch programs in batches (label shard). A filtered run picks single cases (label case).
$filtered = [bool]($env:TEST_FILTER -or $env:TEST_LABELS)
$leftOut = if ($filtered) { 'shard' } else { 'case' }
$select = @('-E', '^(blender|unreal)_', '-LE', "^(gpu|$leftOut)$")
# The filter comes from the environment so its text is never part of a script line.
if ($env:TEST_FILTER) { $select += @('-R', $env:TEST_FILTER) }
if ($env:TEST_LABELS) { $select += @('-L', $env:TEST_LABELS) }
$started = Get-Date

if ($sharded) {
    # Every shard lists the same tests in the same order and works out the same split, then runs its own part.
    # CTest numbers and listing order can differ between calls, so the split works on sorted unique names
    # and each part passes its names in a file.
    # The slow sweeps weigh as much as many ordinary tests, so each shard gets one or two of them, a batch of
    # Catch cases weighs about a fifth of a sweep, and the plain Python tests share one fixture, so they stay
    # together in the first shard.
    $listing = @(& ctest --test-dir $TestDir -C $config -N @select)
    if ($LASTEXITCODE -ne 0) { throw "listing the tests failed with code $LASTEXITCODE" }
    $tests = @()
    foreach ($line in $listing) {
        if ($line -match '^\s*Test\s+#(\d+):\s*(.+?)\s*$') { $tests += [pscustomobject]@{ Number = [int]$Matches[1]; Name = $Matches[2] } }
    }
    if ($tests.Count -eq 0) {
        if ($Shard -eq 0 -and -not $filtered) { throw 'CTest listed no tests' }
        Write-Result @("### $title", '', 'No tests match the filter in this build.', '') 0
    }
    $load = New-Object 'double[]' $ShardCount
    $mine = New-Object System.Collections.Generic.List[string]
    $tests = @($tests | Sort-Object Name -Unique)
    $slow = @($tests | Where-Object { $_.Name -match 'turned.*at every degree' } | Sort-Object Name)
    $python = @($tests | Where-Object { $_.Name -like 'python_*' })
    $rest = @($tests | Where-Object { $_.Name -notmatch 'turned.*at every degree' -and $_.Name -notlike 'python_*' })
    foreach ($t in $python) { $load[0] += 1; if ($Shard -eq 0) { $mine.Add($t.Name) } }
    $weight = @{}
    foreach ($t in $slow) { $weight[$t.Name] = 150.0 }
    foreach ($t in $rest) { if ($t.Name -match '_shard_\d+$') { $weight[$t.Name] = 30.0 } }
    foreach ($t in @($slow) + @($rest)) {
        $w = if ($weight.ContainsKey($t.Name)) { $weight[$t.Name] } else { 1.0 }
        $best = 0
        for ($i = 1; $i -lt $ShardCount; $i++) { if ($load[$i] -lt $load[$best]) { $best = $i } }
        $load[$best] += $w
        if ($best -eq $Shard) { $mine.Add($t.Name) }
    }
    Write-Host "This part runs $($mine.Count) of $($tests.Count) tests, $(@($slow | Where-Object { $mine.Contains($_.Name) }).Count) of them slow sweeps."
    if ($mine.Count -eq 0) { Write-Result @("### $title", '', 'No tests fall in this part.', '') 0 }
    $nameFile = Join-Path $LogFolder "tests-$suffix.txt"
    [System.IO.File]::WriteAllLines($nameFile, [string[]]$mine)
    $arguments = @('--test-dir', $TestDir, '-C', $config, '--output-on-failure') + $select +
        @('--tests-from-file', $nameFile)
} else {
    $presetName = if ($filtered) { "$Preset-case" } else { $Preset }
    $arguments = @('--preset', $presetName) + $select
}
$arguments += @('--timeout', $timeout, '--no-tests=error', '-j', [string][Environment]::ProcessorCount,
                '--output-log', $log, '--output-junit', $junit)
& ctest @arguments
$code = $LASTEXITCODE

$lastTest = Join-Path $TestDir 'Testing/Temporary/LastTest.log'
if (Test-Path $lastTest) { Copy-Item $lastTest (Join-Path $LogFolder "LastTest-$suffix.log") }

# Each batch writes a Catch JUnit report next to its program. The ones this run wrote go to the logs, and their
# failed cases are listed by name with the file and line, since CTest only knows the batch.
$caseReports = @(Get-ChildItem -Recurse -File -Filter '*_shard_*.xml' $TestDir -ErrorAction SilentlyContinue |
    Where-Object { $_.Directory.Name -eq $config -and $_.LastWriteTime -ge $started })
$caseTotals = @{ passed = 0; failed = 0; skipped = 0 }
$caseProblems = @()
if ($caseReports.Count -gt 0) {
    $reportFolder = Join-Path $LogFolder "catch-$suffix"
    New-Item -ItemType Directory -Force $reportFolder | Out-Null
    foreach ($report in $caseReports) {
        Copy-Item $report.FullName $reportFolder
        $batch = $report.BaseName
        try { [xml]$xml = Get-Content -Raw $report.FullName } catch {
            $caseProblems += [pscustomobject]@{ Name = "$batch (its report is cut short, see the log)"; Status = 'no report'; Kind = 'crashed' }
            continue
        }
        foreach ($case in $xml.SelectNodes('//testcase')) {
            $failure = $case.SelectSingleNode('failure|error')
            if ($case.SelectSingleNode('skipped')) { $caseTotals.skipped++; continue }
            if (-not $failure) { $caseTotals.passed++; continue }
            $caseTotals.failed++
            $where = if ($failure.InnerText -match 'at (\S+\(\d+\))') { " at $($Matches[1])" } else { '' }
            $caseProblems += [pscustomobject]@{ Name = "$($case.GetAttribute('name'))$where, in $batch"; Status = $failure.GetAttribute('type'); Kind = 'failed' }
        }
    }
}

$total = $null
if (Test-Path $log) {
    $total = Get-Content $log | Select-String -Pattern '\d+% tests passed(?:, (\d+) tests? failed)? out of (\d+)' | Select-Object -Last 1
}
$problems = @(Get-Problems)
$lines = @("### $title", '')
if ($total) {
    # CTest leaves out the failed part when nothing failed, and counts skipped tests as passed.
    $groups = $total.Matches[0].Groups
    $failedCount = if ($groups[1].Success) { [int]$groups[1].Value } else { 0 }
    $count = [int]$groups[2].Value
    $skipped = @($problems | Where-Object Kind -eq 'skipped').Count
    $lines += "$($count - $failedCount - $skipped) of $count passed."
} else {
    $lines += "CTest ended with code $code before it printed a total. See the test-logs artifact."
}
if ($caseReports.Count -gt 0) {
    $lines += "In the $($caseReports.Count) batches of Catch cases: $($caseTotals.passed) passed, $($caseTotals.failed) failed, $($caseTotals.skipped) skipped. Catch counts each section of a case."
}
if ($filtered) { $lines += 'Only tests matching the filter ran.' }
$problems += $caseProblems
if ($problems.Count -gt 0) {
    $groups = $problems | Group-Object Kind | ForEach-Object { "$($_.Count) $($_.Name)" }
    $lines += ($groups -join ', ') + '.'
    $lines += ''
    $lines += '| Test | Result | CTest status |'
    $lines += '|---|---|---|'
    foreach ($p in ($problems | Sort-Object Kind, Name | Select-Object -First 300)) {
        $name = $p.Name -replace '\|', '\|'
        $lines += "| $name | $($p.Kind) | $($p.Status) |"
    }
    if ($problems.Count -gt 300) { $lines += '' ; $lines += "$($problems.Count - 300) more are in the test-logs artifact." }
}
$lines += ''
Write-Result $lines $code
