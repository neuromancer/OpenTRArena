#!/usr/bin/env bash
set -euo pipefail
exec "$(dirname "$0")/../sdl2-re/packaging/build-sdl2.sh" "${1:-build/sdl}"
