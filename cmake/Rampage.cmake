set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
find_package(SDL2 REQUIRED)

add_subdirectory(components)
set(src OpenTESArena/src)
add_executable(rampage
    ${src}/Rampage/Main.cpp
    ${src}/Rampage/Level.cpp
    ${src}/Rampage/LevelRenderer.cpp
    ${src}/Rampage/Scene.cpp
    ${src}/Assets/CFAFile.cpp
    ${src}/Assets/DFAFile.cpp
    ${src}/Assets/Compression.cpp
    ${src}/Assets/IMGFile.cpp
    ${src}/Assets/COLFile.cpp)
target_include_directories(rampage PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" ${SDL2_INCLUDE_DIR})
target_link_libraries(rampage PRIVATE components ${SDL2_LIBRARY})

# The same renderer, camera, window and draw commands used by the original engine.
set(render_sources
    Rendering/Renderer Rendering/RendererUtils Rendering/Window Rendering/RenderBackend
    Rendering/RenderBuffer Rendering/RenderCamera Rendering/RenderDrawCall Rendering/RenderDrawCommand
    Rendering/RenderFrameSettings Rendering/RenderInitSettings Rendering/RenderMaterialUtils
    Rendering/RenderMeshInstance Rendering/RenderTextureUtils Rendering/Sdl2DSoft3DRenderBackend
    Rendering/SdlUiRenderer Rendering/SoftwareRenderer
    Game/Options Math/BoundingBox Math/MathUtils Math/Matrix4 Math/Random Math/Rect Math/Vector2 Math/Vector3 Math/Vector4
    UI/Surface UI/UiDrawCommand Utilities/Color Utilities/Platform Voxels/VoxelUtils World/ChunkUtils World/Coord)
foreach(source IN LISTS render_sources)
    target_sources(rampage PRIVATE "${src}/${source}.cpp")
endforeach()
find_package(Threads REQUIRED)
target_link_libraries(rampage PRIVATE Threads::Threads)
find_package(Vulkan QUIET)
if(Vulkan_FOUND)
    target_sources(rampage PRIVATE ${src}/Rendering/VulkanRenderBackend.cpp)
    target_link_libraries(rampage PRIVATE Vulkan::Vulkan)
    target_compile_definitions(rampage PRIVATE HAVE_VULKAN=1 VULKAN_HPP_NO_EXCEPTIONS=1 VULKAN_HPP_NO_SMART_HANDLE=1)
    file(GLOB shaders CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/data/shaders/*.spv")
    foreach(shader IN LISTS shaders)
        get_filename_component(name "${shader}" NAME)
        configure_file("${shader}" "${CMAKE_CURRENT_BINARY_DIR}/data/shaders/${name}" COPYONLY)
    endforeach()
    message(STATUS "Rampage modern mode: Vulkan")
else()
    message(STATUS "Install Vulkan development files and reconfigure to enable modern mode")
endif()

include(CTest)
if(BUILD_TESTING)
    set(RAMPAGE_TEST_DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gamedata/full" CACHE PATH
        "Directory containing the retail GLOBAL.BSA and GAME.MIF for the opening-level test")
    set(test_data "${RAMPAGE_TEST_DATA_DIR}")
    if(NOT EXISTS "${test_data}/GAME.MIF" AND EXISTS "${CMAKE_CURRENT_BINARY_DIR}/gamedata/full/GAME.MIF")
        set(test_data "${CMAKE_CURRENT_BINARY_DIR}/gamedata/full")
    endif()
    if(EXISTS "${test_data}/GLOBAL.BSA" AND EXISTS "${test_data}/GAME.MIF")
        add_test(NAME retail_opening COMMAND rampage --check "${test_data}")
        set_tests_properties(retail_opening PROPERTIES PASS_REGULAR_EXPRESSION
            "Cyberdyne Ground Level .* level1[.]inf .* 100x100 .* spawn 16[.]5,28[.]5 .* 622 flats .* FLOR f7be0bd9 MAP1 3fb4d6ce MENU eb80f672")
    endif()
endif()
