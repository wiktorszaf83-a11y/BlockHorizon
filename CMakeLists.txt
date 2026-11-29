cmake_minimum_required(VERSION 3.15)
project(BlockHorizon LANGUAGES CXX)
include(CTest)

# ==============================================================================
# REQUIRED LIBRARY AND TOOL VERSIONS
# ==============================================================================
set(BH_REQUIRED_CXX_STANDARD 23)
set(BH_REQUIRED_SFML_VERSION "3.1.0")
set(BH_REQUIRED_VULKAN_MIN_VERSION "1.3.0")
set(BH_DEFAULT_SFML_ROOT "C:/Dev/SFML-3.1.0")
# ==============================================================================

set(CMAKE_CXX_STANDARD ${BH_REQUIRED_CXX_STANDARD})
set(CMAKE_CXX_STANDARD_REQUIRED ON)

message(STATUS "BlockHorizon: C++${BH_REQUIRED_CXX_STANDARD}, SFML ${BH_REQUIRED_SFML_VERSION}, Vulkan >= ${BH_REQUIRED_VULKAN_MIN_VERSION}")

if(NOT DEFINED SFML_DIR AND EXISTS "${BH_DEFAULT_SFML_ROOT}/lib/cmake/SFML")
    set(SFML_DIR "${BH_DEFAULT_SFML_ROOT}/lib/cmake/SFML")
endif()

find_package(SFML ${BH_REQUIRED_SFML_VERSION} COMPONENTS Window System QUIET)

if(NOT SFML_FOUND)
    message(FATAL_ERROR
        "Could not find a matching SFML version (required: ${BH_REQUIRED_SFML_VERSION}).\n"
        "Checked SFML_DIR='${SFML_DIR}'.\n"
        "Set -DSFML_DIR=\"C:/path/to/SFML-3.1.0/lib/cmake/SFML\" or install SFML ${BH_REQUIRED_SFML_VERSION}."
    )
endif()

if(SFML_VERSION VERSION_LESS BH_REQUIRED_SFML_VERSION)
    message(FATAL_ERROR
        "SFML version is too old: found ${SFML_VERSION}, required at least ${BH_REQUIRED_SFML_VERSION}."
    )
endif()

if(NOT SFML_VERSION VERSION_EQUAL BH_REQUIRED_SFML_VERSION)
    message(WARNING
        "Detected SFML ${SFML_VERSION} (preferred exact version is ${BH_REQUIRED_SFML_VERSION})."
    )
endif()

find_package(Vulkan ${BH_REQUIRED_VULKAN_MIN_VERSION} REQUIRED)

find_program(GLSLC_EXECUTABLE glslc
    HINTS
        "$ENV{VULKAN_SDK}/Bin"
        "$ENV{VULKAN_SDK}/Bin32"
        "${Vulkan_INCLUDE_DIR}/../Bin"
)

if(NOT GLSLC_EXECUTABLE)
    message(FATAL_ERROR
        "Found Vulkan libraries, but the 'glslc' shader compiler is missing.\n"
        "Verify your Vulkan SDK installation and the VULKAN_SDK environment variable."
    )
endif()

message(STATUS "Found SFML ${SFML_VERSION} and Vulkan ${Vulkan_VERSION} (glslc: ${GLSLC_EXECUTABLE})")

set(SOURCES
    main.cpp
    GraphicsEngine/camera.cpp
    GraphicsEngine/frustum.cpp
    GraphicsEngine/render.cpp
    GraphicsEngine/worldRender.cpp
    TerrainLogic/block.cpp
    TerrainLogic/chunk.cpp
    TerrainLogic/world.cpp
    TerrainLogic/generator.cpp
    TerrainLogic/player.cpp
)

add_executable(BlockHorizon ${SOURCES})

if(BUILD_TESTING)
    add_executable(TerrainLogicSmoke
        tests/terrain_logic_smoke.cpp
        GraphicsEngine/frustum.cpp
        GraphicsEngine/worldRender.cpp
        TerrainLogic/block.cpp
        TerrainLogic/chunk.cpp
        TerrainLogic/world.cpp
        TerrainLogic/generator.cpp
    )
    target_include_directories(TerrainLogicSmoke PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/GraphicsEngine
        ${CMAKE_CURRENT_SOURCE_DIR}/TerrainLogic
    )
    add_test(NAME TerrainLogicSmoke COMMAND TerrainLogicSmoke)
endif()

target_include_directories(BlockHorizon PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/GraphicsEngine
    ${CMAKE_CURRENT_SOURCE_DIR}/TerrainLogic
)

target_link_libraries(BlockHorizon PRIVATE
    SFML::Window
    SFML::System
    Vulkan::Vulkan
)

set(SHADER_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/GraphicsEngine/shaders/world.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/GraphicsEngine/shaders/world.frag"
    "${CMAKE_CURRENT_SOURCE_DIR}/GraphicsEngine/shaders/ui.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/GraphicsEngine/shaders/ui.frag"
)

set(SHADER_OUTPUT_DIR "${CMAKE_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${SHADER_OUTPUT_DIR}")
set(SPIRV_SHADERS "")

foreach(SHADER ${SHADER_SOURCES})
    get_filename_component(SHADER_NAME "${SHADER}" NAME)
    set(SPIRV "${SHADER_OUTPUT_DIR}/${SHADER_NAME}.spv")
    add_custom_command(
        OUTPUT "${SPIRV}"
        COMMAND "${GLSLC_EXECUTABLE}" --target-env=vulkan1.0 "${SHADER}" -o "${SPIRV}"
        DEPENDS "${SHADER}"
        COMMENT "Compiling shader ${SHADER_NAME} to SPIR-V"
        VERBATIM
    )
    list(APPEND SPIRV_SHADERS "${SPIRV}")
endforeach()

add_custom_target(Shaders ALL DEPENDS ${SPIRV_SHADERS})
add_dependencies(BlockHorizon Shaders)
target_compile_definitions(BlockHorizon PRIVATE
    BLOCKHORIZON_SHADER_DIR="${SHADER_OUTPUT_DIR}"
)

if(WIN32)
    target_link_libraries(BlockHorizon PRIVATE user32)
    add_custom_command(TARGET BlockHorizon POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SFML::Window>"
        "$<TARGET_FILE:SFML::System>"
        "$<TARGET_FILE_DIR:BlockHorizon>"
    )
endif()