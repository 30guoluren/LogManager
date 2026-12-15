cmake_minimum_required(VERSION 3.21)

# Use the Qt-bundled MinGW toolchain selected for this project.
set(CMAKE_C_COMPILER "D:/Software/Edit/Qt/Tools/mingw1310_64/bin/gcc.exe" CACHE FILEPATH "C compiler")
set(CMAKE_CXX_COMPILER "D:/Software/Edit/Qt/Tools/mingw1310_64/bin/g++.exe" CACHE FILEPATH "C++ compiler")

project(LogManager LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(LogManager app/main.cpp)
