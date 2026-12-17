# LogManager

基于 C++17 和 Qt Widgets 的日志查看、解析、索引与实时监控工具，面向多格式日志的日常排查和简历项目展示。

## 功能

- 解析文本、JSON、CSV、自定义正则表达式四种日志格式。
- BOM 检测、UTF-8 统一和 Windows GBK 转码。
- SQLite 分页查询、等级/模块筛选、时间范围查询和 FTS5 全文检索。
- 类似 `tail -f` 的实时监控：追加、截断、替换、删除恢复和自动解析。
- Qt Widgets 表格界面，支持搜索、筛选、跟随底部和上翻暂停跟随。
- 按时间范围导出并清理日志归档。
- `spdlog` 文件/滚动日志、GoogleTest 回归测试、无头自检与性能基准入口。

v2.0 新增：

- **目录级多文件监控**：按 glob 枚举目录内日志，逐文件 `tail -F`（快照断点续读、
  文件增删跟踪），`--tail-live-dir` 提供无头入口。
- **trace_id 链路关联**：解析时自动提取 `trace_id=` / `traceid:` / `trace_id:` 标记
  （或正则捕获组映射），入库后按 trace 聚合查看整条链路，支持复制/导出。
- **日志趋势图**：按分钟聚合六个等级的直方图，最近 1/5/15/60 分钟可切换。
- **托盘告警**：常驻系统托盘，最近 1 分钟 ERROR+FATAL 超过阈值（可配 10/50/100）
  时弹气泡通知，5 分钟静默防抖。

## 界面截图

![1M 表格与统计](docs/screenshots/1m-table.png)

1M 行日志表格与统计信息展示。

![实时监控](docs/screenshots/live-monitor.png)

实时监控跟随追加内容。

![归档清理](docs/screenshots/archive-cleanup.png)

按时间范围执行归档清理。

![搜索与筛选](docs/screenshots/search-filter.png)

搜索与等级筛选叠加使用。

![trace 链路](docs/screenshots/trace-view.png)

选中带 trace_id 的行后按 trace 聚合查看整条链路。

![日志趋势](docs/screenshots/trend.png)

按分钟聚合的等级趋势直方图（最近 5 分钟窗口）。

![托盘告警](docs/screenshots/tray-alert.png)

系统托盘图标与告警阈值菜单。

## 架构与线程模型

```text
                         monitor worker thread
文件 --RDCW 通知/轮询兜底--> FileTailers --> LogMonitor/DirectoryMonitor --解析/单写者--> SQLite
                                                        |
                                                        v
                         UI main thread              SqlLogSource
                         (只读查询)                       |
                                                        v
                                                   QTableView

追加/截断/替换状态 -------------------------------> Qt queued signal -> 状态栏/模型增量插入
```

打开文件时由 `LogReader` 完成导入；实时阶段由 `LogMonitor`（单文件）或
`DirectoryMonitor`（目录内逐文件 `FileTailer` 映射）独占写入 SQLite，UI 主线程只通过
`SqlLogSource` 分页读取和刷新模型。单写者模型减少 SQLite 写并发和 UI 线程阻塞，
跨线程状态通过 Qt queued signal 传递；监控追加走 `beginInsertRows` 增量插入，
不做全表 reset，避免大批量追加时整表重绘。

## 目录结构

| 路径 | 职责 |
|---|---|
| `include/core` | 日志记录、文件读取、编码、tailer、监控接口 |
| `include/parser` | 日志格式、解析器和过滤器接口 |
| `include/storage` | SQLite 封装、日志存储、归档和 SQL 数据源接口 |
| `src/core` | 文件读取、编码转换、增量跟踪和监控线程实现 |
| `src/parser` | 文本/JSON/CSV/正则解析与过滤实现 |
| `src/storage` | sqlite3 C API、FTS5、分页查询和归档实现 |
| `src/logger` | spdlog 日志封装 |
| `ui` | `QMainWindow`、表格模型、过滤和实时刷新 |
| `app` | GUI 与无头命令行入口 |
| `tests` | GoogleTest 单元及存储/文件跟踪测试 |
| `tools/live_writer` | 生成实时日志以验证 tail 延迟和滚动 |
| `tools/gen_logs` | 生成指定行数/字节数的测试日志；`--trace` 附加随机 trace_id，`--recent` 把时间戳落在最近几分钟（演示趋势/告警用） |
| `scripts` | 构建、延迟测量、性能脚本；`demo_features.ps1` 一键生成演示数据并打开 GUI（trace 链路 / 趋势 / 托盘告警截图入口） |
| `testdata` | 小样例与异常输入；1M 基线可用 `tools/gen_logs` 生成（已 gitignore） |

## 构建

### Windows

项目已固化 Qt 6.11.1、Qt MinGW 13.1、Ninja、vcpkg `x64-mingw-static` 和工具链路径。直接运行：

```powershell
.\scripts\build.bat
```

脚本会先把 `D:\Software\Edit\Qt\Tools\mingw1310_64\bin` 加入 `PATH`，再配置并构建 Release 目标。需要预先安装 Qt、CMake、Ninja 和 vcpkg 依赖。

### Linux/macOS

安装 Qt 6 Widgets、CMake、Ninja、编译器和 vcpkg 后，使用标准 vcpkg 工具链变量：

```bash
export VCPKG_ROOT="$HOME/vcpkg"
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

若 Qt 不在系统默认路径，额外设置 `CMAKE_PREFIX_PATH` 指向 Qt 安装目录。Windows 的 `CMakeLists.txt` 保留本地开发路径，跨平台 CI 路径探测属于后续工作。

## 测试

```powershell
ctest --test-dir build --output-on-failure
```

当前回归结果为 10/10 通过。静态检查配置位于根目录 `.clang-tidy`，检查范围为 `include/src/ui/app`，不纳入 `tests/tools`。

### GitHub Actions CI

`.github/workflows/ci.yml` 在每次 push/PR 时于 Ubuntu runner 上执行两个 job：

- **build-test**：安装 Qt 6（官方源优先，缺包回落社区 `apt.q6.org` 源）、vcpkg 完整克隆并 pin 到 `vcpkg.json` 的 `builtin-baseline`（triplet `x64-linux`）、Release 构建全部目标，运行 10 个 ctest 目标。
- **asan**：同一依赖环境，Debug + `-fsanitize=address` 构建并运行 10 个 gtest 目标（`ASAN_OPTIONS` 关闭 LeakSanitizer）。

Linux 平台差异由 CI 兜底：GBK/UTF-16 转码在非 Windows 走 `iconv`（`GB18030` 超集），`FileTailer` 文件身份用 `st_dev:st_ino`（等价 Windows 的卷序列号 + MFT index），时间戳无头路径（`--trend`）用 `localtime_r` 分支。

新增 gtest 目标时，须同步更新 asan job 的 `cmake --build --target` 列表（当前 10 个）。

## 运行

以下命令均从仓库根目录执行；PowerShell 也可使用 `.` 作为当前目录前缀。

### GUI

```powershell
./build/LogManager.exe
```

### 无头自检、筛选和格式

```powershell
./build/LogManager.exe --selftest testdata/sample.log
./build/LogManager.exe --selftest testdata/sample.log --search network --level WARN
./build/LogManager.exe --selftest testdata/sample.json --format json
./build/LogManager.exe --selftest input.log --regex "(?P<timestamp>...)..."
```

### 索引、打开基准和 tail

```powershell
./build/LogManager.exe --index testdata/generated/baseline_1m.log
./build/LogManager.exe --open-bench testdata/generated/baseline_1m.log
./build/LogManager.exe --tail testdata/sample.log 5
```

`--index` 写入 `index_cache/`；`--open-bench` 输出读解析、SQLite 导入、初次计数、首次分页和重复计数耗时；`--tail` 输出每次轮询的 `Added/Truncated/Replaced/Unchanged/OpenError` 状态。

### 目录监控、趋势与 trace 无头入口

```powershell
./build/LogManager.exe --tail-live-dir testdata/generated 5 *.log [--polling]
./build/LogManager.exe --trend index_cache/demo_recent.db 5
./build/LogManager.exe --trace-bench testdata/generated/trace_1m.log
```

`--tail-live-dir` 对目录内匹配 glob 的文件做 `tail -F` 并输出追加行数与捕获延迟分位数；
`--trend` 输出最近 N 分钟按分钟的六个等级计数（趋势弹窗同源查询）；
`--trace-bench` 输出 trace 导入耗时与单 trace 关联查询耗时（1M 行实测约 31 ms，达标 <1 s）。

### 实时监控与延迟测量

```powershell
./build/live_writer.exe testdata/generated/live_demo.log 200 30
./build/LogManager.exe --tail-live testdata/generated/live_demo.log 10
./scripts/tail_latency.ps1 -Samples 30 -IntervalMs 200
```

`--tail-live` 运行指定秒数并输出追加行数、解析错误和延迟分位数。`scripts/tail_latency.ps1` 会串行启动 `live_writer` 与 `LogManager`，使用内部写入时间标记测量写入到捕获的 P50/P95；临时文件放在系统临时目录，仅用于小型延迟测试。

### 大文件性能入口

性能矩阵入口为：

```powershell
./build/LogManager.exe --selftest --perf <file>
```

该命令输出读入/解码、解析、SQLite 导入、打开总耗时、FTS `exception` 查询和首次 `fetch_page`。大文件生成和压力测量脚本受资源保护约束，详见 `plan.md`；本项目当前保留 1M 基线，不在普通回归中自动生成大文件。

### 一键演示（trace 链路 / 趋势 / 托盘告警）

```powershell
.\scripts\demo_features.ps1 -Build
```

生成最近 5 分钟时间戳的演示数据（`gen_logs --recent --trace`），导入索引后打开 GUI，
120 秒内可直接截图：工具栏"趋势"→"最近 5 分钟"、选中带 trace_id 的行→"查看 trace 链路"、
右下角托盘图标的告警阈值菜单。`-CloseAfter 0` 可保持 GUI 不自动关闭。

## 性能数据

测试环境：Windows、MinGW 13.1 Release、本机 RAM 15.4 GB，D 盘执行。

- 100 万行基线：打开 `920 ms`，首次 WARN 及以上过滤 `705 ms`，`fetch_page(0, 64)` `0 ms`。
- SQLite 导入：优化前单事务逐条插入约 `59.9 s`；优化后约 `6.3 s`，约 9.5 倍提速。
- 导入优化分解：挂起 FTS trigger 后一次 rebuild 约 `16 s`，挂起三个次级 B-tree 索引后重建约 `13 s`，关闭 WAL autocheckpoint 约 `2 s`。这些是分解测量，不应简单相加为最终导入耗时。
- FTS5 查询 `exception`：约 `20–23 ms`，样例未命中该词。
- 实时监控延迟：100ms 写入间隔、30 次样本，RDCW 目录监听 P50 `23.485 ms`、P95 `27.511 ms`（达标 <100ms）；500ms 轮询对照 P50 `245.14 ms`、P95 `486.731 ms`。历史基线（200ms 写入间隔、轮询）P50 `382.646 ms`、P95 `783.364 ms`。
- 30MB/100MB/500MB/1GB 大文件矩阵：本机日常程序占用较高，测量触发内存保护，未得到有效大文件级数据；1GB 级标记为“资源受限未测”，条件满足后可补测。
- trace_id 基线（`--trace-bench`，1M 行、100 个去重 trace，本机 2026-12-16）：导入含 FTS rebuild 约 `11.1 s`（较 v1.0 的 6.3 s 多 trace 列与 FTS 重建开销），单 trace 关联查询 `31 ms`（目标 <1 s 达标）。
- MinGW 运行时 DLL 部署：Windows 侧构建会在 `build/` 自动复制与编译器匹配的 `libstdc++-6.dll`/`libgcc_s_seh-1.dll`/`libwinpthread-1.dll`（exe 目录优先于 PATH 搜索），避免外部终端 PATH 里更高层级 toolchain 的不兼容 runtime 导致 0xC0000005。

## 设计取舍

- **sqlite3 C API 而非 QtSql**：SQLite 访问层可被 GUI、无头工具和 GoogleTest 直接复用，不依赖 Qt SQL 驱动，跨模块边界更清晰、测试更容易。
- **FTS5 外部内容表 + trigger**：`logs_fts` 使用 `content='logs'` 维护消息全文索引，`logs_ai/logs_ad/logs_au` trigger 保持增删改同步；普通关键字查询在 FTS 不可用时有 LIKE 兜底。
- **导入期间挂起 trigger，完成后一次 rebuild**：批量导入速度显著提升，但 rebuild 完成前 `logs` 与 `logs_fts` 存在一致性窗口，窗口内不应查询 FTS；失败时保留已提交数据并等待后续成功导入重建索引。这是明确的速度换一致性窗口取舍。
- **单写者线程模型**：`LogMonitor` 工作线程独占 SQLite 写入，UI 主线程只读分页，避免多线程写冲突并简化生命周期和错误处理。
- **等级筛选使用“X 及以上”语义**：`TRACE < DEBUG < INFO < WARN < ERROR < FATAL`，筛选阈值包含所选等级及更高等级，UI 与 selftest 共用同一过滤逻辑。
- **关键字搜索使用三合一并集**：FTS5 整词命中，或模块子串命中，或消息子串命中；1M 行最坏情况约 `0.5 s`，可接受。
- **编码层已改为流式分块**：`LogReader` 以 4MB 块读取/转码并逐行解析，字符跨块时保留不完整尾部；临时输入/转码缓冲固定大小，但返回的记录集合仍与记录数成正比。100MB 改造后测量因可用内存降至 1.1GB 触发保护中止，中止前峰值工作集约 902MiB；改造前 3–4 倍是历史估计而非同条件实测，尚无完整前后对比数字。

## 已知问题与后续迭代

- **1GB 性能矩阵未测**：本机资源受限，待可用物理内存达到 `>= 8 GB` 后补测。
- **大文件记录集仍占内存**：输入/转码已流式化，但 `LoadResult` 需要返回完整记录集合；后续可考虑 SQLite 流式导入/分页解析，进一步降低记录存储峰值。
- **1M 导入含 trace 列耗时上升**：trace_id 列 + FTS 多列 rebuild 使 1M 导入从 6.3 s 增至约 11.1 s；后续可用导入期挂起 `idx_trace` 索引、成功后重建来优化。
- **CMake 本地开发路径**：Windows 侧 Qt、MinGW、winpthread 路径仅在对应文件存在时生效（`EXISTS` 条件），Linux/CI 走默认探测；MinGW 目标构建时额外把匹配的运行时 DLL 部署到 `build/`（exe 目录优先于 PATH 搜索）。vcpkg 依赖版本由 `vcpkg.json` 锁住，CI 完整克隆并 pin 到 `builtin-baseline`，跨平台构建已由 GitHub Actions 验证。
- **关键字搜索最坏约 0.5 秒**：1M 行下使用 FTS5 整词命中与模块/消息 LIKE 子串兜底的并集，最坏情况需要扫描数据，当前可接受。
- **实时监控延迟已达标**：Windows 默认 `ReadDirectoryChangesW` 目录 watcher（25ms 文件属性检查与 2s 全量兜底保留），`LogMonitor` 工作循环按通知唤醒；100ms 写入间隔实测 P50 `23.485 ms`、P95 `27.511 ms`（目标 <100ms）；500ms 轮询对照 P50 `245.14 ms`、P95 `486.731 ms`。`--polling` 可回退轮询。
- **目录监控快照续读**：`DirectoryMonitor` 在 `index_cache/dirs/<db>.meta` 记录每文件 offset/mtime，重启后按 `tail -F` 语义续读（size>=stored 且 mtime 不变）或重置重新导入；快照文件为 TSV + 原子 rename，损坏时退化为全量重导。

## 许可证

本项目使用 [MIT License](LICENSE)。
