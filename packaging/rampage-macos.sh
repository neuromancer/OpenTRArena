#!/bin/sh
dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export VK_DRIVER_FILES="${VK_DRIVER_FILES:-$dir/MoltenVK_icd.json}"
export SDL_VULKAN_LIBRARY="${SDL_VULKAN_LIBRARY:-$dir/libvulkan.1.dylib}"
exec "$dir/rampage-bin" "$@"
