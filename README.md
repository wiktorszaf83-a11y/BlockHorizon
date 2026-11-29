# BlockHorizon

BlockHorizon is a C++23 voxel terrain demo. SFML provides the window and input
events; all world rendering is performed with Vulkan.

## Requirements

- Windows 10 or later
- CMake 3.15 or later
- Visual Studio 2022 with the C++ desktop workload
- Vulkan SDK 1.3 or later, including `glslc`
- SFML 3.1 or later (the default CMake lookup path is `C:/Dev/SFML-3.1.0`)

Set `SFML_DIR` if SFML is installed elsewhere. CMake discovers Vulkan through
the SDK and compiles the GLSL shaders to SPIR-V as part of the build.

## Build

```powershell
cmake -S . -B build
cmake --build build --config Debug
```

Run `build/Debug/BlockHorizon.exe` from the directory where you want saves
stored. The main menu lets you create a seeded world or load an existing one;
world data is written to `BlockHorizon/saves/<world_name>/`. Use WASD to walk,
Space to jump, and Left Shift to sprint. Hold and drag the right mouse button
to look, press F to toggle the free-fly debug camera, and press Escape to open
the pause menu. The main and pause menus both include `Ustawienia`; use
`Render Distance` to choose 4-24 chunks (default 10). The setting is persisted
in `BlockHorizon/settings.cfg` and applies to chunk streaming, unloading, and
LOD selection. The pause menu can resume or save and return to the main menu;
closing the window during gameplay also saves. The cursor stays visible and
unconfined; the normal title bar includes the window controls, including
minimize.

## World generation

The seeded generator streams chunks radially around the player, prioritizing
generation and LOD meshing by squared player distance on a dynamic `std::jthread`
worker pool. The main thread commits up to eight generated chunks and six
completed mesh builds per frame. Domain-warped Perlin FBM drives varied terrain,
biomes, ores, caves, and rivers; trees and villages are placed deterministically
across chunk borders. Chunks outside the active circular radius are unloaded and
stored as voxel arrays in each world's `chunks` directory. World metadata and
the player/camera state are stored in `world.dat` and `world.meta`.

The renderer creates a Vulkan instance, Win32 surface, device, swapchain,
depth attachments, graphics pipeline, and per-frame command/synchronization
resources. It ranks compatible physical devices by GPU class, device-local
memory, and image-size capability, rejecting CPU devices whenever a non-CPU
device is available; the selected device is logged at startup. Swapchain
resources are recreated when the window size changes. Chunk meshes are built
asynchronously at three distance-based detail levels and rendered through
Vulkan GPU pipelines and buffers (no CPU pixel-buffer renderer).
The renderer uses frustum and temporal GPU occlusion culling, front-to-back
chunk ordering, depth testing, and neighbor-face removal. The window title
periodically reports FPS, visible/total chunks, draw calls, and rendered
vertices.
