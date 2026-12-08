#!/usr/bin/env bash
set -euo pipefail

version=${1:?expected VERSION DIST_DIR}
dist=$(cd "${2:?}" && pwd)
root=$(cd "$(dirname "$0")/.." && pwd)
name="OpenTRArena-$version-windows-x86_64"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
unzip -q "$dist/$name.zip" -d payload
test -s payload/rampage.exe

# The uninstaller removes individual packaged files and then empty folders so
# players can safely keep their own game data in the installation directory.
(
    cd payload
    find . -depth ! -name . | while IFS= read -r path; do
        command=Delete
        if [[ -d "$path" ]]; then command=RMDir; fi
        path=${path#./}
        printf '%s "$INSTDIR\\%s"\n' "$command" "${path//\//\\}"
    done
) > uninstall-files.nsh
makensis -NOCD -V3 "-DVERSION=${version#v}" "-DPACKAGE_DIR=$tmp" "-DICON=$root/icon.ico" \
    "-DOUTPUT=$tmp/$name-setup.exe" "$root/packaging/windows-installer.nsi"
test -s "$name-setup.exe"
mv "$name-setup.exe" "$dist/"
