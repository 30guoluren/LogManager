# vcpkg chainload toolchain: pin the MinGW 13.1 compiler that this project uses,
# so vcpkg builds every dependency with the same toolchain as the app itself.
#
# Without this, vcpkg's binary cache can restore libraries built by whatever
# compiler happened to be first on PATH (e.g. the stale C:/mingw64 GCC 15.2),
# causing undefined-reference link failures on __gthr_win32_mutex_* etc.
#
# Usage (via manifest mode): set CMake variable VCPKG_CHAINLOAD_TOOLCHAIN_FILE
# to this file (already done in CMakePresets.json -> dev-mingw preset).

set(CMAKE_C_COMPILER "D:/Software/Edit/Qt/Tools/mingw1310_64/bin/gcc.exe" CACHE FILEPATH "C compiler" FORCE)
set(CMAKE_CXX_COMPILER "D:/Software/Edit/Qt/Tools/mingw1310_64/bin/g++.exe" CACHE FILEPATH "C++ compiler" FORCE)
set(CMAKE_RC_COMPILER "D:/Software/Edit/Qt/Tools/mingw1310_64/bin/windres.exe" CACHE FILEPATH "Resource compiler" FORCE)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
