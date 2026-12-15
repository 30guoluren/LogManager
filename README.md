# LogManager

基于 C++17、Qt 6 Widgets 和 vcpkg 的日志查看、解析与筛选工具。

## 目录结构

```text
include/         核心与解析器接口
src/             日志读取、解析与过滤实现
app/             应用入口
ui/              Qt 主窗口与日志表格模型
tests/           GoogleTest 测试
testdata/        示例与异常日志
tools/gen_logs/  日志生成命令行工具
```

## 构建

需要 Qt 6.11.1 MinGW、GCC 13.1、CMake、Ninja 和 vcpkg。`CMakeLists.txt` 使用以下编译器：

- `D:/Software/Edit/Qt/Tools/mingw1310_64/bin/gcc.exe`
- `D:/Software/Edit/Qt/Tools/mingw1310_64/bin/g++.exe`

PowerShell 构建命令：

```powershell
cmake -B build -G Ninja `
  -DCMAKE_MAKE_PROGRAM=C:/mingw64/bin/ninja.exe `
  -DCMAKE_TOOLCHAIN_FILE=D:/Software/Edit/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DVCPKG_TARGET_TRIPLET=x64-mingw-static `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH=D:/Software/Edit/Qt/6.11.1/mingw_64
cmake --build build
```

## 运行

构建后直接启动 GUI：

```powershell
./build/LogManager.exe
```

无头读取和搜索自检：

```powershell
./build/LogManager.exe --selftest testdata/sample.log
./build/LogManager.exe --selftest testdata/sample.log --search network
```

## 测试

```powershell
ctest --test-dir build --output-on-failure
```

## Qt Creator 使用

在 Qt Creator 中打开项目根目录，选择 CMake configure preset `dev-mingw`。该 preset 固定使用 Qt 自带的 MinGW 13.1、Ninja、vcpkg 的 `x64-mingw-static` triplet，以及 Qt 6.11.1 Widgets。

如果配置仍发现 MSVC 或 miniConda 提供的 `gtest.lib`，打开“工具 → 选项 → CMake”，清除指向 conan、miniConda 或错误 vcpkg registry 的自定义 registry/paths，然后重新配置项目。在“项目 → Build”确认所选 CMake preset 为 `dev-mingw`，编译器为 `D:/Software/Edit/Qt/Tools/mingw1310_64` 下的 MinGW 13.1，而不是 MSVC。重新配置后可在项目构建目录运行 CTest。
