#pragma once
// Which background-music zone the game is in this frame. music.cfg
// (game/assets/music) maps zones to tracks; dotted names fall back to their
// parent, so a finer zone can be added here before it has a track of its own.
//
// Today: "menu" (title screen, world list, loading) and "overworld" (in a
// world, including its pause and settings menus, so the track carries on).
// Later: pass the local player's biome or depth band in MusicZoneInput and
// return e.g. "overworld.desert", "caves" or "hell.fire".

#include <string_view>

namespace dc::game {

struct MusicZoneInput {
    bool inWorld = false; // a world is loaded and playing (not still loading)
};

inline std::string_view musicZone(const MusicZoneInput& in) {
    return in.inWorld ? "overworld" : "menu";
}

} // namespace dc::game
