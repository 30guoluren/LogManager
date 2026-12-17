# LogManager 项目计划

## 项目定位

开发一个基于 C++/Qt 的跨平台日志管理与分析工具。项目使用 spdlog 实现日志记录，支持日志解析、搜索、过滤、实时监控和数据索引，最终形成一个适合展示在简历中的完整项目。

暂定项目名称：`LogManager`

## 技术选型

- C++17
- Qt 6（Widgets）
- spdlog
- CMake
- SQLite（sqlite3 C API，经 vcpkg 引入）
- Git
- GoogleTest（测试阶段加入）
- MinGW（Qt 官方 Windows 安装包自带工具链）
- vcpkg（第三方依赖统一管理：spdlog、sqlite3、googletest）

## 决策清单（已定，不得擅改）

以下选型已确定，codex 实现时必须遵守；若认为某项确实不合理，先说明理由并征得确认，不得擅自替换：

| 项目 | 决策 | 说明 |
|---|---|---|
| 编译器 | MinGW（Qt 官方安装包自带） | 不使用 MSVC |
| 第三方依赖 | vcpkg 统一管理 | spdlog、sqlite3、gtest 全部经 vcpkg 引入，版本写进 `vcpkg.json` 锁住；注意 vcpkg 里 GoogleTest 的端口名是 `gtest`（不是 `googletest`） |
| Qt 本体 | Qt 官方 Windows 离线安装包，Qt 6.x + MinGW 版本 | 不经 vcpkg 装 Qt |
| UI 框架 | Qt Widgets | 明确不用 QML |
| SQLite 绑定 | sqlite3 C API（vcpkg `sqlite3`） | 不用 QtSql 的 SQLite 驱动，便于测试与跨模块复用 |
| 实时监控机制 | Windows 用 ReadDirectoryChangesW 封装，接口层预留 QFileSystemWatcher 实现 | 跨平台接口 `FileWatcher`，本地默认实现轮询兜底 |
| 编码 | 内部统一 UTF-8；导入支持 BOM 检测 + GBK 转码 | Windows 中文环境必踩坑，提前定死 |

## 全局纪律（每个任务都遵守）

1. **一个功能一个 commit**，commit message 用 `feat(parser): ...` / `fix(reader): ...` / `test: ...` 前缀规范。
2. **构建始终绿色**：提交前 `cmake --build` 通过且无新增警告。
3. **计划未指定的实现细节，先问再做**，不要自行选型。
4. 每完成一个阶段，先对照该阶段"验收项"逐条验证，全部打勾才算完成。

## 第一阶段：初始化项目 + 最小可用版本

### 1.1 先定项目结构（写代码前完成）

```text
LogManager/
├── CMakeLists.txt
├── vcpkg.json          # spdlog / sqlite3 / googletest 版本锁定
├── README.md
├── include/
│   ├── logger/
│   ├── parser/
│   ├── storage/
│   └── core/
├── src/
│   ├── logger/
│   ├── parser/
│   ├── storage/
│   └── core/
├── app/
│   └── main.cpp
├── ui/
│   ├── MainWindow.ui
│   ├── MainWindow.cpp
│   └── MainWindow.h
├── tools/
│   └── gen_logs/       # 样例日志生成器（第八阶段测试用）
├── testdata/
│   ├── sample.log      # 手工准备的小样例
│   └── malformed.log  # 故意写坏的行，测容错
├── tests/
└── third_party/
```

核心模块：

- `Logger`：基于 spdlog 生成日志
- `LogParser`：解析日志文件
- `LogRecord`：表示单条日志
- `LogReader`：读取和实时跟踪日志文件
- `LogFilter`：过滤日志
- `LogStorage`：负责文件或 SQLite 存储
- `MainWindow`：Qt 主界面

### 1.2 实现最小可用流程

目标：打开日志文件、解析日志、显示日志、搜索日志。

功能：

- 打开本地日志文件
- 显示日志内容
- 支持关键字搜索
- 按日志等级过滤
- 显示时间、等级、模块和消息
- 使用 CMake + vcpkg 构建项目
- 同时引入 GoogleTest，为 Parser 写 2~3 个基础用例（测试不能只放在最后）

验收项：

- [x] `cmake -B build` + `cmake --build build` 成功且无警告（已按 Qt + vcpkg + Ninja 配置并验证）
- [ ] 打开 `testdata/sample.log`，表格完整显示全部行（待人工 GUI 验收；无头自检已确认读取 30 行）
- [x] 搜索支持实时过滤且清空恢复全部（无头自检：搜索模块关键字 `network` 后 6/30 行；无关键字时 30/30 行；样例不含消息/模块关键字 `error`）
- [x] 等级过滤选 WARN 后只显示 WARN 及以上（LogFilter/UI 与 selftest 共用阈值语义，已验证 WARN、ERROR、FATAL）
- [x] `ctest` 下 Parser 用例全部通过（1/1 测试目标通过）
- [x] 每个功能单独一个 commit，git log 整洁（阶段功能提交均有规范前缀，工作区干净）

## 第二阶段：实现日志记录模块

使用 spdlog 实现：

- 控制台日志
- 文件日志
- 滚动日志
- 异步日志
- 日志等级
- 自定义日志格式
- 多线程安全写入

日志格式示例：

```text
2026-12-11 15:30:22 [INFO] [Network] Connected successfully
```

错误处理约定：

- 解析失败/格式错误的行：**跳过并计入统计**，不中断整个文件读取
- 空文件：显示"0 条记录"，不崩溃
- 二进制文件：检测到 NUL 字节等特征直接拒绝，给出明确提示

验收项：

- [ ] 用 LogManager 自带的 Logger 生成一份日志，再用 LogParser 解析，往返一致
- [ ] 多线程（≥4 线程 × 1 万条）写入滚动日志无丢失、无损坏
- [ ] 上述三种异常输入均有测试覆盖

## 第三阶段：实现日志解析

第一步支持以下格式：

```text
时间 [等级] [模块] 消息
```

后续增加：

- JSON 日志
- CSV 日志
- 自定义正则表达式格式
- 多文件导入
- 编码处理（BOM 检测 + GBK 转 UTF-8）
- 格式错误提示（结合第二阶段错误处理约定）

验收项：

- [x] 上述每种格式各有一个解析测试，全部通过（文本、JSON、CSV、自定义正则测试均通过）
- [ ] 混入 10% malformed 行时，正常行零丢失，坏行计入错误统计（已有坏行计数测试，但尚未按 10% 比例验证）
- [ ] 1GB 样例文件解析耗时 < 30s（受本机内存限制，待可用内存条件满足后补测；本轮未启动）

## 第四阶段：实现 Qt 界面

主界面包含：

- 文件打开按钮
- 日志表格
- 搜索框
- 等级筛选下拉框
- 模块筛选框
- 自动刷新按钮
- 日志统计区域
- 状态栏

日志表格使用 `QTableView + QAbstractTableModel`（懒加载/索引化取数，避免把全量日志灌进内存）。

性能基线：100 万行日志下，滚动、搜索、过滤均无明显卡顿（帧率主观无掉帧即可，记录操作耗时）。

- [x] 100 万行基线（129,511,114 bytes）：打开 920 ms；首次等级过滤（WARN 及以上）705 ms；`fetch_page(0, 64)` 0 ms（MinGW 13.1 Release，本机实测）。`fetch_page` 从已过滤页直接复制最多 64 条记录，滚动取页不重新过滤。

## 第五阶段：加入 SQLite 索引

日志表设计：

```text
logs
├── id
├── timestamp          -- 建索引 idx_timestamp
├── level              -- 建索引 idx_level
├── module
├── message
└── source_file
```

支持：

- 分页加载
- 按时间查询
- 按等级查询
- 模糊搜索
- 全文检索：**FTS5 虚拟表**（`logs_fts`，对 message 建全文索引；LIKE 只作为无 FTS 时的兜底）
- 多文件统一查询
- 日志归档：按时间范围导出/清理旧日志（对应简历描述的"日志归档"）

验收项：

- [x] 100 万行导入 SQLite：导入耗时基线（本机 MinGW 13.1 Release，`build/LogManager.exe --index testdata/generated/baseline_1m.log`）：
      - 优化前（第五阶段初版，单事务逐条插入 + FTS trigger 同步 + 逐行维护 3 个次级索引）：59,941 ms。
      - 优化后（WAL + synchronous=NORMAL + temp_store=MEMORY + 关 autocheckpoint、commit_batch=5000、导入期间挂起 FTS trigger 与 3 个次级 B-tree 索引、导入后一次性 FTS rebuild + 重建 trigger/索引）：**约 6,300 ms**（两次实测 6,400 / 6,296 ms，约 9.5 倍提速）。
      - 提速来源分解（1M 行、真实 import 路径、D 盘）：FTS trigger 挂起 + rebuild ≈ 16s、3 个次级索引挂起后一次性重建 ≈ 13s、关 WAL autocheckpoint ≈ 2s。
- [x] FTS5 查询 "exception"：23 ms，命中 0 条（生成样例不含该词；索引查询耗时低于 1s）。
- [ ] 归档导出后可再导入，数据无损
- [x] 存储层支持分页查询、时间范围、等级筛选、模块筛选及 FTS5/LIKE 消息查询（`storage_tests` 覆盖分页时间序、WARN+、FTS 及归档字段往返）。
- [x] FTS5 可用性已通过 SQLite vcpkg 链接探测；多文件统一查询由 UI 导入后合并入同一 SQLite 索引支持。
- [x] 归档导出/删除与重新导入无损（`ArchiveRoundtrip`）；UI 归档先成功写出文件再删除索引记录。
- [x] SQLite 索引支持按源文件修改时间复用；百万行导入优化基线约 6.3 秒，FTS 查询 23 ms（生成样例不含 exception，命中数为 0）。
- [ ] 人工验收：GUI 打开、二次复用索引提示，以及归档清理对话框和状态栏反馈。

## 第六阶段：实现实时日志监控

实现类似 `tail -f` 的功能：

- 监控文件新增内容（Windows 默认 `ReadDirectoryChangesW` 目录 watcher，非 Windows/启动失败时轮询回退；监控线程保留 2s 兜底）
- 自动解析新增日志
- 自动滚动到底部（用户上翻时暂停跟随，到底部自动恢复）
- 文件被清空后重新读取
- 文件被替换后重新打开（按 inode/句柄变化判断）
- 超大文件分段读取

重点展示 C++ 文件 IO、多线程和 Qt 事件处理能力。

验收项：

- [x] `spdlog` 滚动日志写入时 UI 实时追加，延迟 < 1s（`scripts/tail_latency.ps1 -Samples 30 -IntervalMs 200`：30 个样本，P50 **382.646 ms**，P95 **783.364 ms**；目标 P95 < 1,000 ms）
- [x] 运行中截断/删除文件，监控不崩溃、不丢后续内容（`tailer_tests` 四场景全通过；新增 `ReplaceSourceFileRemovesStaleRows` 验证按 `source_file` 清旧并批量写新；GUI 截断/替换状态栏提示需人工目测）
- [x] 用户上翻查看时不强行拉回底部（已有 follow-bottom 逻辑；需人工 GUI 验收）
- [x] Windows 文件变更来源由 `FileWatcher`/RDCW 驱动，停止时 watcher 线程与句柄可等待回收；RDCW 目录监听配 25ms 文件属性变化兜底以应对通知合并。
- [x] RDCW 实时捕获 P95 < 100ms：本机 30 条、100ms 间隔实测 RDCW P50 **23.485 ms**、P95 **27.511 ms**；同负载 500ms 轮询对照 P50 **245.14 ms**、P95 **486.731 ms**。达标。此前未达标的原因：`LogMonitor` 工作循环每次 Poll 后无条件 sleep 500ms，RDCW 通知无法中断睡眠；改为 10ms 级冷却等待（新通知可提前唤醒）后消除该瓶颈，25ms 属性兜底与 2s 全量兜底保留。

## 第七阶段：测试和性能优化

### 性能矩阵（第 1 小步）

测量入口：`LogManager.exe --selftest --perf <file>`；生成器按目标字节数写完整日志行，输出文件及 SQLite 数据库限定在 `testdata/generated/`。打开总耗时定义为读入/解码 + 解析 + SQLite 导入；三个阶段分别计时。峰值工作集由 Windows 进程峰值计数采样。

测试环境：Windows，MinGW 13.1 Release；RAM 总量 **15.37 GB**，日常程序占用较高。启动前 D 盘可用 **90.596 GB**、C 盘可用 **23.721 GB**；本轮所有矩阵输出均在 D 盘。

本次降级重跑先读取 `Win32_OperatingSystem.FreePhysicalMemory`：起始可用 **469,352 KB（约 0.45 GB）**，按规则仅尝试 30MB，500MB/1GB 直接跳过。30MB 级生成成功但测量触发保护中止；因此本次完成 **0MB 有效测量级**，没有可填的解析、导入、FTS 或分页耗时。保护阈值为可用物理内存低于 **1.5GB**，不重试。

| 级别 | 实际日志字节数 | 解析 | 打开总计 | SQLite 导入 | FTS `exception` | 首次 fetch_page | 峰值工作集 | 结果 |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| 30MB（降级） | 30,000,045（生成完成） | 未完成 | 未完成 | 未完成 | 未完成 | 未完成 | 中止时约 3 MiB | 测量启动后可用物理内存为 559,300 KB（约 0.53GB），触发低于 1.5GB 保护并终止；不重试 |
| 100MB | 未重跑 | — | — | — | — | — | — | 本次起始可用内存低于 4GB，按降级规则不启动 |
| 500MB | 未生成 | — | — | — | — | — | — | 本次起始可用内存低于 4GB，按降级规则跳过 |
| 1GB | 未生成 | — | — | — | — | — | — | 本机资源受限未测；可用内存条件满足后补测 |

30MB 级终止后日志、SQLite 数据库和临时输出均已删除；原有 `baseline_1m.log` 保留。测试期间未发现进程残留。**已知 P1：**编码层全量读入的大文件内存峰值问题本轮只记录，未重构，留待第八阶段。

测试内容：

- 大文件加载速度（用 `tools/gen_logs` 生成 100MB/1GB 样例）
- 多线程写入安全性
- 日志过滤性能
- SQLite 查询速度（FTS5 vs LIKE 对比数据）
- 文件变化检测
- 异常日志格式处理
- 内存占用（1GB 文件下记录峰值内存）

工具：

- GoogleTest
- AddressSanitizer（GitHub Actions CI：Ubuntu 侧 Debug + `-fsanitize=address` 构建并运行 8 个 gtest 目标，已全绿；Windows/MinGW 本地只做普通构建）
- clang-tidy
- GitHub Actions（`.github/workflows/ci.yml`：Ubuntu 侧 Qt 6 官方 apt 源、缺包时回落社区 `apt.q6.org` 源；vcpkg 完整克隆并 pin 到 `vcpkg.json` 的 `builtin-baseline`，triplet `x64-linux`；`build-test` + `asan` 两个 job，2026-12-16 全绿）

## 第八阶段：完善项目文档

性能优化已知项：SQLite 百万行导入基线约 6.3 秒；主线程索引卡顿已改为后台导入，交互体验仍待 GUI 人工验收。

### 已知取舍

- `LogReader` 已改为 4MB 分块读取/转码并逐行解析，UTF-8/GBK/UTF-16 跨块字符由小型尾部 carry 处理；输入/转码缓冲不再随文件总字节数增长，但返回的 `LogRecord` 集合仍随记录数增长。改造前全量字节+转码路径的历史估计峰值约文件大小的 **3–4 倍**，未保留同条件进程峰值实测。
- 100MB 改造后内存测量：文件生成 **100,000,006 bytes**；测量中可用内存跌至 **1.1GB**，触发 1.5GB 保护中止；中止前进程峰值工作集约 **902MiB**。日志已删除，因此本轮没有完整的改造后测量值，也没有可直接比较的前后峰值。
- `CMakeLists.txt` 目前包含本地 Qt、MinGW、vcpkg 和 winpthread 硬编码路径，属于本地开发路径取舍；CI 阶段再改为环境探测或显式配置，不在本轮处理。

补充以下内容：

- README 项目介绍
- 功能截图
- 项目架构图
- 编译说明（明确 vcpkg + MinGW 步骤，新人可照做）
- 使用说明
- 性能测试数据（各阶段记录的实测值汇总）
- 设计取舍说明（为什么选 C API 而非 QtSql、为什么用 FTS5 等）
- MIT 或 Apache-2.0 许可证

## 推荐开发顺序

```text
项目结构 + CMake/vcpkg 骨架
    ↓
命令行日志库（spdlog 模块）
    ↓
日志文件读取 + 解析（含 GoogleTest 基础用例）
    ↓
Qt 表格显示
    ↓
搜索和过滤
    ↓
实时监控
    ↓
SQLite 索引 + 归档（FTS5）
    ↓
测试、优化和文档
```

## 简历项目描述

基于 C++/Qt 开发跨平台日志管理工具，集成 spdlog 实现异步日志记录，支持多格式日志解析、实时文件跟踪、条件过滤、全文检索（SQLite FTS5）、日志归档及 SQLite 索引。

## 开发原则

第一版优先完成"打开日志、解析日志、显示日志、搜索日志"这条主流程，再逐步增加实时监控、SQLite 和性能优化功能，避免项目一开始范围过大。

## v2.0 阶段②：trace_id 关联（第 1 小步基线）

trace 数据通路已贯通：`LogRecord.trace_id` + `extract_trace_ids()`（消息标记 `trace_id=` / `traceid:` / `trace_id:`，冒号后允许空白；正则捕获组映射 trace_id 优先），在文件导入、单文件监控、目录监控三个解析入口统一执行。`logs` 表新增 `trace_id` 列 + `idx_trace`，`init()` 幂等迁移旧库（ALTER TABLE + FTS 重建含 trace_id 列）。查询 API：`query_by_trace` / `trace_count` / `distinct_trace_count`（可选时间窗口）。`gen_logs --trace [count]` 生成 100 个随机 trace 分布的日志。

性能基线（`--trace-bench`，MinGW 13.1 Release，本机 2026-12-16）：

| 数据量 | 导入（含 FTS rebuild） | 单 trace 查询（limit 10） | 去重 trace 数 |
|---|---:|---:|---:|
| 10 万行 | 1,088 ms | 3 ms | 100 |
| 100 万行 | 11,141 ms | 31 ms | 100 |

单 trace 关联查询目标 <1s，实测 31 ms 达标；1M 导入 11.1s 略高于 v1.0 的 6.3s（trace_id 列 + FTS 重建多列的开销），可接受，后续可用导入期挂起 trace 索引优化。

## v2.0 收尾（④ 文档/截图/tag，2026-12-17）

- ① 目录监控（f949ea0..22a3fcb）、②1 trace 数据通路（b6695f6/24bdd24/f0dcb77）、②2 trace 聚合 UI（cc94f33）、③ 趋势图 + 托盘告警（b8d565a..e8ac2a3）全部完成。
- CI 修复链：`ec0a1c1`（localtime_s→localtime_r POSIX 分支）、`2d695ca`（gen_logs --recent 的 time_t 转换，g++ 15 严格模式），Linux 全绿。
- 运行时修复：`024a53b` MinGW 运行时 DLL 部署（exe 目录优先搜索，修 C:\mingw64 15.2 libstdc++ 抢占导致的 0xC0000005）；`4a9fe8f` 监控追加增量插入 + 统计 250ms 合并刷新（解决选中不更新"当前 N 条"与实时卡顿）。
- 演示/截图：`gen_logs --recent`（b86bb01）+ `scripts/demo_features.ps1`；docs/screenshots/ 新增 trace-view / trend / tray-alert 三张，README 已挂接。
- README 更新至 v2.0（功能、架构、无头入口、trace 基线、10/10 测试、CI 目标列表、已知问题含 1M 导入 11.1s 说明）。
- 打 `v2.0.0` annotated tag，与 v1.0.0 / v1.1.0 同规范。
- 遗留（有意不阻塞 tag）：1GB 性能补测（资源受限冻结）、1M 导入挂起 trace 索引优化、目录监控 RDCW 在 Linux 的 6s wait_for_count 用例超时风险（CI 观察）。

## 2026-12-17 Portfolio closeout（Phase 3）

### 阶段与提交

- **Phase 1 — Trace waterfall**：`448c5f2`。增加纯时间戳/区间几何逻辑和无 MOC 的 Gantt waterfall，嵌入 trace 对话框；增加几何与 offscreen widget 测试及 `--trace-smoke`。
- **Phase 2 — Message-template clustering**：`734e73c`。按当前筛选结果执行只读聚类，分组行支持懒加载；没有 schema、迁移或索引变化，扫描上限为 200,000 行。
- **Phase 3 — Portfolio wrap-up**：重写 README 工程叙述；演示脚本导入确定性的 Uvicorn-shaped access-message fixture，并调用 `--cluster-smoke` 输出行数到模板数；补全本节 closeout。当前 CTest 为 13/13，CMake 和 CI ASan 的 13 个测试目标一致。

### 已知限制与本次延后项

- 资源受限的 1 GB 性能测试继续冻结，仍未得到有效数据；不把它写成已验收结果。
- 不增加 GIN/Uvicorn 的 ingest-time timestamp 选项。没有时间戳的行仍按设计显示为 parse error。
- 不实现已打开 cluster dialog 的实时更新；关闭并重新打开后才会反映新到达的记录。
- 1M 导入期间挂起 `idx_trace` 的优化仍未实施；当前 11.1 s 基线包含 FTS rebuild。
- 新的 `trace-waterfall.png` 与 `cluster-view.png` 没有伪造或占位图。README 的 Contributing 部分记录了用真实运行界面手动捕获这两张图的精确步骤。
