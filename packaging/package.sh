#!/usr/bin/env bash
set -euo pipefail

version=${1:?expected VERSION TARGET BUILD_DIR OUTPUT_DIR}
target=${2:?}
build=$(cd "${3:?}" && pwd)
mkdir -p "${4:?}"
out=$(cd "$4" && pwd)
[[ "$version" =~ ^[A-Za-z0-9._-]+$ ]]
archive="OpenTRArena-$version-$target.zip"
test ! -e "$out/$archive"
tmp=$(mktemp -d "$out/.package.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
stage="$tmp/contents"
mkdir -p "$stage/data/shaders" "$stage/data/meshes" "$stage/licenses/libADLMIDI"
cp LICENSE.txt "$stage"
cp packaging/README.txt "$stage"
mkdir -p "$stage/licenses/sdl2-re"
cp sdl2-re/LICENSE sdl2-re/packaging/NFD-LICENSE.txt "$stage/licenses/sdl2-re/"
cp sdl2-re/third_party/sc-controller/ADDITIONAL-LICENSES "$stage/licenses/sdl2-re/controller-art.txt"
cp sdl2-re/third_party/steam-deck/README.md "$stage/licenses/sdl2-re/steam-deck.md"
cp sdl2-re/NOTICE.md "$stage/licenses/sdl2-re/"
cp "$build/_deps/slint-src/LICENSES/GPL-3.0-only.txt" "$stage/licenses/sdl2-re/Slint-GPL-3.0.txt"
cp "$build"/data/shaders/*.spv "$stage/data/shaders/"
cp "$build"/data/meshes/DiagonalType{1,2}.obj "$stage/data/meshes/"
test -s "$stage/data/shaders/Basic.spv"

adlmidi="$build/_deps/adlmidi-src"
for notice in LICENSE LICENSE.GPL-3.txt LICENSE.LGPL-2.1.txt src/chips/LICENSE.txt src/chips/ymfm/LICENSE \
    src/midiseq/LICENSE.txt src/models/LICENSE.txt src/structures/LICENSE src/wopl/LICENSE.txt; do
    mkdir -p "$stage/licenses/libADLMIDI/$(dirname "$notice")"
    cp "$adlmidi/$notice" "$stage/licenses/libADLMIDI/$notice"
done

mkdir -p "$stage/licenses/libmt32emu"
cp "$build"/_deps/munt-src/mt32emu/{AUTHORS.txt,COPYING.txt,COPYING.LESSER.txt} "$stage/licenses/libmt32emu/"

case "$target" in
linux-x86_64)
    cp "$build/rampage" "$stage/rampage"
    deps=$(ldd "$build/rampage")
    while read -r name arrow path rest; do
        [[ "$arrow" == '=>' ]] || continue
        case "$name" in
            libSDL2*.so*|libopenal.so*|libpng16.so*|libvulkan.so*|libstdc++.so*|libgcc_s.so*|libz.so*)
                cp -L "$path" "$stage/$name" ;;
        esac
    done <<< "$deps"
    for lib in libSDL2-2.0.so.0 libopenal.so.1 libpng16.so.16 libvulkan.so.1; do test -s "$stage/$lib"; done
    patchelf --force-rpath --set-rpath '$ORIGIN' "$stage/rampage"
    for pkg in libsdl2-dev libopenal-dev libpng-dev libvulkan-dev libstdc++6 libgcc-s1 zlib1g; do
        cp -L "/usr/share/doc/$pkg/copyright" "$stage/licenses/$pkg.txt"
    done
    ;;
macos-arm64|macos-x86_64)
    prefix=${RAMPAGE_MACOS_PREFIX:-$(brew --prefix)}
    molten="$prefix/opt/molten-vk"
    cp packaging/rampage-macos.sh "$stage/rampage"
    jq '.ICD.library_path = "./libMoltenVK.dylib"' "$molten/etc/vulkan/icd.d/MoltenVK_icd.json" > "$stage/MoltenVK_icd.json"
    sources=("$build/rampage" "$molten/lib/libMoltenVK.dylib")
    names=(rampage-bin libMoltenVK.dylib)
    for ((i=0; i<${#sources[@]}; ++i)); do
        src=${sources[i]}
        dest="$stage/${names[i]}"
        cp -L "$src" "$dest"
        chmod u+w "$dest"
        first=2
        if [[ "$dest" == *.dylib ]]; then
            first=3 # otool lists the library's own install name first.
            install_name_tool -id "@loader_path/${names[i]}" "$dest"
        fi
        while IFS= read -r dep; do
            name=${dep##*/}
            case "$dep" in
                /usr/lib/*|/System/Library/*) continue ;;
                @loader_path/*) source_path="$(dirname "$src")/${dep#@loader_path/}" ;;
                @rpath/*)
                    source_path="$(dirname "$src")/$name"
                    if [[ ! -f "$source_path" ]]; then source_path="$build/sdl/lib/$name"; fi
                    if [[ ! -f "$source_path" ]]; then source_path="$prefix/lib/$name"; fi ;;
                /*) source_path=$dep ;;
                *) echo "Cannot locate $dep used by $src" >&2; exit 1 ;;
            esac
            test -f "$source_path"
            if ! printf '%s\n' "${names[@]}" | grep -Fxq "$name"; then
                sources+=("$source_path")
                names+=("$name")
            fi
            install_name_tool -change "$dep" "@loader_path/$name" "$dest"
        done < <(otool -L "$src" | tail -n +"$first" | sed -E 's/^[[:space:]]+//; s/ \(compatibility version.*$//')
        lipo "$dest" -verify_arch "${target#macos-}"
        codesign --force --sign - "$dest"
        codesign --verify "$dest"
    done
    test -s "$stage/libvulkan.1.dylib"
    cp "${SDL2DIR:-$build/sdl}/LICENSE.txt" "$stage/licenses/SDL2.txt"
    cp "$prefix/opt/libpng/LICENSE" "$stage/licenses/libpng.txt"
    cp "$prefix/opt/openal-soft/COPYING" "$stage/licenses/OpenAL-Soft.txt"
    cp "$prefix/opt/vulkan-loader/LICENSE.txt" "$stage/licenses/Vulkan-Loader.txt"
    cp "$molten/LICENSE" "$stage/licenses/MoltenVK.txt"
    ;;
windows-x86_64)
    cp "$build/rampage.exe" "$stage/rampage.exe"
    binaries=("$stage/rampage.exe")
    for ((i=0; i<${#binaries[@]}; ++i)); do
        while read -r name; do
            [[ ! -e "$stage/$name" ]] || continue
            for path in "$build/sdl/bin/$name" "${MINGW_PREFIX:?}/bin/$name"; do
                if [[ -f "$path" ]]; then
                    cp -L "$path" "$stage/$name"
                    binaries+=("$stage/$name")
                    break
                fi
            done
        done < <(objdump -p "${binaries[i]}" | awk '/DLL Name:/ {print $3}' | tr -d '\r')
    done
    test -s "$stage/SDL2.dll"
    test -s "$stage/vulkan-1.dll"
    cp "$build/sdl/LICENSE.txt" "$stage/licenses/SDL2.txt"
    for notice in "$MINGW_PREFIX"/share/licenses/{openal*,libpng*,vulkan-loader,zlib*,libc++*,libunwind*,compiler-rt*,winpthread*,libwinpthread*}; do
        if [[ -d "$notice" ]]; then cp -RL "$notice" "$stage/licenses/"; fi
    done
    ;;
*) echo "Unknown release target $target" >&2; exit 1 ;;
esac

sdl2-re/packaging/verify-sdl2.sh "$stage"
(cd "$stage" && zip -q -9 -r "$tmp/$archive" .)
unzip -tq "$tmp/$archive"
mkdir "$tmp/verify"
unzip -q "$tmp/$archive" -d "$tmp/verify"
if [[ "$target" == macos-arm64 && $(uname -m) == x86_64 ]]; then
    for binary in "$tmp/verify/rampage-bin" "$tmp/verify/"*.dylib; do
        lipo "$binary" -verify_arch arm64
        codesign --verify --strict "$binary"
        vtool -show-build "$binary" | awk '$1 == "minos" {
            split($2, v, "."); found = 1; if (v[1] > 15 || (v[1] == 15 && v[2] > 0)) bad = 1
        } END { exit (!found || bad) }'
    done
else
    (
        cd "$tmp/verify"
        if [[ "$target" == windows-* ]]; then
            PATH='/usr/bin:/c/Windows/System32:/c/Windows' ./rampage.exe --help
        else
            ./rampage --help
        fi
    ) | grep -F -- '--launcher  Open the launcher'
fi
mv "$tmp/$archive" "$out/$archive"
