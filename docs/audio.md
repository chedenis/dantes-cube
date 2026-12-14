# Audio

`dc::audio` (engine/audio) plays background music and sound effects on
[miniaudio](https://miniaud.io) (single header; vcpkg port `miniaudio`, or
fetched from git by `system-deps`). Only the client links it.

## Music

* Tracks live in `game/assets/music` and are copied to `bin/assets/music`.
  MP3, FLAC and WAV decode out of the box (no Vorbis/Opus decoder is built in).
* `music.cfg` maps **zones** to tracks: `zone = file [gain]`. Gain is the
  track's loudness (0..1); the shipped track plays at 0.6 so it sits softly
  under the game. The player's Master and Music sliders (Settings, Audio,
  saved in `saves/settings.cfg`) multiply on top and apply live.
* The client sets a zone every frame (`game/client/music_zone.hpp`): `menu` on
  the title screen, world list and loading screen; `overworld` in a world,
  including its pause menu. Zones are dotted: a zone with no line of its own
  uses its parent, then `default`.
* `MusicDirector` (pure, unit tested) fades a new track in and the old one out
  over 3 s (smoothstep), keeps a track playing when the new zone names the same
  file, and turns a fade around when the player walks straight back.
  `AudioEngine` streams each voice from disk (opened on miniaudio's job thread,
  looping) and sets its volume from the director every frame.
* No sound device (CI, headless runs, `--mute`): the engine is silent but the
  director still runs, so behaviour is the same.

## Adding music for a biome or area

1. Drop the file in `game/assets/music` (reconfigure CMake so it is copied).
2. Add a line to `music.cfg`, e.g. `overworld.desert = dunes.mp3 0.6`.
3. Return that zone from `game::musicZone()` (give `MusicZoneInput` the
   player's biome or depth band). Unlisted sub-zones fall back to their parent,
   so zones can be added before they have music.

## Sound effects

* Effects live in `game/assets/sounds` (WAV) and are copied to
  `bin/assets/sounds`. `AudioDesc::soundDir` points the engine at that folder;
  empty means no effects.
* `sounds.cfg` maps dotted **names** to cues, one per line (`#` starts a comment):

  ```
  # name = file [file ...] [gain=0.8] [pitch=0.1] [range=24] [voices=4] [gap=0.05]
  block.break       = break_dirt_1.wav break_dirt_2.wav
  block.break.stone = break_stone_1.wav break_stone_2.wav gain=0.7
  ui.click          = click.wav gain=0.5
  ```

  | key    | default | meaning (clamped to)                                            |
  |--------|---------|-----------------------------------------------------------------|
  | gain   | 1       | loudness (0..1)                                                 |
  | pitch  | 0.08    | random pitch change per play, +- this fraction (0..0.5)        |
  | range  | 24      | metres; full volume within range/8, silent at range (1..512)   |
  | voices | 4       | most copies of this cue at once; the oldest stops (1..32)      |
  | gap    | 0.04    | seconds; a repeat sooner than this is dropped (0..5)           |

  Bad lines (no `=`, no file, a bad number, an unknown key) are skipped and
  counted in one warning. A later line with the same name replaces the earlier.
* **Names and fallback.** A name with no line of its own uses its parent:
  `step.gravel` plays `step`, `block.break.glass` plays `block.break`. There
  is no `default`, so an unknown family stays silent. The game asks for the
  most specific name (`block.break.<material>`, `creature.hurt.<archetype>`)
  and the cfg decides how specific the sounds really are.
* **Variety.** Each play picks one of the cue's files at random, never the one
  it played last when there is a choice, and varies the pitch by up to
  `pitch` (on top of the request's own pitch factor).
* **Distance and pan.** A sound with a position is as loud as it is at the
  nearest listener: full within range/8, then smoothstep to 0 at `range`;
  beyond every listener's range it does not play at all. With exactly one
  listener the sound is panned by which side it is on (at most 80% to one
  side, centred within about 1 m of the head). In split screen (2 to 4
  listeners) the players share the speakers, so nothing is panned. A request
  with no position (UI, the local player's own sounds) plays full and centred.
* **Caps.** Per cue, `voices` copies at once (the oldest stops). In all,
  `SfxMixer::kMaxVoices` (32): past that the quietest voice stops, or the new
  sound is dropped if it is the quietest. Voices still alive after
  `SfxMixer::kMaxAge` (10 s) are dropped.
* `SfxMixer` (pure, unit tested) makes those decisions; `AudioEngine` turns
  each voice into an `ma_sound`. Every file in the bank is registered with
  miniaudio's resource manager at start and decoded whole on its job thread,
  so a play never waits on disk. Volume is the voice gain times the Master and
  Sound effects sliders and applies live. Missing files are warned about once.
  With no sound device the mixer still runs and voices finish at the next
  `update()`, so game code behaves the same.

## Adding a sound

1. Drop the WAV in `game/assets/sounds` (reconfigure CMake so it is copied).
2. Add or extend a line in `sounds.cfg`, e.g.
   `block.break.glass = glass_1.wav glass_2.wav gain=0.8`. Several files per
   line give variety for free.
3. If the game does not ask for that name yet, play it with
   `AudioEngine::playSound({"my.sound", position})` (no position for UI).
   A name can be asked for before it has a line: it falls back to its parent
   or stays silent.

