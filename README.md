# LogManager

**A single-machine, offline desktop log analyzer for Windows, built with C++17, Qt 6 Widgets, MinGW, and SQLite's C API.** Point it at a log file or folder; there is no backend or ingestion service to deploy.

LogManager parses common text, JSON, CSV, custom-regex, and GIN access-log formats, then keeps searchable records in a local SQLite database. The project focuses on the parts that make a desktop log tool useful under load: incremental monitoring, indexed queries, trace correlation, and explicit performance measurements.

## Features

- Browse logs in a paged table with level, module, time, and text filters; search uses SQLite FTS5 with a `LIKE` fallback.
- Follow one file or monitor a directory. Detect append, truncate, replacement, and deletion/recreation; resume directory tails from a `.meta` snapshot and re-ingest a changed file once.
- Correlate records by `trace_id`, with a trace table and a Gantt-style waterfall showing spans and their relative timing.
- View per-minute severity trends and receive configurable system-tray alerts for recent ERROR/FATAL volume.
- Parse GIN access-log lines and surface malformed lines and parse errors to the user.
- Group matching messages on demand. Clustering normalizes variable values at read time, adds no schema or index, and lazily pages matching records under each template.

## Screenshots

The committed screenshots show the table, live monitoring, archive cleanup, search, trace correlation, trends, and tray alerts.

![One million row table](docs/screenshots/1m-table.png)

![Live file monitoring](docs/screenshots/live-monitor.png)

![Archive cleanup](docs/screenshots/archive-cleanup.png)

![Search and filters](docs/screenshots/search-filter.png)

![Trace correlation](docs/screenshots/trace-view.png)

![Severity trend](docs/screenshots/trend.png)

![Tray alert](docs/screenshots/tray-alert.png)

The trace-waterfall and cluster views do not have committed images yet. The Contributing note below gives exact steps to capture them from the running application; no placeholder images are included.

## Architecture and threading

```text
Single-file monitor ─┐
                     ├─ worker thread ─ parse / one SQLite writer
Directory monitor ───┘        │
   RDCW + 2 s poll fallback   └─ queued Qt signals ─> UI thread
   .meta resume snapshot                               │
                                                       ├─ paged SQL reads
                                                       ├─ incremental table append
                                                       └─ statistics refreshed every 250 ms
```

`LogMonitor` follows one file. `DirectoryMonitor` watches a directory with Windows `ReadDirectoryChangesW` and a two-second polling fallback, and persists a `.meta` snapshot so it can resume file offsets after restart. Monitor work and SQLite writes stay off the UI thread; queued signals carry state and append notifications back to the UI.

`LogTableModel` appends live records with `beginInsertRows` / `endInsertRows`. It does not reset or repaint the full table for each append. A 250 ms coalescing timer batches statistics refreshes while keeping the visible row count current. Table pages and filters are read from the local SQL data source.

## Storage design

SQLite stores records in a `logs` table, maintains a content-backed FTS5 index for message search, and uses B-tree indexes including `idx_trace` for trace lookups. The SQLite C API keeps storage reusable from the GUI, headless commands, and tests without a Qt SQL driver.

For a successful bulk import, the importer temporarily drops the FTS synchronization triggers and secondary timestamp/level/module indexes, inserts records in batches, then rebuilds FTS and the B-tree indexes. This trades index consistency during the import window for faster initial ingestion; queries should begin after the import completes. Schema initialization uses idempotent checks and migrations, so opening an older database adds missing columns/indexes and rebuilds the FTS definition without requiring a separate migration command.

Clustering is deliberately read-time work: it streams matching `(id, message)` pairs through the same normalizer used by the dialog, then pages records for each group. It does not add a table, column, trigger, or index. The synchronous scan is capped at 200,000 rows; an already-open dialog is a snapshot, so reopen it to see newly monitored rows.

## Performance and reproducible checks

These figures are local observations, not hardware-independent guarantees.

| Check | Result | How it was measured |
|---|---:|---|
| 1M-row trace import | 11.1 s | `--trace-bench` on Windows, MinGW 13.1 Release, the developer machine with 15.37 GB RAM and a D: drive, 2026-12-16; includes FTS rebuild. |
| Single trace lookup | 31 ms (target <1 s) | Same `--trace-bench` run and database, querying a trace with 100 distinct trace IDs under the benchmark's limit-10 query. |
| Cluster fixture | 12 rows → 2 templates | `--cluster-smoke` over the checked-in deterministic access-message fixture; see the demo command below. |
| Directory DB cluster scan | 14 rows → 13 templates | Ran `--cluster-smoke` against the pre-existing local directory-monitor database; it completed trivially at this size, so this is a smoke observation rather than a throughput benchmark. The dialog caps scans at 200,000 rows. |
| Trace waterfall render | Pass | `--trace-smoke` with Qt's offscreen platform plugin; it verifies a nonblank waterfall render and dialog close. |

The 1 GB resource-constrained performance test remains frozen and unverified. The input reader's final parsed record collection still grows with the number of records, even though file decoding is chunked.

## Build and test

### Windows (Qt 6 / MinGW 13.1)

Install Qt 6 Widgets, Ninja, CMake, and the vcpkg dependencies listed by the repository. The local setup uses the Qt-bundled MinGW and CMake paths below; `build/` is the existing build directory.

```powershell
$env:PATH = "D:\Software\Edit\Qt\Tools\mingw1310_64\bin;" + $env:PATH
& 'D:\Software\Edit\Cmake\bin\cmake.exe' --preset dev-mingw
& 'D:\Software\Edit\Cmake\bin\cmake.exe' --build build --parallel 2
ctest --test-dir build --output-on-failure
```

If vcpkg manifest installation is blocked by its lock, configure with `-DVCPKG_MANIFEST_INSTALL=OFF` and use the already-installed dependencies:

```powershell
& 'D:\Software\Edit\Cmake\bin\cmake.exe' --preset dev-mingw -DVCPKG_MANIFEST_INSTALL=OFF
```

### Linux and CI

GitHub Actions configures Ubuntu with Qt 6, Ninja, and the repository's pinned vcpkg baseline. To reproduce that build locally, install Qt 6 Widgets and bootstrap vcpkg first:

```bash
export VCPKG_ROOT="$HOME/vcpkg"
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
  -DVCPKG_TARGET_TRIPLET=x64-linux \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

The current suite has **13/13 passing CTest targets**. CI also builds and runs all 13 GoogleTest targets under AddressSanitizer.

### Headless commands

```powershell
New-Item -ItemType Directory -Force testdata/generated | Out-Null
./build/gen_logs.exe 1000000 --trace | Out-File -Encoding ascii testdata/generated/trace_1m.log
./build/LogManager.exe --trace-bench testdata/generated/trace_1m.log
./build/LogManager.exe --index testdata/cluster_uvicorn.log
./build/LogManager.exe --cluster-smoke index_cache/cluster_uvicorn.db
$env:QT_QPA_PLATFORM = "offscreen"
./build/LogManager.exe --trace-smoke
```

The cluster fixture command prints `cluster-smoke: 12 rows -> 2 templates` and returns a failure status if it finds no reduction. The trace command exercises the actual waterfall dialog and widget offscreen. The all-in-one feature demo also runs the cluster check:

```powershell
.\scripts\demo_features.ps1 -Build -CloseAfter 120
```

## Contributing

Run the 13 CTest targets before submitting changes. When adding a GoogleTest target, update the explicit target list in `.github/workflows/ci.yml`'s AddressSanitizer job; the current list matches CMake.

To create the two remaining real screenshots on Windows:

1. Run `./scripts/demo_features.ps1 -CloseAfter 0`. In the demo window, select a row containing `trace_id`, click the trace toolbar action, and capture the waterfall above the trace table. Save the capture as `docs/screenshots/trace-waterfall.png`.
2. Launch `./build/LogManager.exe`, click **打开文件**, and choose `testdata/cluster_uvicorn.log`. After indexing completes, click **聚类...**, expand the `10x` and `2x` groups, and capture the template rows with their loaded log records. Save it as `docs/screenshots/cluster-view.png`.

Use a real application capture (for example, Windows Snipping Tool) after the widgets have finished rendering. The offscreen waterfall smoke is a rendering check, not a screenshot export.

## Known limits

- GIN-shaped access lines without a timestamp remain parse errors by design; no ingest-time timestamp fallback is added.
- Clustering is a synchronous snapshot capped at 200,000 filtered rows. Reopen the dialog to include new records.
- The 1 GB performance run remains unverified under the available machine resources.

## License

MIT. See [LICENSE](LICENSE).
