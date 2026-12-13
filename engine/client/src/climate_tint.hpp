#pragma once
// Biome colours for the renderer: turns worldgen's climate field and biome
// colours into a render::ClimateTint (5x5 colour multipliers over
// temperature and humidity, relative to the meadow, which is the texture
// pack's default look).

#include "dc/render/renderer.hpp"
#include "dc/worldgen/biome.hpp"

namespace dc::client {

render::ClimateTint makeClimateTint(const worldgen::ClimateField& field);

} // namespace dc::client
