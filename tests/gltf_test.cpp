// glTF loading (dc::assets): the real player model from game/assets/models,
// plus small hand-written .gltf files for node transforms, generated normals,
// mirrored winding and malformed input.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "dc/assets/gltf.hpp"

using namespace dc;
using namespace dc::assets;

namespace {

std::span<const u8> bytesOf(const std::string& s) { return {reinterpret_cast<const u8*>(s.data()), s.size()}; }

// One triangle (0,0,0) (1,0,0) (0,1,0), counter-clockwise seen from +Z, as a
// base64 buffer: 3 x vec3 float positions = 36 bytes. Node transform given.
std::string triangleGltf(const std::string& node) {
    // Floats: 0 0 0 | 1 0 0 | 0 1 0
    const std::string b64 = "AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA";
    return R"({"asset":{"version":"2.0","generator":"test"},
      "buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,)" + b64 + R"("}],
      "bufferViews":[{"buffer":0,"byteLength":36}],
      "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
      "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
      "nodes":[)" + node + R"(],
      "scenes":[{"nodes":[0]}],"scene":0})";
}

} // namespace

TEST(Gltf, LoadsThePlayerModel) {
    LoadError err;
    const auto m = loadGltf(DC_AVATAR_GLB, &err);
    ASSERT_TRUE(m) << err.message;
    EXPECT_EQ(m->generator, "Tripo");
    EXPECT_EQ(m->vertices.size(), 10660u);
    EXPECT_EQ(m->indices.size(), 31434u);
    EXPECT_TRUE(m->doubleSided);
    EXPECT_EQ(m->baseColorMime, "image/jpeg");
    ASSERT_GT(m->baseColorImage.size(), 1000u);
    EXPECT_EQ(m->baseColorImage[0], 0xFF);
    EXPECT_EQ(m->baseColorImage[1], 0xD8);
    EXPECT_NEAR(m->boundsMin.y, 0.0f, 1e-4f);
    EXPECT_NEAR(m->boundsMax.y, 1.0f, 1e-4f);
    for (u32 i : m->indices)
        ASSERT_LT(i, m->vertices.size());
    for (const MeshVertex& v : m->vertices) {
        ASSERT_NEAR(glm::length(v.normal), 1.0f, 1e-3f);
        ASSERT_GE(v.u, -0.01f);
        ASSERT_LE(v.u, 1.01f);
    }
}

TEST(Gltf, FitsToPlayerHeightFacingMinusZ) {
    auto m = loadGltf(DC_AVATAR_GLB);
    ASSERT_TRUE(m);
    // The face (eyes) of the Tripo export points to +Z: the frontmost vertex
    // in the head band ends up at -Z after a 180 degree turn.
    const f32 scale = fitToHeight(*m, {1.8f, 180.0f});
    EXPECT_NEAR(scale, 1.8f, 1e-3f);
    EXPECT_NEAR(m->boundsMin.y, 0.0f, 1e-4f);
    EXPECT_NEAR(m->boundsMax.y, 1.8f, 1e-4f);
    EXPECT_NEAR(m->boundsMin.x + m->boundsMax.x, 0.0f, 1e-3f);
    EXPECT_NEAR(m->boundsMin.z + m->boundsMax.z, 0.0f, 1e-3f);
    // Most outward-facing normals in the face band (y 1.0..1.4 m) point to -Z.
    f32 towardMinusZ = 0.0f;
    for (const MeshVertex& v : m->vertices)
        if (v.position.y > 1.0f && v.position.y < 1.4f && std::abs(v.position.x) < 0.15f)
            towardMinusZ += v.position.z < 0.0f ? -v.normal.z : 0.0f;
    EXPECT_GT(towardMinusZ, 10.0f);
}

TEST(Gltf, AppliesNodeTransformsAndGeneratesNormals) {
    const auto m = parseGltf(bytesOf(triangleGltf(R"({"mesh":0,"translation":[10,0,0],"scale":[2,2,2]})")));
    ASSERT_TRUE(m);
    ASSERT_EQ(m->vertices.size(), 3u);
    ASSERT_EQ(m->indices.size(), 3u);
    EXPECT_EQ(m->vertices[1].position, vec3(12, 0, 0));
    EXPECT_EQ(m->vertices[2].position, vec3(10, 2, 0));
    for (const MeshVertex& v : m->vertices)
        EXPECT_NEAR(v.normal.z, 1.0f, 1e-5f) << "generated normal follows the counter-clockwise winding";
    EXPECT_EQ(m->boundsMin, vec3(10, 0, 0));
    EXPECT_EQ(m->boundsMax, vec3(12, 2, 0));
    EXPECT_TRUE(m->baseColorImage.empty());
}

TEST(Gltf, MirroredNodeKeepsFacesPointingOut) {
    const auto m = parseGltf(bytesOf(triangleGltf(R"({"mesh":0,"scale":[1,1,-1]})")));
    ASSERT_TRUE(m);
    // Mirroring z does not change this flat triangle's positions, but the
    // winding is reversed so the front face keeps facing the mirrored normal.
    const vec3 a = m->vertices[m->indices[0]].position, b = m->vertices[m->indices[1]].position,
               c = m->vertices[m->indices[2]].position;
    EXPECT_LT(glm::cross(b - a, c - a).z, 0.0f);
    EXPECT_LT(m->vertices[0].normal.z, 0.0f);
}

TEST(Gltf, RejectsBrokenFiles) {
    LoadError err;
    EXPECT_FALSE(parseGltf(bytesOf("not a model"), &err));
    EXPECT_FALSE(err.message.empty());
    EXPECT_FALSE(parseGltf({}, &err));
    EXPECT_FALSE(parseGltf(bytesOf(R"({"asset":{"version":"2.0"}})"), &err));
    EXPECT_NE(err.message.find("no triangles"), std::string::npos) << err.message;
    EXPECT_FALSE(loadGltf("does/not/exist.glb", &err));
}

TEST(Gltf, RejectsATruncatedGlb) {
    std::FILE* f = std::fopen(DC_AVATAR_GLB, "rb");
    ASSERT_NE(f, nullptr);
    std::vector<u8> bytes(4096);
    const usize n = std::fread(bytes.data(), 1, bytes.size(), f);
    std::fclose(f);
    ASSERT_EQ(n, bytes.size());
    LoadError err;
    EXPECT_FALSE(parseGltf(bytes, &err));
    EXPECT_FALSE(err.message.empty());
}
