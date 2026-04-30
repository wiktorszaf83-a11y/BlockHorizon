cmake_minimum_required(VERSION 3.15)
project(BlockHorizon)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Ścieżka do SFML (sprawdź czy folder Dev jest na dysku C!)
set(SFML_DIR "C:/Dev/SFML-3.0.2/lib/cmake/SFML")
find_package(SFML 3 COMPONENTS Graphics Window System REQUIRED)

set(SOURCES
    main.cpp
    GraphicsEngine/camera.cpp
    GraphicsEngine/render.cpp
    GraphicsEngine/worldRender.cpp
    TerrainLogic/block.cpp
    TerrainLogic/chunk.cpp
    TerrainLogic/world.cpp
    TerrainLogic/generator.cpp
    TerrainLogic/player.cpp
)

add_executable(BlockHorizon ${SOURCES} "GraphicsEngine/frustum.cpp")

target_include_directories(BlockHorizon PRIVATE 
    "C:/Dev/SFML-3.0.2/include"
    ${CMAKE_CURRENT_SOURCE_DIR}/GraphicsEngine
    ${CMAKE_CURRENT_SOURCE_DIR}/TerrainLogic
)

target_link_libraries(BlockHorizon PRIVATE 
    SFML::Graphics 
    SFML::Window 
    SFML::System 
    opengl32
)

if(WIN32)
    add_custom_command(TARGET BlockHorizon POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SFML::Graphics>"
        "$<TARGET_FILE:SFML::Window>"
        "$<TARGET_FILE:SFML::System>"
        "$<TARGET_FILE_DIR:BlockHorizon>"
    )
endif()