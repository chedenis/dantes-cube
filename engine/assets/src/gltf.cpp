// glTF 2.0 loading with cgltf: every triangle primitive of every mesh node is
// baked into one model-space mesh (node transforms applied, normals generated
// when missing), and the first base-colour texture is kept as encoded bytes.

#include "dc/assets/gltf.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "dc/core/file.hpp"
#include "dc/core/profile.hpp"

namespace dc::assets {
namespace {

void fail(LoadError* error, std::string message) {
    if (error)
        error->message = std::move(message);
}

const char* resultName(cgltf_result r) {
    switch (r) {
    case cgltf_result_data_too_short: return "data too short";
    case cgltf_result_unknown_format: return "not a glTF file";
    case cgltf_result_invalid_json: return "invalid JSON";
    case cgltf_result_invalid_gltf: return "invalid glTF";
    case cgltf_result_invalid_options: return "invalid options";
    case cgltf_result_file_not_found: return "external file not found";
    case cgltf_result_io_error: return "IO error";
    case cgltf_result_out_of_memory: return "out of memory";
    case cgltf_result_legacy_gltf: return "glTF 1.0 is not supported";
    default: return "error";
    }
}

struct Freer {
    cgltf_data* data;
    ~Freer() { cgltf_free(data); }
};

const cgltf_accessor* attribute(const cgltf_primitive& p, cgltf_attribute_type type, int index = 0) {
    for (cgltf_size i = 0; i < p.attributes_count; ++i)
        if (p.attributes[i].type == type && p.attributes[i].index == index)
            return p.attributes[i].data;
    return nullptr;
}

// Encoded bytes of an image: from a buffer view (GLB) or a data: URI.
bool imageBytes(const cgltf_image& img, const cgltf_options& options, std::vector<u8>& out, std::string& mime) {
    if (img.buffer_view && img.buffer_view->buffer && img.buffer_view->buffer->data) {
        const u8* base = static_cast<const u8*>(img.buffer_view->buffer->data) + img.buffer_view->offset;
        out.assign(base, base + img.buffer_view->size);
    } else if (img.uri && std::strncmp(img.uri, "data:", 5) == 0) {
        const char* comma = std::strchr(img.uri, ',');
        if (!comma || !std::strstr(img.uri, ";base64,"))
            return false;
        const std::string_view header(img.uri + 5, static_cast<usize>(comma - img.uri - 5));
        if (mime.empty())
            mime = std::string(header.substr(0, header.find(';')));
        const usize len = std::strlen(comma + 1);
        const usize size = len / 4 * 3 - (len >= 1 && comma[len] == '=' ? 1 : 0) - (len >= 2 && comma[len - 1] == '=' ? 1 : 0);
        void* decoded = nullptr;
        if (cgltf_load_buffer_base64(&options, size, comma + 1, &decoded) != cgltf_result_success)
            return false;
        out.assign(static_cast<u8*>(decoded), static_cast<u8*>(decoded) + size);
        std::free(decoded);
    } else {
        return false;
    }
    if (img.mime_type)
        mime = img.mime_type;
    if (mime.empty() && out.size() >= 4) {
        if (out[0] == 0x89 && out[1] == 'P')
            mime = "image/png";
        else if (out[0] == 0xFF && out[1] == 0xD8)
            mime = "image/jpeg";
    }
    return !out.empty();
}

void appendPrimitive(const cgltf_primitive& p, const mat4& world, LoadedModel& m) {
    const cgltf_accessor* pos = attribute(p, cgltf_attribute_type_position);
    if (!pos || pos->count == 0)
        return;
    const cgltf_accessor* nrm = attribute(p, cgltf_attribute_type_normal);
    const cgltf_accessor* uv = attribute(p, cgltf_attribute_type_texcoord);
    const mat3 normalMat = glm::transpose(glm::inverse(mat3(world)));
    const bool flip = glm::determinant(mat3(world)) < 0.0f; // mirrored nodes reverse the winding

    const usize base = m.vertices.size();
    m.vertices.resize(base + pos->count);
    for (cgltf_size i = 0; i < pos->count; ++i) {
        MeshVertex& v = m.vertices[base + i];
        vec3 p3{0.0f};
        cgltf_accessor_read_float(pos, i, glm::value_ptr(p3), 3);
        v.position = vec3(world * vec4(p3, 1.0f));
        if (nrm) {
            vec3 n{0.0f, 1.0f, 0.0f};
            cgltf_accessor_read_float(nrm, i, glm::value_ptr(n), 3);
            const vec3 wn = normalMat * n;
            const f32 len = glm::length(wn);
            v.normal = len > 1e-12f ? wn / len : vec3(0.0f, 1.0f, 0.0f);
        }
        if (uv) {
            f32 t[2] = {0.0f, 0.0f};
            cgltf_accessor_read_float(uv, i, t, 2);
            v.u = t[0];
            v.v = t[1];
        }
    }

    const usize firstIndex = m.indices.size();
    if (p.indices) {
        m.indices.reserve(firstIndex + p.indices->count);
        for (cgltf_size i = 0; i + 2 < p.indices->count; i += 3) {
            u32 t[3];
            bool ok = true;
            for (u32 k = 0; k < 3; ++k) {
                const cgltf_size idx = cgltf_accessor_read_index(p.indices, i + k);
                ok &= idx < pos->count;
                t[k] = static_cast<u32>(base + idx);
            }
            if (!ok)
                continue;
            if (flip)
                std::swap(t[1], t[2]);
            m.indices.insert(m.indices.end(), t, t + 3);
        }
    } else {
        for (cgltf_size i = 0; i + 2 < pos->count; i += 3) {
            u32 t[3] = {static_cast<u32>(base + i), static_cast<u32>(base + i + 1), static_cast<u32>(base + i + 2)};
            if (flip)
                std::swap(t[1], t[2]);
            m.indices.insert(m.indices.end(), t, t + 3);
        }
    }

    if (!nrm) {
        // Flat-ish normals: accumulate face normals per vertex.
        for (usize i = base; i < m.vertices.size(); ++i)
            m.vertices[i].normal = vec3(0.0f);
        for (usize i = firstIndex; i + 2 < m.indices.size(); i += 3) {
            MeshVertex& a = m.vertices[m.indices[i]];
            MeshVertex& b = m.vertices[m.indices[i + 1]];
            MeshVertex& c = m.vertices[m.indices[i + 2]];
            const vec3 n = glm::cross(b.position - a.position, c.position - a.position);
            a.normal += n;
            b.normal += n;
            c.normal += n;
        }
        for (usize i = base; i < m.vertices.size(); ++i) {
            const f32 len = glm::length(m.vertices[i].normal);
            m.vertices[i].normal = len > 1e-12f ? m.vertices[i].normal / len : vec3(0.0f, 1.0f, 0.0f);
        }
    }
}

void computeBounds(LoadedModel& m) {
    m.boundsMin = vec3(std::numeric_limits<f32>::max());
    m.boundsMax = vec3(std::numeric_limits<f32>::lowest());
    for (const MeshVertex& v : m.vertices) {
        m.boundsMin = glm::min(m.boundsMin, v.position);
        m.boundsMax = glm::max(m.boundsMax, v.position);
    }
    if (m.vertices.empty())
        m.boundsMin = m.boundsMax = vec3(0.0f);
}

} // namespace

std::optional<LoadedModel> parseGltf(std::span<const u8> bytes, LoadError* error) {
    DC_PROFILE_ZONE();
    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result r = cgltf_parse(&options, bytes.data(), bytes.size(), &data);
    if (r != cgltf_result_success) {
        fail(error, std::format("glTF parse failed: {}", resultName(r)));
        return std::nullopt;
    }
    Freer freer{data};
    // GLB keeps its binary chunk in memory; .gltf from memory can only use data: URIs.
    r = cgltf_load_buffers(&options, data, nullptr);
    if (r != cgltf_result_success) {
        fail(error, std::format("glTF buffers: {}", resultName(r)));
        return std::nullopt;
    }
    r = cgltf_validate(data);
    if (r != cgltf_result_success) {
        fail(error, std::format("glTF validation failed: {}", resultName(r)));
        return std::nullopt;
    }

    LoadedModel m;
    if (data->asset.generator)
        m.generator = data->asset.generator;
    const cgltf_material* material = nullptr;
    auto visit = [&](const cgltf_node& node) {
        if (!node.mesh)
            return;
        mat4 world{1.0f};
        cgltf_node_transform_world(&node, glm::value_ptr(world));
        for (cgltf_size i = 0; i < node.mesh->primitives_count; ++i) {
            const cgltf_primitive& p = node.mesh->primitives[i];
            if (p.type != cgltf_primitive_type_triangles)
                continue;
            appendPrimitive(p, world, m);
            if (!material && p.material && p.material->has_pbr_metallic_roughness &&
                p.material->pbr_metallic_roughness.base_color_texture.texture)
                material = p.material;
            if (!material && p.material && !m.doubleSided)
                m.doubleSided = p.material->double_sided;
        }
    };
    for (cgltf_size i = 0; i < data->nodes_count; ++i)
        visit(data->nodes[i]);
    if (m.indices.empty()) {
        fail(error, "glTF has no triangles");
        return std::nullopt;
    }
    if (material) {
        const cgltf_pbr_metallic_roughness& pbr = material->pbr_metallic_roughness;
        m.baseColorFactor = vec4(pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2],
                                 pbr.base_color_factor[3]);
        m.doubleSided = material->double_sided;
        const cgltf_texture* tex = pbr.base_color_texture.texture;
        if (tex->image && !imageBytes(*tex->image, options, m.baseColorImage, m.baseColorMime)) {
            m.baseColorImage.clear();
            m.baseColorMime.clear();
        }
    }
    computeBounds(m);
    return m;
}

std::optional<LoadedModel> loadGltf(const std::filesystem::path& path, LoadError* error) {
    const auto bytes = fs::readBinary(path);
    if (!bytes) {
        fail(error, std::format("cannot read {}", path.string()));
        return std::nullopt;
    }
    return parseGltf(std::span(reinterpret_cast<const u8*>(bytes->data()), bytes->size()), error);
}

f32 fitToHeight(LoadedModel& model, const FitOptions& options) {
    const mat3 rot = mat3(glm::rotate(mat4(1.0f), glm::radians(options.yawDegrees), vec3(0.0f, 1.0f, 0.0f)));
    for (MeshVertex& v : model.vertices) {
        v.position = rot * v.position;
        v.normal = rot * v.normal;
    }
    computeBounds(model);
    const f32 h = model.boundsMax.y - model.boundsMin.y;
    const f32 scale = h > 1e-6f ? options.height / h : 1.0f;
    const vec3 centre{(model.boundsMin.x + model.boundsMax.x) * 0.5f, model.boundsMin.y,
                      (model.boundsMin.z + model.boundsMax.z) * 0.5f};
    for (MeshVertex& v : model.vertices)
        v.position = (v.position - centre) * scale;
    computeBounds(model);
    return scale;
}

} // namespace dc::assets
