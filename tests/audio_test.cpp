// Background music: the zone table, the crossfading director, the engine on
// miniaudio's null device, and the zone the game picks.

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "dc/audio/audio.hpp"
#include "dc/audio/music.hpp"
#include "dc/core/file.hpp"
#include "music_zone.hpp"

using namespace dc;
using namespace dc::audio;

namespace {

MusicTable twoTracks() {
    return MusicTable::parse("default = calm.mp3 0.5\n"
                             "menu = calm.mp3 0.5\n"
                             "caves = drip.mp3\n");
}

// A short 16-bit mono WAV (a 440 Hz beep) for the effect tests.
void writeBeep(const std::filesystem::path& path, u32 frames) {
    const u32 rate = 48000;
    std::vector<char> bytes(44 + frames * 2);
    auto put32 = [&](size_t at, u32 v) { std::memcpy(&bytes[at], &v, 4); };
    auto put16 = [&](size_t at, u16 v) { std::memcpy(&bytes[at], &v, 2); };
    std::memcpy(&bytes[0], "RIFF", 4);
    put32(4, 36 + frames * 2);
    std::memcpy(&bytes[8], "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1); // PCM
    put16(22, 1); // mono
    put32(24, rate);
    put32(28, rate * 2);
    put16(32, 2);
    put16(34, 16);
    std::memcpy(&bytes[36], "data", 4);
    put32(40, frames * 2);
    for (u32 i = 0; i < frames; ++i) {
        const f32 t = static_cast<f32>(i) / static_cast<f32>(rate);
        put16(44 + i * 2, static_cast<u16>(static_cast<i16>(8000.0f * std::sin(t * 440.0f * 6.2831853f))));
    }
    std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// A temp sounds folder with sounds.cfg and one short beep.
std::filesystem::path makeSoundDir(const char* name) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    writeBeep(dir / "beep.wav", 2400); // 50 ms
    EXPECT_TRUE(fs::writeTextAtomic(dir / "sounds.cfg", "ui.click = beep.wav gain=0.5\n"
                                                        "step = beep.wav range=16\n"
                                                        "gone = not_here.wav\n"
                                                        "this line is bad\n"));
    return dir;
}

const MusicVoice* voiceFor(const MusicDirector& d, std::string_view file) {
    for (const MusicVoice& v : d.voices())
        if (v.file == file)
            return &v;
    return nullptr;
}

} // namespace

TEST(MusicTable, ParsesZonesFilesAndGains) {
    u32 bad = 0;
    const MusicTable t = MusicTable::parse("# comment\n"
                                           "  default = quiet afternoon.mp3   # trailing comment\n"
                                           "menu=menu.mp3 0.25\r\n"
                                           "loud = loud.mp3 7\n"
                                           "no equals sign\n"
                                           " = nofile.mp3\n",
                                           &bad);
    EXPECT_EQ(bad, 2u);
    ASSERT_EQ(t.cues().size(), 3u);
    EXPECT_EQ(t.cues()[0].file, "quiet afternoon.mp3"); // spaces inside a name are kept
    EXPECT_FLOAT_EQ(t.cues()[0].gain, 1.0f);
    EXPECT_EQ(t.cues()[1].file, "menu.mp3");
    EXPECT_FLOAT_EQ(t.cues()[1].gain, 0.25f);
    EXPECT_FLOAT_EQ(t.cues()[2].gain, 1.0f); // clamped
}

TEST(MusicTable, ResolvesParentsThenDefault) {
    MusicTable t = MusicTable::parse("default = d.mp3\noverworld = o.mp3\noverworld.desert = s.mp3\n");
    EXPECT_EQ(t.resolve("overworld.desert.oasis")->file, "s.mp3");
    EXPECT_EQ(t.resolve("overworld.forest")->file, "o.mp3");
    EXPECT_EQ(t.resolve("hell")->file, "d.mp3");
    EXPECT_EQ(t.resolve("")->file, "d.mp3");
    t.set({"overworld", "o2.mp3", 1.0f});
    EXPECT_EQ(t.resolve("overworld")->file, "o2.mp3");
    EXPECT_EQ(MusicTable{}.resolve("menu"), nullptr);
}

TEST(MusicDirector, FadesInSoftly) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    ASSERT_EQ(d.voices().size(), 1u);
    EXPECT_FLOAT_EQ(d.voices()[0].gain, 0.0f);
    d.update(1.0f);
    EXPECT_NEAR(d.voices()[0].gain, 0.25f, 1e-5f); // half way, eased: 0.5 * smoothstep(0.5)
    d.update(5.0f);
    EXPECT_FLOAT_EQ(d.voices()[0].gain, 0.5f);      // the cue's gain, never louder
}

TEST(MusicDirector, SameTrackAcrossZonesKeepsPlaying) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    d.update(3.0f);
    const u32 id = d.voices()[0].id;
    d.setZone("overworld"); // no line of its own: default, the same file
    d.update(0.1f);
    ASSERT_EQ(d.voices().size(), 1u);
    EXPECT_EQ(d.voices()[0].id, id);
    EXPECT_FLOAT_EQ(d.voices()[0].gain, 0.5f);
}

TEST(MusicDirector, CrossfadesToANewTrack) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    d.update(3.0f);
    d.setZone("caves");
    ASSERT_EQ(d.voices().size(), 2u);
    d.update(1.0f);
    const MusicVoice* calm = voiceFor(d, "calm.mp3");
    const MusicVoice* drip = voiceFor(d, "drip.mp3");
    ASSERT_TRUE(calm && drip);
    EXPECT_FALSE(calm->fadingIn);
    EXPECT_TRUE(drip->fadingIn);
    EXPECT_NEAR(calm->gain, 0.25f, 1e-5f);
    EXPECT_NEAR(drip->gain, 0.5f, 1e-5f);
    d.update(1.5f);
    ASSERT_EQ(d.voices().size(), 1u); // the old track is gone once silent
    EXPECT_EQ(d.voices()[0].file, "drip.mp3");
    EXPECT_EQ(d.cue()->zone, "caves");
}

TEST(MusicDirector, ComingBackTurnsTheFadeAround) {
    MusicDirector d(twoTracks(), 2.0f);
    d.setZone("menu");
    d.update(3.0f);
    const u32 id = d.voices()[0].id;
    d.setZone("caves");
    d.update(0.5f);
    d.setZone("menu");
    const MusicVoice* calm = voiceFor(d, "calm.mp3");
    ASSERT_TRUE(calm);
    EXPECT_EQ(calm->id, id); // not restarted from the top
    EXPECT_TRUE(calm->fadingIn);
    d.update(3.0f);
    ASSERT_EQ(d.voices().size(), 1u);
    EXPECT_EQ(d.voices()[0].id, id);
}

TEST(MusicDirector, ZoneWithoutMusicFadesToSilenceAndVoicesStayBounded) {
    MusicDirector d(MusicTable::parse("a = a.mp3\nb = b.mp3\nc = c.mp3\nd = d.mp3\n"), 1.0f);
    for (const char* z : {"a", "b", "c", "d", "a", "b"}) {
        d.setZone(z);
        d.update(0.1f);
        EXPECT_LE(d.voices().size(), MusicDirector::kMaxVoices);
    }
    d.setZone("nowhere"); // no default line either
    EXPECT_EQ(d.cue(), nullptr);
    d.update(2.0f);
    EXPECT_TRUE(d.voices().empty());
}

TEST(MusicDirector, CopiesStayValid) {
    MusicDirector a(twoTracks(), 1.0f);
    a.setZone("caves");
    const MusicDirector b = a;
    ASSERT_NE(b.cue(), nullptr);
    EXPECT_EQ(b.cue(), &b.table().cues()[2]);
}

TEST(AudioEngine, VolumesMultiply) {
    MusicVoice v;
    v.gain = 0.5f;
    EXPECT_FLOAT_EQ(musicAmplitude(v, {0.8f, 0.5f, 1.0f}), 0.2f);
    EXPECT_FLOAT_EQ(musicAmplitude(v, {0.0f, 1.0f, 1.0f}), 0.0f);
    EXPECT_FLOAT_EQ(musicAmplitude(v, {2.0f, 2.0f, 1.0f}), 0.5f); // clamped to 1
}

TEST(AudioEngine, SilentEngineStillDirectsMusic) {
    AudioDesc desc;
    desc.musicDir = DC_MUSIC_DIR;
    desc.silent = true;
    auto e = AudioEngine::create(desc);
    EXPECT_TRUE(e->isSilent());
    e->setMusicZone("menu");
    e->update(0.5f);
    ASSERT_NE(e->music().cue(), nullptr);
    EXPECT_EQ(e->music().cue()->file, "quiet_afternoon.mp3");
    EXPECT_EQ(e->music().voices().size(), 1u);
    EXPECT_EQ(e->playingSounds(), 0u);
}

TEST(AudioEngine, ShippedTableCoversTheGameZones) {
    const auto text = fs::readText(std::filesystem::path(DC_MUSIC_DIR) / "music.cfg");
    ASSERT_TRUE(text);
    u32 bad = 0;
    const MusicTable t = MusicTable::parse(*text, &bad);
    EXPECT_EQ(bad, 0u);
    for (bool inWorld : {false, true}) {
        const MusicCue* cue = t.resolve(game::musicZone({inWorld}));
        ASSERT_NE(cue, nullptr);
        EXPECT_TRUE(std::filesystem::is_regular_file(std::filesystem::path(DC_MUSIC_DIR) / cue->file)) << cue->file;
        EXPECT_GT(cue->gain, 0.0f);
        EXPECT_LE(cue->gain, 0.7f) << "music plays softly";
    }
}

TEST(AudioEngine, NullDeviceStreamsTheTrack) {
    AudioDesc desc;
    desc.musicDir = DC_MUSIC_DIR;
    desc.nullDevice = true;
    desc.fadeSeconds = 0.5f;
    auto e = AudioEngine::create(desc);
    if (e->isSilent())
        GTEST_SKIP() << "miniaudio could not start even without a device";
    e->setVolumes({1.0f, 1.0f, 1.0f});
    e->setMusicZone("menu");
    e->update(0.1f);
    EXPECT_EQ(e->playingSounds(), 1u);
    e->setMusicZone("overworld"); // same file: still one sound
    e->update(0.1f);
    EXPECT_EQ(e->playingSounds(), 1u);
}

TEST(AudioEngine, MissingFileIsReportedNotFatal) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_audio_test_missing";
    std::filesystem::create_directories(dir);
    ASSERT_TRUE(fs::writeTextAtomic(dir / "music.cfg", "default = not_here.mp3\n"));
    AudioDesc desc;
    desc.musicDir = dir;
    desc.nullDevice = true;
    auto e = AudioEngine::create(desc);
    e->setMusicZone("menu");
    for (int i = 0; i < 3; ++i)
        e->update(0.1f);
    EXPECT_EQ(e->playingSounds(), 0u);
    EXPECT_EQ(e->music().voices().size(), 1u); // the director carries on regardless
    std::filesystem::remove_all(dir);
}

TEST(AudioEngine, EffectVolumesMultiply) {
    SfxVoice v;
    v.gain = 0.5f;
    EXPECT_FLOAT_EQ(effectAmplitude(v, {0.8f, 1.0f, 0.5f}), 0.2f);
    EXPECT_FLOAT_EQ(effectAmplitude(v, {1.0f, 1.0f, 0.0f}), 0.0f);
    EXPECT_FLOAT_EQ(effectAmplitude(v, {2.0f, 0.0f, 2.0f}), 0.5f); // music volume does not matter
}

TEST(AudioEngine, NullDevicePlaysEffects) {
    const std::filesystem::path dir = makeSoundDir("dc_audio_test_sfx");
    AudioDesc desc;
    desc.musicDir = dir; // no music.cfg: no music
    desc.soundDir = dir;
    desc.nullDevice = true;
    auto e = AudioEngine::create(desc);
    ASSERT_EQ(e->effects().bank().cues().size(), 3u); // the bad line is skipped
    if (e->isSilent())
        GTEST_SKIP() << "miniaudio could not start even without a device";
    const Listener l;
    e->setListeners({&l, 1});
    const u32 id = e->playSound({"ui.click", std::nullopt, 1.0f, 1.0f});
    EXPECT_NE(id, 0u);
    EXPECT_EQ(e->playingSounds(), 1u);
    EXPECT_EQ(e->playSound({"step.grass", vec3{0.0f, 0.0f, -40.0f}, 1.0f, 1.0f}), 0u); // out of range
    EXPECT_EQ(e->playSound({"gone", std::nullopt, 1.0f, 1.0f}), 0u);                  // missing file
    EXPECT_EQ(e->playSound({"nothing", std::nullopt, 1.0f, 1.0f}), 0u);
    EXPECT_EQ(e->playingSounds(), 1u);
    e->setVolumes({1.0f, 1.0f, 0.5f});
    e->update(0.1f);
    EXPECT_LE(e->playingSounds(), 1u);
    // The null device only mixes on demand, so the beep never reaches its end
    // here; the mixer's age limit stops it, deterministically.
    for (int i = 0; i < 11; ++i)
        e->update(1.0f);
    EXPECT_EQ(e->playingSounds(), 0u);
    EXPECT_TRUE(e->effects().voices().empty());
    e.reset();
    std::filesystem::remove_all(dir);
}

TEST(AudioEngine, SilentEngineStillMixesEffects) {
    const std::filesystem::path dir = makeSoundDir("dc_audio_test_sfx_silent");
    AudioDesc desc;
    desc.musicDir = dir;
    desc.soundDir = dir;
    desc.silent = true;
    auto e = AudioEngine::create(desc);
    EXPECT_TRUE(e->isSilent());
    const u32 id = e->playSound({"ui.click", std::nullopt, 1.0f, 1.0f});
    EXPECT_NE(id, 0u);
    ASSERT_EQ(e->effects().voices().size(), 1u);
    EXPECT_FLOAT_EQ(e->effects().voices()[0].gain, 0.5f);
    EXPECT_EQ(e->playingSounds(), 0u);
    e->update(0.016f); // nothing plays, so voices finish at once
    EXPECT_TRUE(e->effects().voices().empty());
    for (int i = 0; i < 100; ++i) {
        e->playSound({"ui.click", std::nullopt, 1.0f, 1.0f});
        e->update(0.05f);
    }
    EXPECT_TRUE(e->effects().voices().empty());
    std::filesystem::remove_all(dir);
}

TEST(AudioEngine, NoSoundDirNoEffects) {
    AudioDesc desc;
    desc.musicDir = DC_MUSIC_DIR;
    desc.silent = true;
    auto e = AudioEngine::create(desc);
    EXPECT_TRUE(e->effects().bank().cues().empty());
    EXPECT_EQ(e->playSound({"ui.click", std::nullopt, 1.0f, 1.0f}), 0u);
}

TEST(MusicZone, MenusThenOverworld) {
    EXPECT_EQ(game::musicZone({false}), "menu");
    EXPECT_EQ(game::musicZone({true}), "overworld");
}
