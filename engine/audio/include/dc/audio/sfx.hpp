#pragma once
// Sound effects: which files a named sound plays and how loud it is where the
// listeners stand. Pure logic with no audio device, so it is unit tested and
// runs the same in a silent build; dc::audio::AudioEngine turns its voices
// into sound.
//
// Sounds are named with dotted names, like music zones: "block.break.stone",
// "step.grass", "creature.hurt.chicken", "ui.click". A SoundBank maps names to
// cues and is read from a text file (assets/sounds/sounds.cfg):
//
//   # name = file [file ...] [gain=0.8] [pitch=0.1] [range=24] [voices=4] [gap=0.05]
//   block.break       = break_dirt_1.wav break_dirt_2.wav
//   block.break.stone = break_stone_1.wav break_stone_2.wav break_stone_3.wav gain=0.7
//   ui.click          = click.wav gain=0.5
//
// A name with no line of its own falls back to its parent ("block.break.stone"
// -> "block.break"); there is no "default", so an unknown family stays silent.
// Each play picks one of the cue's files at random (never the same one twice
// in a row when it has more than one) and varies its pitch by up to +-pitch.

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::audio {

struct SoundCue {
    std::string name;                // as written in the bank
    std::vector<std::string> files;  // relative to the sounds folder; one is picked per play
    f32 gain = 1.0f;                 // loudness 0..1
    f32 pitchVariation = 0.08f;      // random pitch change, +- this fraction
    f32 range = 24.0f;               // metres; silent beyond, full volume within 1/8 of it
    u32 maxVoices = 4;               // at most this many of this cue at once (oldest stops)
    f32 minGap = 0.04f;              // seconds; a repeat sooner than this is dropped
};

class SoundBank {
public:
    // Text form above; '#' starts a comment. Bad lines are skipped and counted.
    static SoundBank parse(std::string_view text, u32* badLines = nullptr);

    void set(SoundCue cue);                          // adds or replaces cue.name
    // The cue for `name`, walking up its parents; null if none.
    const SoundCue* resolve(std::string_view name) const;
    std::span<const SoundCue> cues() const { return m_cues; }

private:
    const SoundCue* find(std::string_view name) const;
    std::vector<SoundCue> m_cues;
};

// A sound the game wants to hear. `position` empty: not in the world (UI,
// the local player's own hurt grunt), played at full volume, centred.
struct SoundRequest {
    std::string_view name;
    std::optional<vec3> position;
    f32 volume = 1.0f;  // extra scale, 0..1 (quieter crouched steps, ...)
    f32 pitch = 1.0f;   // extra pitch factor (small creatures squeak higher)
};

// Where a local player hears from. Split screen has up to four; a sound is as
// loud as it is at the nearest one and panned only when there is just one.
struct Listener {
    vec3 position{0.0f};
    vec3 forward{0.0f, 0.0f, -1.0f};
};

// One effect that is playing.
struct SfxVoice {
    u32 id = 0;          // stable while the voice lives (the engine keys its sounds on it)
    std::string file;
    f32 gain = 0.0f;     // cue gain x request volume x distance falloff (volumes not applied)
    f32 pan = 0.0f;      // -1 left .. 1 right
    f32 pitch = 1.0f;
    f32 age = 0.0f;      // seconds since it started
    u32 cue = 0;         // index into the bank, for the per-cue voice cap
};

// Distance falloff for a cue: 1 within range/8, then smoothly to 0 at range.
f32 sfxFalloff(f32 distance, f32 range);

class SfxMixer {
public:
    static constexpr u32 kMaxVoices = 32; // quietest/oldest are dropped past this

    explicit SfxMixer(SoundBank bank = {}, u64 seed = 0x5eed);

    void setListeners(std::span<const Listener> listeners);
    // Starts a voice; returns its id, or 0 when nothing plays (unknown name, out
    // of range of every listener, inside the cue's minimum gap).
    u32 play(const SoundRequest& request);
    // Ages the voices and drops those older than their file's length. The
    // mixer does not know lengths, so the engine reports finished voices with
    // finished(); voices still alive after kMaxAge seconds are dropped anyway.
    void update(f32 dt);
    void finished(u32 voiceId);

    static constexpr f32 kMaxAge = 10.0f;

    std::span<const SfxVoice> voices() const { return m_voices; }
    const SoundBank& bank() const { return m_bank; }

private:
    struct CueState {
        f32 sinceLast = 1e9f;
        i32 lastFile = -1;
    };
    SoundBank m_bank;
    std::vector<CueState> m_cueStates; // parallel to m_bank.cues()
    std::vector<Listener> m_listeners;
    std::vector<SfxVoice> m_voices;
    u64 m_rng;
    u32 m_nextId = 1;
};

} // namespace dc::audio
