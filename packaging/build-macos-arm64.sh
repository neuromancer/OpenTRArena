#!/usr/bin/env bash
set -euo pipefail

version=${1:?expected VERSION}
prefix="$PWD/build/arm64-deps"
export MACOSX_DEPLOYMENT_TARGET=15.0
export RAMPAGE_MACOS_PREFIX="$prefix"
export SDL2DIR="$PWD/build/sdl"
mkdir -p "$prefix/opt" "$prefix/lib"

# Homebrew's macOS 15 ARM bottles supply the same libraries as a native
# build. Verify each archive before extracting it into the target prefix.
bottle() {
    local formula=$1 sha=$2 dir="$prefix/opt/$1"
    local archive="$prefix/$1.tar.gz"
    curl -fsSL --retry 3 -H 'Authorization: Bearer QQ==' \
        "https://ghcr.io/v2/homebrew/core/$formula/blobs/sha256:$sha" -o "$archive"
    printf '%s  %s\n' "$sha" "$archive" | shasum -a 256 -c -
    mkdir -p "$dir"
    tar -xzf "$archive" -C "$dir" --strip-components 2
    if [[ -n ${3:-} ]]; then
        local lib
        lib=$(realpath "$dir/lib/$3")
        chmod u+w "$lib"
        install_name_tool -id "@rpath/$3" "$lib"
        codesign --force --sign - "$lib"
        ln -sf "$lib" "$prefix/lib/$3"
    fi
}
bottle libpng 6461c4dde6a693b559c531357b32126bd649ab67f53db5a5b70c25a5c12de4f1 libpng16.16.dylib
bottle openal-soft 1648060f2a8454167d03de328d509551a3629f5c0f240d18d1715baf4695428a libopenal.1.dylib
bottle vulkan-headers 64cb4ed61848cac6cbe070562d383f6d50a402524dee42f2a19ec0546736fe10
bottle vulkan-loader 4b99cecb4fe7115a6faf770cfa9e8f14426c24baa6e4566e2473fe5beedad5af libvulkan.1.dylib
bottle molten-vk fb4d355feaf8f36631695721b1ea2ac2e63cfdced0f3044c85ed8e6305a9acbc libMoltenVK.dylib

# CMake uses this target for native SDL2, the game and Slint's runtime.
# Slint builds its UI compiler for the Intel host.
export CMAKE_TOOLCHAIN_FILE="$prefix/toolchain.cmake"
cat > "$CMAKE_TOOLCHAIN_FILE" <<'EOF'
set(CMAKE_SYSTEM_NAME Darwin)
set(CMAKE_SYSTEM_PROCESSOR arm64)
set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "")
EOF
rustup target add aarch64-apple-darwin
packaging/build-sdl2.sh "$SDL2DIR"
sdl2-re/packaging/build-launcher.sh build rampage-gui \
    -DRust_CARGO_TARGET=aarch64-apple-darwin \
    -DPNG_PNG_INCLUDE_DIR="$prefix/opt/libpng/include" \
    -DPNG_LIBRARY_RELEASE="$prefix/opt/libpng/lib/libpng16.16.dylib" \
    -DOpenAL_DIR="$prefix/opt/openal-soft/lib/cmake/OpenAL" \
    -DCMAKE_REQUIRE_FIND_PACKAGE_Vulkan=ON \
    -DVulkan_INCLUDE_DIR="$prefix/opt/vulkan-headers/include" \
    -DVulkan_LIBRARY="$prefix/opt/vulkan-loader/lib/libvulkan.1.dylib"
cmake --build build --target rampage-cli sdl2-re-input-test --parallel 3
packaging/package.sh "$version" macos-arm64 build dist
