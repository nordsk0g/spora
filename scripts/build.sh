#!/usr/bin/env sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
project_root=$(CDPATH= cd -- "$script_dir/.." && pwd)
build_dir="$project_root/build"
toolchain_file="$project_root/mingw-w64-toolchain.cmake"

if [ -f "$build_dir/CMakeCache.txt" ]; then
    cmake -S "$project_root" -B "$build_dir"
else
    cmake -S "$project_root" -B "$build_dir" -DCMAKE_TOOLCHAIN_FILE="$toolchain_file"
fi

cmake --build "$build_dir"
