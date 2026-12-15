param(
    [int]$Samples = 30,
    [int]$IntervalMs = 200,
    [int]$TargetP95Ms = 1000,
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
# .NET Framework's process wrapper can report a null exit code for redirected
# child processes under Windows PowerShell 5.1, so verify liveness by PID
# instead of trusting the wrapper's ExitCode property.
$monitorGone = $false
for ($i = 0; $i -lt 300; $i++) {
    if (-not (Get-Process -Id $monitor.Id -ErrorAction SilentlyContinue)) { $monitorGone = $true; break }
    Start-Sleep -Milliseconds 100
}

$output = Get-Content -LiteralPath $stdoutPath -Raw
Write-Output $output.TrimEnd()
$diagnostics = Get-Content -LiteralPath $stderrPath -Raw -ErrorAction SilentlyContinue
if ($diagnostics) { Write-Output $diagnostics.TrimEnd() }
if ($writer.ExitCode -ne 0) {
    throw "tail latency process failed (writer=$($writer.ExitCode))"
}
if (-not $monitorGone) {
    Write-Output 'monitor did not finish within 30s; killing it'
    Stop-Process -Id $monitor.Id -Force -ErrorAction SilentlyContinue
    throw 'monitor did not finish within 30s'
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
if ($p95 -ge $TargetP95Ms) {
    throw "P95 latency target missed: ${p95} ms (target ${TargetP95Ms} ms)"
}
Write-Output ("Watcher={0}; latency check: samples={1}, P50={2} ms, P95={3} ms (< {4} ms)" -f $Watcher, $sampleCount, ([regex]::Match($output, 'Capture latency P50 ms: ([0-9]+(?:\.[0-9]+)?)').Groups[1].Value), $p95, $TargetP95Ms)
