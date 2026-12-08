#!/usr/bin/env bash
set -euo pipefail

version=${1:?expected VERSION TARGET DIST_DIR}
target=${2:?}
dist=$(cd "${3:?}" && pwd)
root=$(cd "$(dirname "$0")/.." && pwd)
name="OpenTRArena-$version-$target"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

unzip -q "$dist/$name.zip" -d "$tmp/portable"
app="$tmp/image/OpenTRArena.app/Contents"
resources="$app/Resources"
mkdir -p "$app/MacOS" "$app/Frameworks" "$resources/vulkan/icd.d"
mv "$tmp/portable/rampage-bin" "$app/MacOS/rampage"
mv "$tmp/portable/"*.dylib "$app/Frameworks/"
mv "$tmp/portable/data" "$tmp/portable/licenses" "$tmp/portable/"*.txt "$resources/"
cp "$root/macOS/OpenTESArena.icns" "$resources/OpenTRArena.icns"
jq '.ICD.library_path = "../../../Frameworks/libMoltenVK.dylib"' \
    "$tmp/portable/MoltenVK_icd.json" > "$resources/vulkan/icd.d/MoltenVK_icd.json"

# The ZIP keeps the libraries beside the executable. In an app bundle they
# live together in Frameworks, so only the executable's references change.
exe="$app/MacOS/rampage"
while IFS= read -r dep; do
    test -f "$app/Frameworks/${dep#@loader_path/}"
    install_name_tool -change "$dep" "@executable_path/../Frameworks/${dep#@loader_path/}" "$exe"
done < <(otool -L "$exe" | awk '$1 ~ /^@loader_path\// { print $1 }')
otool -L "$exe" | grep -F '@executable_path/../Frameworks/libvulkan.1.dylib' >/dev/null
lipo "$exe" -verify_arch "${target#macos-}"

cat > "$app/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
    <key>CFBundleExecutable</key><string>rampage</string>
    <key>CFBundleIdentifier</key><string>io.github.neuromancer.OpenTRArena</string>
    <key>CFBundleName</key><string>OpenTRArena</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleIconFile</key><string>OpenTRArena.icns</string>
    <key>CFBundleShortVersionString</key><string>${version#v}</string>
    <key>CFBundleVersion</key><string>${version#v}</string>
    <key>NSHighResolutionCapable</key><true/>
</dict></plist>
EOF
plutil -lint "$app/Info.plist"
codesign --force --sign - "${app%/Contents}"
codesign --verify --deep --strict "${app%/Contents}"
ln -s /Applications "$tmp/image/Applications"
for attempt in 1 2 3; do
    if hdiutil create -ov -fs HFS+ -volname OpenTRArena -srcfolder "$tmp/image" -format UDZO "$tmp/$name.dmg"; then
        break
    fi
    if [[ $attempt == 3 ]]; then exit 1; fi
    sleep "$((attempt * 5))"
done
hdiutil verify "$tmp/$name.dmg"
mv "$tmp/$name.dmg" "$dist/"
