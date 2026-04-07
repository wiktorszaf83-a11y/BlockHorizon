cmake_minimum_required(VERSION 3.10)
project(LepszyMinecraft)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED True)

# Wymusza generowanie pliku compile_commands.json w folderze Build/
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_INCLUDES OFF)


# Dodanie wszystkich plików źródłowych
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

# Tworzenie pliku wykonywalnego
add_executable(${PROJECT_NAME} ${SOURCES})

# Dodanie folderów nagłówkowych
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/GraphicsEngine
    ${CMAKE_SOURCE_DIR}/TerrainLogic
)

# Linkowanie bibliotek SFML oraz OpenGL do naszego projektu
target_link_libraries(${PROJECT_NAME} PRIVATE
    sfml-graphics
    sfml-window
    sfml-system
    opengl32
)