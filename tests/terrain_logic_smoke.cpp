#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "chunk.hpp"
#include "world.hpp"

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

std::shared_ptr<const std::vector<Vertex>> waitForMesh(World& world, const std::shared_ptr<Chunk>& chunk, int lod)
{
    for (int attempt = 0; attempt < 400; ++attempt) {
        world.drainCompletedMeshBuilds(16);
        world.rethrowWorkerError();
        const auto mesh = chunk->getMesh(lod);
        if (mesh != nullptr) return mesh;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    throw std::runtime_error("Timed out waiting for the chunk mesh.");
}

size_t countPositiveXBoundaryFaces(const std::vector<Vertex>& mesh)
{
    size_t count = 0;
    for (size_t face = 0; face + 3 < mesh.size(); face += 4) {
        if (mesh[face].x == 16.0f && mesh[face + 1].x == 16.0f &&
            mesh[face + 2].x == 16.0f && mesh[face + 3].x == 16.0f) {
            ++count;
        }
    }
    return count;
}

void runSmokeTests()
{
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path saveDirectory =
        std::filesystem::temp_directory_path() / ("BlockHorizonTerrainSmoke_" + std::to_string(unique));
    const std::filesystem::path chunkDirectory = saveDirectory / "chunks";
    const std::filesystem::path lodDirectory = saveDirectory / "lod";
    std::filesystem::create_directories(chunkDirectory);

    {
        World world;

        auto center = std::make_shared<Chunk>(0, 0, 0);
        center->setBlock(15, 8, 8, 3);
        center->setPipelineState(ChunkPipelineState::VoxelDataReady);
        world.setChunk(0, 0, 0, center);
        require(!world.requestMeshBuild(center, 0, 0),
            "LOD0 meshing started before all four cardinal neighbors were data-ready.");

        auto positiveX = std::make_shared<Chunk>(1, 0, 0);
        positiveX->setBlock(0, 8, 8, 4);
        positiveX->setPipelineState(ChunkPipelineState::VoxelDataReady);
        world.setChunk(1, 0, 0, positiveX);
        for (const auto& position : std::vector<ChunkPos>{
                 { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 } }) {
            auto neighbor = std::make_shared<Chunk>(position.x, position.y, position.z);
            neighbor->setPipelineState(ChunkPipelineState::VoxelDataReady);
            world.setChunk(position.x, position.y, position.z, neighbor);
        }

        require(world.requestMeshBuild(center, 0, 0), "LOD0 mesh request was not accepted.");
        auto mesh = waitForMesh(world, center, 0);
        require(countPositiveXBoundaryFaces(*mesh) == 0,
            "LOD0 emitted a face against a non-air block across the chunk border.");
        require(center->getPipelineState() == ChunkPipelineState::OptimizingMesh,
            "CPU mesh completion incorrectly marked the chunk GPU-ready.");
        center->markReadyToRender(0, mesh);
        require(center->getPipelineState() == ChunkPipelineState::ReadyToRender,
            "The chunk did not become render-ready after its mesh was marked uploaded.");

        world.setBlockWorldId(16, 8, 8, 0);
        require(world.requestMeshBuild(center, 0, 0), "LOD0 rebuild after opening the border was not accepted.");
        mesh = waitForMesh(world, center, 0);
        require(countPositiveXBoundaryFaces(*mesh) == 1,
            "LOD0 did not emit the face exposed to air across the chunk border.");

        Chunk persisted(20, 40, 20);
        persisted.setBlock(8, 8, 8, 24);
        persisted.saveToFile(chunkDirectory);
        const auto lod1File = lodDirectory / "c_20_40_20_lod1.bin";
        const auto lod2File = lodDirectory / "c_20_40_20_lod2.bin";
        require(std::filesystem::file_size(lod1File) == 512, "LOD1 map was not serialized as 8x8x8 cells.");
        require(std::filesystem::file_size(lod2File) == 64, "LOD2 map was not serialized as 4x4x4 cells.");

        require(world.requestChunkGeneration(20, 40, 20, 12345, chunkDirectory, 0),
            "Disk-backed chunk load request was not accepted.");
        std::shared_ptr<Chunk> reloaded;
        for (int attempt = 0; attempt < 400; ++attempt) {
            world.commitCompletedChunks(16);
            world.rethrowWorkerError();
            reloaded = world.getChunkShared(20, 40, 20);
            if (reloaded != nullptr &&
                reloaded->getPipelineState() == ChunkPipelineState::VoxelDataReady) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        require(reloaded != nullptr &&
            reloaded->getPipelineState() == ChunkPipelineState::VoxelDataReady,
            "Disk-backed chunk data did not finish loading.");
        require(reloaded->getBlockId(8, 8, 8) == 24,
            "The saved voxel marker was not loaded; procedural generation may have run instead.");
        require(reloaded->hasLodMaps(), "Pre-baked LOD maps were not loaded into RAM.");

        for (int64_t x = -4; x <= 4; ++x) {
            for (int64_t z = -4; z <= 4; ++z) {
                world.getChunk(x, 0, z);
            }
        }
        world.unloadChunksOutsideRadius(0, 0, 2, chunkDirectory);
        require(world.getLoadedColumnCount() <= 25,
            "RAM retained chunk columns outside the (2*radius+1)^2 cache window.");
    }

    std::filesystem::remove_all(saveDirectory);
}
}

int main()
{
    try {
        runSmokeTests();
        std::cout << "Terrain logic smoke tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Terrain logic smoke test failed: " << error.what() << '\n';
        return 1;
    }
}
