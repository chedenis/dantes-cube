#pragma once
// Whole-file IO helpers. Region files, configs and shaders all go through here.

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::fs {

using Path = std::filesystem::path;

std::optional<std::vector<std::byte>> readBinary(const Path& path);
std::optional<std::string> readText(const Path& path);

// Writes to "<path>.tmp" then renames over the target, so a crash never leaves a half-written file.
bool writeBinaryAtomic(const Path& path, std::span<const std::byte> data);
bool writeTextAtomic(const Path& path, std::string_view text);

// Directory of the running executable; assets are found relative to it.
Path executableDir();

} // namespace dc::fs
