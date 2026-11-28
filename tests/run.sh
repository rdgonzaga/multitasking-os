#!/usr/bin/env bash
# Builds and runs the unit tests. Run from the repo root.
set -e
mkdir -p build
SRCS="src/core/SystemConfig.cpp src/core/MemoryManager.cpp src/core/Process.cpp src/core/Parser.cpp"
g++ -static -std=c++20 -Wall -Wextra -Wno-unknown-pragmas -Isrc \
  tests/*.cpp $SRCS -o build/tests.exe
./build/tests.exe
