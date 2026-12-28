#!/usr/bin/env bash
# 编译 ray-tracing（C++17 + OpenMP）
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
g++ -O3 -std=c++17 -fopenmp -Wall -Wno-unused-variable src/main.cpp -o build/rt
echo "built: $(pwd)/build/rt"
