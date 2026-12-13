#include "dc/render/view.hpp"

namespace dc::render {

std::vector<Viewport> splitScreenLayout(u32 n) {
    switch (n) {
    case 0: return {};
    case 1: return {{0.0f, 0.0f, 1.0f, 1.0f}};
    case 2: return {{0.0f, 0.0f, 1.0f, 0.5f}, {0.0f, 0.5f, 1.0f, 0.5f}};
    case 3: return {{0.0f, 0.0f, 1.0f, 0.5f}, {0.0f, 0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f, 0.5f}};
    default:
        return {{0.0f, 0.0f, 0.5f, 0.5f}, {0.5f, 0.0f, 0.5f, 0.5f}, {0.0f, 0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f, 0.5f}};
    }
}

} // namespace dc::render
