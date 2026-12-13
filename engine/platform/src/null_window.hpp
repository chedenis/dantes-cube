#pragma once
// Private to dc::platform: the headless window (no display, no input).

#include "dc/platform/window.hpp"

#include <memory>

namespace dc::platform::detail {

std::unique_ptr<Window> createNullWindow(const WindowDesc& desc);

} // namespace dc::platform::detail
