#!/usr/bin/env bash
set -euo pipefail
export PATH=/opt/endstone-python/bin:/opt/clang/bin:/usr/lib/llvm-20/bin:$PATH
export CC=clang CXX=clang++
if ! "$CXX" --version | head -n 1 | grep -Eq 'clang version 20\.'; then
  echo 'WorldChunks requires Clang 20 and libc++ 20.' >&2
  exit 1
fi
root=$(cd "$(dirname "$0")/.." && pwd)
if [[ -z ${CONAN_HOME:-} && -d /opt/endstone-conan ]]; then export CONAN_HOME=/opt/endstone-conan; fi
conan export "$root/recipes/funchook/all" --version 1.1.3
conan install "$root" --output-folder "$root/build/conan" --build='*' \
  --profile:host "$root/profiles/linux-clang20" --profile:build "$root/profiles/linux-clang20" \
  --lockfile "$root/conan.lock"
extra=()
if [[ -f "$root/research/endstone/CMakeLists.txt" ]]; then
  extra+=("-DFETCHCONTENT_SOURCE_DIR_ENDSTONE=$root/research/endstone")
fi
cmake -S "$root" -B "$root/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DWORLDCHUNKS_BUILD_POLICY_TESTS=ON \
  -DCMAKE_TOOLCHAIN_FILE="$root/build/conan/conan_toolchain.cmake" \
  "${extra[@]}"
cmake --build "$root/build" --parallel 4
