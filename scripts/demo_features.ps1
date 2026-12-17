# One-click demo: build, generate trace/trend data, verify clustering headlessly,
# then open LogManager with freshly generated data.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\demo_features.ps1 [-Build] [-CloseAfter 120]
#
# What it does:
#   1. (with -Build) cmake --build build
#   2. testdata\generated\demo_recent.log  = --recent --trace 600  (last-5-min timestamps -> trend + alerts)
#   3. testdata\generated\demo_trace.log   = --trace 300          (100 distinct trace ids -> trace view)
#   4. Import both into SQLite (index_cache\demo_*.db) - import itself proves the trace data path
#   5. Headless --trend query sanity check
#   6. Import a checked-in Uvicorn-shaped access fixture and run --cluster-smoke
#   7. Open the GUI on demo_recent.log; auto-close after -CloseAfter seconds (0 = keep open)

param(
    [switch]$Build,
    [int]$CloseAfter = 120
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

# Put the Qt-bundled MinGW 13.1 runtime at the FRONT of PATH so any exe launched
# from this script (LogManager.exe, gen_logs.exe, live_writer.exe) resolves its
# C++ runtime to the matching libstdc++-6.dll even if a foreign toolchain
# (e.g. C:\mingw64 with GCC 15.2) is earlier in the user's PATH. The exes also
# carry these DLLs in their own build\ directory (CMake POST_BUILD copy), but
# a script-level prefix keeps the headless steps deterministic too.
if (Test-Path "D:\Software\Edit\Qt\Tools\mingw1310_64\bin\libstdc++-6.dll") {
    $env:PATH = "D:\Software\Edit\Qt\Tools\mingw1310_64\bin;" + $env:PATH
}

if ($Build) {
    & cmake --build build
    if ($LASTEXITCODE -ne 0) { Write-Host "build failed" -ForegroundColor Red; exit 1 }
}

$gen = "build\gen_logs.exe"
$lm  = "build\LogManager.exe"
if (-not (Test-Path $gen) -or -not (Test-Path $lm)) {
    Write-Host "Missing gen_logs or LogManager under build\ - run with -Build first." -ForegroundColor Red
    exit 1
}

New-Item -ItemType Directory -Force -Path "testdata\generated" | Out-Null

# 1) trend + tray alerts demo data: 600 rows spread over the last 5 minutes,
#    levels cycled TRACE..FATAL so the chart shows all lanes and the default
#    alert threshold (ERROR+FATAL >= 10 in the last minute) fires.
& $gen --recent --trace 600 | Out-File -Encoding ascii "testdata\generated\demo_recent.log"
Write-Host "Generated testdata\generated\demo_recent.log (timestamps in the last 5 minutes)"

# 2) trace link view demo data: 300 rows with 100 distinct trace ids.
& $gen --trace 300 | Out-File -Encoding ascii "testdata\generated\demo_trace.log"
Write-Host "Generated testdata\generated\demo_trace.log (100 distinct trace ids)"

# 3) import both; the import builds the trace_id column + FTS index.
# A GUI left open from a previous run holds read connections on these dbs; the
# writer has a 5s busy timeout, but if the very first import still loses a race,
# settle for 3s and retry once. On failure the full import output is printed so
# the actual error (usually "database is locked") is visible.
foreach ($demo in @("demo_recent", "demo_trace")) {
    $file = "testdata\generated\$demo.log"
    $out = & $lm --index $file 2>&1
    if ($LASTEXITCODE -ne 0) {
        Write-Host ("First import of " + $file + " failed, retrying after 3s:")
        $out | ForEach-Object { Write-Host $_ }
        Start-Sleep -Seconds 3
        $out = & $lm --index $file 2>&1
        if ($LASTEXITCODE -ne 0) {
            $out | ForEach-Object { Write-Host $_ }
            Write-Host ("import of " + $file + " failed (exit " + $LASTEXITCODE + ")") -ForegroundColor Red
            exit 1
        }
    }
    Write-Host ("Imported " + $file)
}

# 4) headless sanity check: same per-minute query the trend dialog runs.
& $lm --trend "index_cache\demo_recent.db" 5
if ($LASTEXITCODE -ne 0) { Write-Host "--trend query failed" -ForegroundColor Red; exit 1 }

# 5) Deterministic access-log cluster fixture. The envelope is the application's
#    standard timestamp/level/module format; each message is Uvicorn-shaped.
$clusterFixture = "testdata\cluster_uvicorn.log"
$clusterImport = & $lm --index $clusterFixture 2>&1
if ($LASTEXITCODE -ne 0) {
    $clusterImport | ForEach-Object { Write-Host $_ }
    Write-Host "cluster fixture import failed" -ForegroundColor Red
    exit 1
}
Write-Host ("Imported " + $clusterFixture)
& $lm --cluster-smoke "index_cache\cluster_uvicorn.db"
if ($LASTEXITCODE -ne 0) { Write-Host "--cluster-smoke failed" -ForegroundColor Red; exit 1 }

# 6) GUI: open demo_recent.log. While it is up you can:
#   - click the trend toolbar button and pick "last 5 minutes" (trend dialog)
#   - select any row carrying a trace id and click the trace toolbar button (trace chain dialog)
#   - open the tray icon menu to change the alert threshold; a balloon pops when it fires
Write-Host ("Opening GUI, auto-close after " + $CloseAfter + " seconds - screenshot now:")

if ($CloseAfter -le 0) {
    & $lm "testdata\generated\demo_recent.log"
} else {
    $proc = Start-Process -FilePath $lm -ArgumentList "testdata\generated\demo_recent.log" -PassThru
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.Elapsed.TotalSeconds -lt $CloseAfter) {
        Start-Sleep -Seconds 1
        $live = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
        if (-not $live) { break }
    }
    $live = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
    if ($live) {
        $live | Stop-Process
        Write-Host ("Auto-closed the GUI after " + $CloseAfter + " seconds.")
    }
}
