# Audio

`dc::audio` (engine/audio) plays background music on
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

Sound effects (block breaking: `client::BlockEffects::setBreakListener`) will
use the same engine and the Sound effects volume.
