#!/usr/bin/env bash
set -euo pipefail

version=${1:?expected VERSION DIST_DIR}
dist=$(cd "${2:?}" && pwd)
root=$(cd "$(dirname "$0")/.." && pwd)
name="OpenTRArena-$version-linux-x86_64"
app_id=io.github.neuromancer.OpenTRArena
runtime=25.08
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user --noninteractive --assumeyes --arch=x86_64 flathub \
    "org.freedesktop.Platform//$runtime" "org.freedesktop.Sdk//$runtime"
flatpak build-init --arch=x86_64 "$tmp/app" "$app_id" org.freedesktop.Sdk org.freedesktop.Platform "$runtime"
files="$tmp/app/files"
mkdir -p "$files/bin" "$files/lib/opentrarena"
# Keep the native SDL2 library. The platform supplies OpenAL and its audio
# backends, the Vulkan loader and the C++ runtime used by its graphics drivers.
unzip -q "$dist/$name.zip" -d "$files/lib/opentrarena" \
    -x 'libopenal.so.*' 'libvulkan.so.*' 'libstdc++.so.*' 'libgcc_s.so.*' 'libpng16.so.*' 'libz.so.*'
printf '%s\n' '#!/bin/sh' 'exec /app/lib/opentrarena/rampage "$@"' > "$files/bin/rampage"
chmod +x "$files/bin/rampage"

install -Dm644 "$root/packaging/opentrarena.desktop" "$files/share/applications/$app_id.desktop"
icon_dir="$files/share/icons/hicolor/64x64/apps"
mkdir -p "$icon_dir" "$files/share/metainfo"
convert "$root/icon.ico[3]" "$icon_dir/$app_id.png"
sed -e "s/@VERSION@/${version#v}/g" -e "s/@DATE@/$(date -u +%F)/g" \
    "$root/packaging/opentrarena.metainfo.xml" > "$files/share/metainfo/$app_id.metainfo.xml"

flatpak build --runtime "$tmp/app" ldd /app/lib/opentrarena/rampage | tee "$tmp/dependencies"
if grep -F 'not found' "$tmp/dependencies"; then exit 1; fi
flatpak build-finish "$tmp/app" --command=rampage \
    --share=ipc --socket=x11 --socket=wayland --socket=pulseaudio --device=all \
    --filesystem=home:ro --filesystem=xdg-pictures --filesystem=xdg-desktop \
    --filesystem=/run/media:ro --filesystem=/media:ro --filesystem=/mnt:ro \
    '--filesystem=~/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps:ro' \
    '--filesystem=~/.var/app/com.valvesoftware.Steam/data/Steam/steamapps:ro'
flatpak build-export "$tmp/repo" "$tmp/app" stable
flatpak build-bundle --arch=x86_64 --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    "$tmp/repo" "$tmp/$name.flatpak" "$app_id" stable
test -s "$tmp/$name.flatpak"
mv "$tmp/$name.flatpak" "$dist/"
