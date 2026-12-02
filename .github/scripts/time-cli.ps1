param(
    [Parameter(Mandatory)][string]$Package,
    [int]$Runs = 15,
    [int]$AllowedExtraMs = 100
)

# Times "version" through plynth.com and through plynth.exe, prints both, and fails when the launcher adds
# more than the allowed time on top of the program it starts.
$ErrorActionPreference = 'Stop'
$config = Join-Path ([IO.Path]::GetTempPath()) 'plynth-time-cli'
New-Item -ItemType Directory -Force $config | Out-Null
$env:PLYNTH_CONFIG_DIR = $config

# Median milliseconds of several runs of one program.
function Measure-Start([string]$program) {
    $times = @()
    foreach ($i in 0..$Runs) {
        $info = New-Object Diagnostics.ProcessStartInfo $program, 'version'
        $info.UseShellExecute = $false
        $info.RedirectStandardOutput = $true
        $info.CreateNoWindow = $true
        $watch = [Diagnostics.Stopwatch]::StartNew()
        $process = [Diagnostics.Process]::Start($info)
        $null = $process.StandardOutput.ReadToEnd()
        $process.WaitForExit()
        $watch.Stop()
        if ($process.ExitCode -ne 0) { throw "$program version exited with $($process.ExitCode)" }
        if ($i -gt 0) { $times += $watch.Elapsed.TotalMilliseconds }
    }
    $sorted = $times | Sort-Object
    return [math]::Round($sorted[[int]($sorted.Count / 2)], 1)
}

$exe = Measure-Start (Join-Path $Package 'plynth.exe')
$com = Measure-Start (Join-Path $Package 'plynth.com')
$line = "plynth.exe version: $exe ms. plynth.com version: $com ms. Launcher adds $([math]::Round($com - $exe, 1)) ms (median of $Runs runs)."
Write-Host $line
if ($env:GITHUB_STEP_SUMMARY) {
    "### Command line start time" | Out-File -FilePath $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
    "" | Out-File -FilePath $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
    $line | Out-File -FilePath $env:GITHUB_STEP_SUMMARY -Append -Encoding utf8
}
if (($com - $exe) -gt $AllowedExtraMs) {
    throw "plynth.com adds more than $AllowedExtraMs ms to plynth.exe"
}
