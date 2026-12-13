// PNG writing for screenshots and tests (stb_image_write).

#include <cstdio>

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "dc/core/file.hpp"
#include "render_internal.hpp"

namespace dc::render {
namespace {
void appendBytes(void* ctx, void* data, int size) {
    auto* out = static_cast<std::vector<std::byte>*>(ctx);
    const auto* p = static_cast<const std::byte*>(data);
    out->insert(out->end(), p, p + size);
}
} // namespace

bool writePng(const std::filesystem::path& path, u32 width, u32 height, std::span<const u8> rgba) {
    if (rgba.size() < static_cast<usize>(width) * height * 4)
        return false;
    std::vector<std::byte> png;
    const int w = static_cast<int>(width), h = static_cast<int>(height);
    if (!stbi_write_png_to_func(&appendBytes, &png, w, h, 4, rgba.data(), w * 4))
        return false;
    return fs::writeBinaryAtomic(path, png);
}

} // namespace dc::render
