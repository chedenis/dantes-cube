#pragma once
// Background music: which track plays where, and the crossfades between them.
// Pure logic with no audio device, so it is unit tested and runs the same in
// a silent build; dc::audio::AudioEngine turns its voices into sound.
//
// Music is chosen by *zone*, a dotted name the game sets every frame from
// where the player is: "menu" on the title screen, "overworld" in game today,
// and later "overworld.desert", "caves", "hell.fire", ... A MusicTable maps
// zones to tracks and is read from a text file (assets/music/music.cfg):
//
//   # zone = file [gain]
//   default   = quiet_afternoon.mp3 0.6
//   menu      = quiet_afternoon.mp3 0.6
//   overworld.desert = dunes.mp3         (a future biome track)
//
// A zone with no line of its own falls back to its parent ("overworld.desert"
// -> "overworld"), then to "default". Moving between zones that resolve to
// the same file keeps the track playing; a different file crossfades.

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::audio {

struct MusicCue {
    std::string zone;   // as written in the table
    std::string file;   // relative to the music folder
    f32 gain = 1.0f;    // per-track loudness, 0..1 (1 = as mastered)
};

class MusicTable {
public:
    // Text form above; '#' starts a comment. Bad lines are skipped and counted.
    static MusicTable parse(std::string_view text, u32* badLines = nullptr);

    void set(MusicCue cue);                         // adds or replaces cue.zone
    // The cue for `zone`, walking up its parents, then "default"; null if none.
    const MusicCue* resolve(std::string_view zone) const;
    std::span<const MusicCue> cues() const { return m_cues; }

private:
    const MusicCue* find(std::string_view zone) const;
    std::vector<MusicCue> m_cues;
};

// One track that is playing or fading. `level` runs 0..1 along the fade and
// `gain` is the loudness to play it at now (cue gain times an eased level).
struct MusicVoice {
    u32 id = 0;            // stable while the voice lives (the engine keys its sounds on it)
    std::string file;
    f32 cueGain = 1.0f;
    f32 level = 0.0f;
    bool fadingIn = true;
    f32 gain = 0.0f;
};

class MusicDirector {
public:
    static constexpr u32 kMaxVoices = 3; // the current track plus two fading out

    explicit MusicDirector(MusicTable table = {}, f32 fadeSeconds = 3.0f);

    // Cheap when the zone is unchanged, so call it every frame.
    void setZone(std::string_view zone);
    // Advances the fades and drops voices that have faded out.
    void update(f32 dt);

    const std::string& zone() const { return m_zone; }
    // The cue the current zone resolves to (null: silence there).
    const MusicCue* cue() const { return m_cue < 0 ? nullptr : &m_table.cues()[static_cast<size_t>(m_cue)]; }
    std::span<const MusicVoice> voices() const { return m_voices; }
    const MusicTable& table() const { return m_table; }
    f32 fadeSeconds() const { return m_fadeSeconds; }

private:
    MusicTable m_table;
    f32 m_fadeSeconds;
    std::string m_zone;
    bool m_hasZone = false;
    i32 m_cue = -1; // index into m_table (an index, so copies stay valid)
    std::vector<MusicVoice> m_voices;
    u32 m_nextId = 1;
};

} // namespace dc::audio
