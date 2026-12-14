#include "dc/audio/audio.hpp"

#include <algorithm>
#include <system_error>
#include <vector>

#include "dc/core/file.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"

#include <miniaudio.h>

namespace dc::audio {

f32 musicAmplitude(const MusicVoice& voice, const Volumes& v) {
    return voice.gain * std::clamp(v.music, 0.0f, 1.0f) * std::clamp(v.master, 0.0f, 1.0f);
}

f32 effectAmplitude(const SfxVoice& voice, const Volumes& v) {
    return voice.gain * std::clamp(v.effects, 0.0f, 1.0f) * std::clamp(v.master, 0.0f, 1.0f);
}

struct AudioEngine::Impl {
    struct Sound {
        u32 voiceId = 0;
        std::unique_ptr<ma_sound> sound; // miniaudio keeps pointers to it: fixed address
    };

    std::filesystem::path musicDir;
    std::filesystem::path soundDir;
    MusicDirector director;
    SfxMixer effects;
    Volumes volumes;
    bool haveEngine = false;
    ma_engine engine{};
    std::vector<Sound> sounds;        // music
    std::vector<Sound> effectSounds;  // one per playing effect voice
    std::vector<std::string> registered;  // effect files held decoded by the resource manager
    std::vector<std::string> missing; // files already reported, so the warning is once

    Impl(std::filesystem::path dir, MusicTable table, f32 fade, std::filesystem::path sfxDir, SoundBank bank)
        : musicDir(std::move(dir)), soundDir(std::move(sfxDir)), director(std::move(table), fade),
          effects(std::move(bank)) {}

    ~Impl() {
        for (Sound& s : sounds)
            ma_sound_uninit(s.sound.get());
        sounds.clear();
        for (Sound& s : effectSounds)
            ma_sound_uninit(s.sound.get());
        effectSounds.clear();
        if (haveEngine) {
            ma_resource_manager* rm = ma_engine_get_resource_manager(&engine);
            for (const std::string& file : registered) {
#ifdef _WIN32
                ma_resource_manager_unregister_file_w(rm, (soundDir / file).c_str());
#else
                ma_resource_manager_unregister_file(rm, (soundDir / file).c_str());
#endif
            }
            ma_engine_uninit(&engine);
        }
    }

    bool open(bool nullDevice) {
        ma_engine_config cfg = ma_engine_config_init();
        if (nullDevice) { // mixes on demand, never touches a sound card
            cfg.noDevice = MA_TRUE;
            cfg.channels = 2;
            cfg.sampleRate = 48000;
        }
        haveEngine = ma_engine_init(&cfg, &engine) == MA_SUCCESS;
        return haveEngine;
    }

    Sound* soundFor(u32 id) {
        for (Sound& s : sounds)
            if (s.voiceId == id)
                return &s;
        return nullptr;
    }

    bool reported(const std::string& file) const {
        return std::find(missing.begin(), missing.end(), file) != missing.end();
    }

    void start(const MusicVoice& v) {
        if (reported(v.file))
            return;
        const std::filesystem::path path = musicDir / v.file;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) {
            DC_LOG_WARN("music: {} not found", path.string());
            missing.push_back(v.file);
            return;
        }
        Sound s;
        s.voiceId = v.id;
        s.sound = std::make_unique<ma_sound>();
        // Streamed (a few seconds decoded ahead, not the whole track in memory)
        // and opened on miniaudio's job thread so the frame never waits on disk.
        const ma_uint32 flags = MA_SOUND_FLAG_STREAM | MA_SOUND_FLAG_ASYNC | MA_SOUND_FLAG_NO_SPATIALIZATION;
#ifdef _WIN32
        const ma_result r = ma_sound_init_from_file_w(&engine, path.c_str(), flags, nullptr, nullptr, s.sound.get());
#else
        const ma_result r = ma_sound_init_from_file(&engine, path.c_str(), flags, nullptr, nullptr, s.sound.get());
#endif
        if (r != MA_SUCCESS) {
            DC_LOG_WARN("music: could not open {} ({})", path.string(), ma_result_description(r));
            missing.push_back(v.file);
            return;
        }
        ma_sound_set_looping(s.sound.get(), MA_TRUE);
        ma_sound_set_volume(s.sound.get(), 0.0f);
        ma_sound_start(s.sound.get());
        sounds.push_back(std::move(s));
    }

    // Effects: every file of the bank is registered once at start, decoded
    // whole on miniaudio's job thread and kept until shutdown, so a play only
    // points a new ma_sound at data already in memory.
    void preloadEffects() {
        ma_resource_manager* rm = ma_engine_get_resource_manager(&engine);
        const ma_uint32 flags = MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_DECODE | MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC;
        for (const SoundCue& cue : effects.bank().cues())
            for (const std::string& file : cue.files) {
                if (reported(file) || std::find(registered.begin(), registered.end(), file) != registered.end())
                    continue;
                const std::filesystem::path path = soundDir / file;
                std::error_code ec;
                if (!std::filesystem::is_regular_file(path, ec)) {
                    DC_LOG_WARN("sound: {} not found", path.string());
                    missing.push_back(file);
                    continue;
                }
#ifdef _WIN32
                const ma_result r = ma_resource_manager_register_file_w(rm, path.c_str(), flags);
#else
                const ma_result r = ma_resource_manager_register_file(rm, path.c_str(), flags);
#endif
                if (r != MA_SUCCESS) {
                    DC_LOG_WARN("sound: could not open {} ({})", path.string(), ma_result_description(r));
                    missing.push_back(file);
                    continue;
                }
                registered.push_back(file);
            }
    }

    const SfxVoice* voiceFor(u32 id) const {
        for (const SfxVoice& v : effects.voices())
            if (v.id == id)
                return &v;
        return nullptr;
    }

    // Starts the device sound for a voice the mixer just made. False when it
    // cannot play (missing file); the voice is then finished at once.
    bool startEffect(const SfxVoice& v) {
        if (reported(v.file))
            return false;
        const std::filesystem::path path = soundDir / v.file;
        Sound s;
        s.voiceId = v.id;
        s.sound = std::make_unique<ma_sound>();
        const ma_uint32 flags = MA_SOUND_FLAG_DECODE | MA_SOUND_FLAG_ASYNC | MA_SOUND_FLAG_NO_SPATIALIZATION;
#ifdef _WIN32
        const ma_result r = ma_sound_init_from_file_w(&engine, path.c_str(), flags, nullptr, nullptr, s.sound.get());
#else
        const ma_result r = ma_sound_init_from_file(&engine, path.c_str(), flags, nullptr, nullptr, s.sound.get());
#endif
        if (r != MA_SUCCESS) {
            DC_LOG_WARN("sound: could not open {} ({})", path.string(), ma_result_description(r));
            missing.push_back(v.file);
            return false;
        }
        ma_sound_set_volume(s.sound.get(), effectAmplitude(v, volumes));
        ma_sound_set_pan(s.sound.get(), v.pan);
        ma_sound_set_pitch(s.sound.get(), v.pitch);
        ma_sound_start(s.sound.get());
        effectSounds.push_back(std::move(s));
        return true;
    }

    // Makes the effect sounds match the mixer's voices: finished sounds tell
    // the mixer, voices the mixer dropped (caps, kMaxAge) stop.
    void syncEffects() {
        std::vector<u32> done;
        std::erase_if(effectSounds, [&](Sound& s) {
            const bool alive = voiceFor(s.voiceId) != nullptr;
            const bool atEnd = alive && ma_sound_at_end(s.sound.get());
            if (alive && !atEnd)
                return false;
            if (!atEnd)
                ma_sound_stop(s.sound.get());
            ma_sound_uninit(s.sound.get());
            if (atEnd)
                done.push_back(s.voiceId);
            return true;
        });
        // Voices with no device sound (missing file) are finished too.
        for (const SfxVoice& v : effects.voices())
            if (!std::any_of(effectSounds.begin(), effectSounds.end(),
                             [&](const Sound& s) { return s.voiceId == v.id; }))
                done.push_back(v.id);
        for (u32 id : done)
            effects.finished(id);
        for (Sound& s : effectSounds)
            if (const SfxVoice* v = voiceFor(s.voiceId))
                ma_sound_set_volume(s.sound.get(), effectAmplitude(*v, volumes));
    }

    // Makes the device sounds match the director's voices.
    void sync() {
        const std::span<const MusicVoice> voices = director.voices();
        std::erase_if(sounds, [&](Sound& s) {
            const bool alive = std::any_of(voices.begin(), voices.end(),
                                           [&](const MusicVoice& v) { return v.id == s.voiceId; });
            if (!alive)
                ma_sound_uninit(s.sound.get());
            return !alive;
        });
        for (const MusicVoice& v : voices) {
            Sound* s = soundFor(v.id);
            if (!s && v.fadingIn) {
                start(v);
                s = soundFor(v.id);
            }
            if (s)
                ma_sound_set_volume(s->sound.get(), musicAmplitude(v, volumes));
        }
    }
};

AudioEngine::AudioEngine(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}
AudioEngine::~AudioEngine() = default;

std::unique_ptr<AudioEngine> AudioEngine::create(const AudioDesc& desc) {
    MusicTable table;
    if (const auto text = fs::readText(desc.musicDir / "music.cfg")) {
        u32 bad = 0;
        table = MusicTable::parse(*text, &bad);
        if (bad)
            DC_LOG_WARN("music.cfg: skipped {} bad line(s)", bad);
    } else if (!desc.silent) {
        DC_LOG_WARN("music: no {} (no music)", (desc.musicDir / "music.cfg").string());
    }
    SoundBank bank;
    if (!desc.soundDir.empty()) {
        if (const auto text = fs::readText(desc.soundDir / "sounds.cfg")) {
            u32 bad = 0;
            bank = SoundBank::parse(*text, &bad);
            if (bad)
                DC_LOG_WARN("sounds.cfg: skipped {} bad line(s)", bad);
        } else {
            DC_LOG_WARN("sound: no {} (no effects)", (desc.soundDir / "sounds.cfg").string());
        }
    }
    auto impl = std::make_unique<Impl>(desc.musicDir, std::move(table), desc.fadeSeconds, desc.soundDir,
                                       std::move(bank));
    if (!desc.silent) {
        if (impl->open(desc.nullDevice)) {
            DC_LOG_INFO("audio: {} Hz, {} music zone(s), {} sound(s)", ma_engine_get_sample_rate(&impl->engine),
                        impl->director.table().cues().size(), impl->effects.bank().cues().size());
            impl->preloadEffects();
        } else {
            DC_LOG_WARN("audio: no sound device; playing silently");
        }
    }
    return std::unique_ptr<AudioEngine>(new AudioEngine(std::move(impl)));
}

bool AudioEngine::isSilent() const { return !m_impl->haveEngine; }

void AudioEngine::setVolumes(const Volumes& v) { m_impl->volumes = v; }
const Volumes& AudioEngine::volumes() const { return m_impl->volumes; }

void AudioEngine::setMusicZone(std::string_view zone) { m_impl->director.setZone(zone); }

void AudioEngine::update(f32 dt) {
    DC_PROFILE_ZONE();
    m_impl->director.update(dt);
    m_impl->effects.update(dt);
    if (m_impl->haveEngine) {
        m_impl->sync();
        m_impl->syncEffects();
    } else {
        // Silent: nothing will ever report an end, so voices finish at the
        // next frame instead of piling up to the caps.
        std::vector<u32> ids;
        for (const SfxVoice& v : m_impl->effects.voices())
            ids.push_back(v.id);
        for (u32 id : ids)
            m_impl->effects.finished(id);
    }
}

void AudioEngine::setListeners(std::span<const Listener> listeners) { m_impl->effects.setListeners(listeners); }
u32 AudioEngine::playSound(const SoundRequest& request) {
    const u32 id = m_impl->effects.play(request);
    if (id && m_impl->haveEngine) {
        // Caps may have dropped other voices; their sounds stop in update().
        if (const SfxVoice* v = m_impl->voiceFor(id); v && !m_impl->startEffect(*v)) {
            m_impl->effects.finished(id); // missing file: nothing plays
            return 0;
        }
    }
    return id;
}
const SfxMixer& AudioEngine::effects() const { return m_impl->effects; }

const MusicDirector& AudioEngine::music() const { return m_impl->director; }
u32 AudioEngine::playingSounds() const { return static_cast<u32>(m_impl->sounds.size() + m_impl->effectSounds.size()); }

} // namespace dc::audio
