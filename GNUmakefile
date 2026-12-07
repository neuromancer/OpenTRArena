BUILD_DIR ?= build
cached_generator = $(shell sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "$(BUILD_DIR)/CMakeCache.txt" 2>/dev/null)

.PHONY: modern modern-gui
.NOTPARALLEL:

modern:
	@test -f "$(BUILD_DIR)/CMakeCache.txt" || cmake -S . -B "$(BUILD_DIR)" -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build "$(BUILD_DIR)" --config Release --target rampage-cli

modern-gui:
	sdl2-re/packaging/build-launcher.sh "$(BUILD_DIR)" rampage-gui $(if $(cached_generator),-G "$(cached_generator)")
