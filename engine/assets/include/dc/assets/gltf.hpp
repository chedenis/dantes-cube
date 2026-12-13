#pragma once
// glTF 2.0 model loading (frozen interface). Reads binary .glb files (and
// .gltf files whose buffers and images are embedded) into one flat, CPU-side
// triangle mesh: every primitive of every mesh node is baked into model space
// with its node transform, so static props and characters exported from Tripo,
// Blender or Blockbench load as one drawable piece. Skins and animations are
// not read (the client animates models procedurally).
//
// Pure CPU code with no renderer dependency; the vertex layout matches
// render::ModelVertex so the client can upload the result directly.

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::assets {

struct MeshVertex {
    vec3 position{0.0f};
    f32 u = 0.0f;
    vec3 normal{0.0f, 1.0f, 0.0f};
    f32 v = 0.0f; // v = 0 is the top row of the image (glTF convention)
};
static_assert(sizeof(MeshVertex) == 32);

struct LoadedModel {
    std::vector<MeshVertex> vertices;
    std::vector<u32> indices;          // triangle list, counter-clockwise front faces
    std::vector<u8> baseColorImage;    // encoded image bytes of the first textured material (PNG/JPEG)
    std::string baseColorMime;         // "image/png", "image/jpeg" or empty
    vec4 baseColorFactor{1.0f};        // linear RGBA multiplier of that material
    bool doubleSided = false;
    vec3 boundsMin{0.0f};
    vec3 boundsMax{0.0f};
    std::string generator;             // asset.generator, e.g. "Tripo"
};

struct LoadError {
    std::string message;
};

// Parses a .glb (or self-contained .gltf) from memory. Returns nullopt and
// fills *error (when given) for malformed files or files without triangles.
std::optional<LoadedModel> parseGltf(std::span<const u8> bytes, LoadError* error = nullptr);
std::optional<LoadedModel> loadGltf(const std::filesystem::path& path, LoadError* error = nullptr);

struct FitOptions {
    f32 height = 1.8f;        // metres from feet to the top of the head
    f32 yawDegrees = 0.0f;    // turn about +Y before fitting (Tripo faces +Z; the engine faces -Z: use 180)
};

// Rotates, scales and moves the model so its feet sit at y = 0, centred on
// x = z = 0, with the requested height; recomputes the bounds. Returns the
// uniform scale that was applied.
f32 fitToHeight(LoadedModel& model, const FitOptions& options);

} // namespace dc::assets
