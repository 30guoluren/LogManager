param(
    [int]$Samples = 30,
    [int]$IntervalMs = 200,
    [ValidateSet('rdcw', 'polling')]
    [string]$Watcher = 'rdcw'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$logPath = Join-Path $env:TEMP 'logmanager-tail-latency.log'
$stdoutPath = Join-Path $env:TEMP 'logmanager-tail-latency.out'
$stderrPath = Join-Path $env:TEMP 'logmanager-tail-latency.err'
$duration = [Math]::Ceiling(($Samples * $IntervalMs) / 1000.0) + 3
$monitorArgs = @('--tail-live', $logPath, $duration)
if ($Watcher -eq 'polling') { $monitorArgs += '--polling' }

Remove-Item -LiteralPath $logPath, $stdoutPath, $stderrPath -Force -ErrorAction SilentlyContinue
New-Item -ItemType File -Path $logPath -Force | Out-Null

$monitor = Start-Process -FilePath (Join-Path $root 'build/LogManager.exe') `
    -ArgumentList $monitorArgs `
    -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath -PassThru
Start-Sleep -Milliseconds 200

$writer = Start-Process -FilePath (Join-Path $root 'build/live_writer.exe') `
    -ArgumentList @($logPath, $IntervalMs, $Samples, '--timestamp-marker') -PassThru -Wait
$monitor.WaitForExit()

$output = Get-Content -LiteralPath $stdoutPath -Raw
Write-Output $output.TrimEnd()
$diagnostics = Get-Content -LiteralPath $stderrPath -Raw -ErrorAction SilentlyContinue
if ($diagnostics) { Write-Output $diagnostics.TrimEnd() }
if ($writer.ExitCode -ne 0 -or $monitor.ExitCode -ne 0) {
    throw "tail latency process failed (writer=$($writer.ExitCode), monitor=$($monitor.ExitCode))"
}

$sampleMatch = [regex]::Match($output, 'Capture latency samples: ([0-9]+)')
$p95Match = [regex]::Match($output, 'Capture latency P95 ms: ([0-9]+(?:\.[0-9]+)?)')
if (-not $sampleMatch.Success -or -not $p95Match.Success) {
    throw 'tail-live did not report capture latency samples and P95'
}
$sampleCount = [int]$sampleMatch.Groups[1].Value
$p95 = [double]$p95Match.Groups[1].Value
if ($sampleCount -lt [Math]::Max(5, [Math]::Floor($Samples * 0.8))) {
    throw "too few latency samples: $sampleCount"
}
if ($p95 -ge 1000) {
    throw "P95 latency target missed: ${p95} ms"
}
Write-Output ("Watcher={0}; latency check: samples={1}, P50={2} ms, P95={3} ms (< 1000 ms)" -f $Watcher, $sampleCount, ([regex]::Match($output, 'Capture latency P50 ms: ([0-9]+(?:\.[0-9]+)?)').Groups[1].Value), $p95)
