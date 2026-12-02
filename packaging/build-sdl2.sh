#!/usr/bin/env bash
set -euo pipefail

# Use native SDL2 for distribution. Some package managers supply an SDL3 shim.
version=2.32.10
mkdir -p build
cd build
curl -fsSL --retry 3 -o SDL2.tar.gz "https://github.com/libsdl-org/SDL/releases/download/release-$version/SDL2-$version.tar.gz"
cmake -E sha256sum SDL2.tar.gz | grep -q '^5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165 '
tar -xzf SDL2.tar.gz
prefix="$PWD/sdl"
if [[ -n "${MINGW_PREFIX:-}" ]]; then prefix=$(cygpath -m "$prefix"); fi
cmake -S "SDL2-$version" -B sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_NAME_DIR="$prefix/lib" \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF -DSDL_TESTS=OFF
cmake --build sdl-build --parallel 3
cmake --install sdl-build
cp "SDL2-$version/LICENSE.txt" sdl/LICENSE.txt
