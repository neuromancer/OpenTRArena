set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
find_package(Vulkan QUIET)
if(Vulkan_FOUND AND CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    enable_language(OBJCXX)
endif()
find_package(SDL2 REQUIRED)
find_package(PNG 1.6 REQUIRED)
find_package(OpenAL CONFIG QUIET PATH_SUFFIXES opt/openal-soft/lib/cmake/OpenAL)
if(NOT TARGET OpenAL::OpenAL)
    find_package(OpenAL REQUIRED)
endif()

# The retail score uses Miles XMIDI sequences and the game's own AdLib bank.
include(FetchContent)
set(WITH_EMBEDDED_BANKS OFF)
foreach(core IN ITEMS DOSBOX NUKED OPAL JAVA ESFMU MAME)
    set(USE_${core}_EMULATOR OFF)
endforeach()
set(USE_YMFM_EMULATOR ON)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(adlmidi
    URL https://codeload.github.com/Wohlstand/libADLMIDI/tar.gz/99c5e03a5cf9b4fdf35b53efddb853c96320d50f
    URL_HASH SHA256=c4c4a9c57d0e925ff4c2e8a8630e3cd4e99d60604300743b6764440cfbd1a773)
FetchContent_MakeAvailable(adlmidi)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sdl2-re/CMakeLists.txt")
    message(FATAL_ERROR "Initialize the shared controls with git submodule update --init sdl2-re")
endif()
include(CTest)
option(SDL2_RE_LAUNCHER "Build Rampage with the Slint launcher and binding editor" OFF)
set(SDL2_RE_MT32 ON)
add_subdirectory(sdl2-re)
add_subdirectory(components)
set(src OpenTESArena/src)
add_library(rampage-game OBJECT
    ${src}/Rampage/Main.cpp
    ${src}/Rampage/Actors.cpp
    ${src}/Rampage/Cinematic.cpp
    ${src}/Rampage/GameData.cpp
    ${src}/Rampage/GameplayHud.cpp
    ${src}/Rampage/MenuArt.cpp
    ${src}/Rampage/Music.cpp
    ${src}/Rampage/Mt32Music.cpp
    ${src}/Rampage/Level.cpp
    ${src}/Rampage/Lighting.cpp
    ${src}/Rampage/LevelRenderer.cpp
    ${src}/Rampage/SaveGame.cpp
    ${src}/Rampage/SaveMenu.cpp
    ${src}/Rampage/Scene.cpp
    ${src}/Rampage/Screenshot.cpp
    ${src}/Assets/CFAFile.cpp
    ${src}/Assets/CIFFile.cpp
    ${src}/Assets/DFAFile.cpp
    ${src}/Assets/FLCFile.cpp
    ${src}/Assets/ExeUnpacker.cpp
    ${src}/Assets/Compression.cpp
    ${src}/Assets/IMGFile.cpp
    ${src}/Assets/INFFile.cpp
    ${src}/Assets/COLFile.cpp
    ${src}/Assets/VOCFile.cpp
    ${src}/Assets/TextureAsset.cpp
    ${src}/Audio/AudioManager.cpp)
target_include_directories(rampage-game PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" ${SDL2_INCLUDE_DIR})
target_include_directories(rampage-game PRIVATE "${adlmidi_SOURCE_DIR}/src/midiseq")
target_link_libraries(rampage-game PUBLIC components ${SDL2_LIBRARY} PNG::PNG ADLMIDI sdl2-re-input sdl2-re-mt32)
if(WIN32)
    target_link_libraries(rampage-game PUBLIC shell32)
endif()
if(TARGET OpenAL::OpenAL)
    target_link_libraries(rampage-game PUBLIC OpenAL::OpenAL)
else()
    target_include_directories(rampage-game PRIVATE ${OPENAL_INCLUDE_DIR})
    target_link_libraries(rampage-game PUBLIC ${OPENAL_LIBRARY})
endif()

# The same renderer, camera, window and draw commands used by the original engine.
set(render_sources
    Entities/EntityAnimationDefinition Entities/EntityAnimationInstance
    Voxels/VoxelDoorAnimationInstance
    Player/WeaponAnimation Player/WeaponAnimationUtils Assets/FontFile UI/FontDefinition UI/TextRenderUtils
    Rendering/Renderer Rendering/RendererUtils Rendering/Window Rendering/RenderBackend
    Rendering/RenderBuffer Rendering/RenderCamera Rendering/RenderDrawCall Rendering/RenderDrawCommand
    Rendering/RenderFrameSettings Rendering/RenderInitSettings Rendering/RenderMaterialUtils
    Rendering/RenderMeshInstance Rendering/RenderTextureUtils Rendering/Sdl2DSoft3DRenderBackend
    Rendering/SdlUiRenderer Rendering/SoftwareRenderer
    Game/Options Math/ArenaMathUtils Math/BoundingBox Math/MathUtils Math/Matrix4 Math/Random Math/Rect Math/Vector2 Math/Vector3
    UI/Surface UI/UiDrawCommand Utilities/Platform Voxels/VoxelUtils World/ChunkUtils)
foreach(source IN LISTS render_sources)
    target_sources(rampage-game PRIVATE "${src}/${source}.cpp")
endforeach()
find_package(Threads REQUIRED)
target_link_libraries(rampage-game PUBLIC Threads::Threads)
foreach(mesh IN ITEMS DiagonalType1.obj DiagonalType2.obj)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/data/meshes/${mesh}" "${CMAKE_CURRENT_BINARY_DIR}/data/meshes/${mesh}" COPYONLY)
endforeach()
if(Vulkan_FOUND)
    target_sources(rampage-game PRIVATE ${src}/Rendering/VulkanRenderBackend.cpp)
    target_link_libraries(rampage-game PUBLIC Vulkan::Vulkan)
    target_compile_definitions(rampage-game PUBLIC HAVE_VULKAN=1 PRIVATE VULKAN_HPP_NO_EXCEPTIONS=1 VULKAN_HPP_NO_SMART_HANDLE=1)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        target_sources(rampage-game PRIVATE ${src}/Rampage/MacWindow.mm)
        target_link_libraries(rampage-game PUBLIC "-framework AppKit")
    endif()
    file(GLOB shaders CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/shaders/*.spv")
    foreach(shader IN LISTS shaders)
        get_filename_component(name "${shader}" NAME)
        configure_file("${shader}" "${CMAKE_CURRENT_BINARY_DIR}/data/shaders/${name}" COPYONLY)
    endforeach()
    message(STATUS "Rampage modern mode: Vulkan")
else()
    message(STATUS "Install Vulkan development files and reconfigure to enable modern mode")
endif()

add_executable(rampage ${src}/Rampage/Controls.cpp)
target_link_libraries(rampage PRIVATE rampage-game)
if(TARGET sdl2-re-launcher)
    target_link_libraries(rampage PRIVATE sdl2-re-launcher)
    target_compile_definitions(rampage PRIVATE RAMPAGE_LAUNCHER=1)
    add_executable(rampage-cli ${src}/Rampage/Controls.cpp)
    target_link_libraries(rampage-cli PRIVATE rampage-game)
    set(default_variant rampage-gui)
else()
    set(default_variant rampage-cli)
endif()

# Keep the usual executable name and a stable name for each make target.
set(variant_file "$<TARGET_FILE_DIR:rampage>/${default_variant}${CMAKE_EXECUTABLE_SUFFIX}")
add_custom_target(${default_variant} ALL
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:rampage>" "${variant_file}"
    DEPENDS rampage VERBATIM)
set_property(DIRECTORY APPEND PROPERTY ADDITIONAL_CLEAN_FILES "${variant_file}")

if(BUILD_TESTING)
    if(TARGET sdl2-re-launcher)
        add_test(NAME launcher_help COMMAND rampage --help)
        set_tests_properties(launcher_help PROPERTIES PASS_REGULAR_EXPRESSION "--launcher  Open the launcher" TIMEOUT 10)
        add_test(NAME cli_help COMMAND rampage-cli --classic --help)
        set_tests_properties(cli_help PROPERTIES FAIL_REGULAR_EXPRESSION "--launcher" TIMEOUT 10)
    endif()
    set(RAMPAGE_TEST_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gamedata/full" CACHE PATH
        "Directory containing the retail GLOBAL.BSA and GAME.MIF for the opening-level test")
    set(test_data "${RAMPAGE_TEST_DATA_DIR}")
    if(NOT EXISTS "${test_data}/GAME.MIF" AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/gamedata/full/GAME.MIF")
        set(test_data "${CMAKE_CURRENT_BINARY_DIR}/gamedata/full")
    endif()
    if(EXISTS "${test_data}/GLOBAL.BSA" AND EXISTS "${test_data}/GAME.MIF")
        add_test(NAME retail_opening COMMAND rampage --check "${test_data}")
        set_tests_properties(retail_opening PROPERTIES PASS_REGULAR_EXPRESSION
            "Cyberdyne Ground Level .* level1[.]inf .* 100x100 .* spawn 16[.]5,28[.]5 .* 522 flats .* 100 enemies .* FLOR f7be0bd9 MAP1 3fb4d6ce MENU eb80f672")
    endif()
endif()
