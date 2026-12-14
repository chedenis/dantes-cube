#pragma once
// Audio output (miniaudio): the background music that a MusicDirector chooses
// and the sound effects that an SfxMixer starts (see sfx.hpp).
//
// create() never fails: with no sound device (CI, a server box, --mute) the
// engine is silent but still runs the director, so the game code is the same.

#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

#include "dc/audio/music.hpp"
#include "dc/audio/sfx.hpp"
#include "dc/core/types.hpp"

namespace dc::audio {

struct AudioDesc {
    std::filesystem::path musicDir;  // folder with music.cfg and the tracks
    std::filesystem::path soundDir;  // folder with sounds.cfg and the effects (empty: no effects)
    bool silent = false;             // do not open a sound device at all
    bool nullDevice = false;         // open miniaudio's null device (tests: decodes, plays nothing)
    f32 fadeSeconds = 3.0f;          // crossfade between tracks and fade-in at start
};

struct Volumes {
    f32 master = 0.8f;  // 0..1 each, multiplied together
    f32 music = 0.6f;
    f32 effects = 0.8f;
};

class AudioEngine {
public:
    static std::unique_ptr<AudioEngine> create(const AudioDesc& desc);
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool isSilent() const;             // no device: nothing is heard
    void setVolumes(const Volumes& v);
    const Volumes& volumes() const;

    void setMusicZone(std::string_view zone);  // see music.hpp; cheap every frame
    void update(f32 dt);                       // once per frame

    // Sound effects. Effects are decoded whole on first use and kept, so a
    // play never waits on disk after the first. Cheap; call from the frame.
    void setListeners(std::span<const Listener> listeners);
    u32 playSound(const SoundRequest& request);  // voice id, 0 if nothing plays
    const SfxMixer& effects() const;

    const MusicDirector& music() const;
    u32 playingSounds() const;                 // device sounds alive, music and effects (0 when silent)

    struct Impl;
private:
    explicit AudioEngine(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};

// Linear amplitude a voice plays at for these volumes.
f32 musicAmplitude(const MusicVoice& voice, const Volumes& v);
f32 effectAmplitude(const SfxVoice& voice, const Volumes& v);

} // namespace dc::audio
