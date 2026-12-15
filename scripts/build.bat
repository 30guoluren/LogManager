@echo off
setlocal
set "PATH=D:\Software\Edit\Qt\Tools\mingw1310_64\bin;%PATH%"

cmake -S . -B build -G Ninja ^
  -DCMAKE_MAKE_PROGRAM=C:/mingw64/bin/ninja.exe ^
  -DCMAKE_C_COMPILER=D:/Software/Edit/Qt/Tools/mingw1310_64/bin/gcc.exe ^
  -DCMAKE_CXX_COMPILER=D:/Software/Edit/Qt/Tools/mingw1310_64/bin/g++.exe ^
  -DCMAKE_TOOLCHAIN_FILE=D:/Software/Edit/vcpkg/scripts/buildsystems/vcpkg.cmake ^
  -DCMAKE_BUILD_TYPE=Release ^
  -DCMAKE_PREFIX_PATH=D:/Software/Edit/Qt/6.11.1/mingw_64 ^
  -DVCPKG_TARGET_TRIPLET=x64-mingw-static ^
  -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=%CD%/cmake/mingw13-toolchain.cmake
if errorlevel 1 exit /b %errorlevel%

cmake --build build
exit /b %errorlevel%
