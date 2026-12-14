# Sound effects generator

`make_sounds.py` synthesises every sound effect in `game/assets/sounds` from
noise, sines and filters (numpy only). It uses no samples and downloads nothing,
so the sounds are license-clean. It also writes `sounds.cfg`. Runs are
deterministic, because each file is seeded from its own name.

    python3 tools/sfx/make_sounds.py           # regenerate WAVs + sounds.cfg
    python3 tools/sfx/make_sounds.py --table   # also list duration and peak per file
    python3 tools/sfx/check_materials.py       # blocks with no sound material (should print none)

- Files are 16-bit mono 44.1 kHz WAV. Each one is normalised to -3 dBFS peak.
  Loudness in game comes from the cue gains in `sounds.cfg`.
- The style is soft and warm. Attacks are gentle, tails are short, noise is
  low-passed, and nothing is harsh. Edit the generator, not `sounds.cfg`, which
  it overwrites.
- Block sounds are built per material (`MATERIALS`): a filtered noise burst, a
  granular crunch, a resonant body (modes) and a low thump. Steps, digs (hit),
  placing, breaking and landing are the same parts at different weights.
- Creature voices are families (`VOICES`). `ARCHETYPES` maps every creature in
  `engine/creatures/src/roster.cpp` to a family and gives its gains. When you
  add a creature, add a row there.
- `game/assets/sounds/materials.cfg` is written by hand. It maps block family
  names to materials with `*` globs, and the first matching line wins. After you
  add blocks, run `check_materials.py`. You can pass `--names file.txt` to check
  names the scraper can't see.
- CMake copies `game/assets/sounds/*.wav` and `*.cfg` to `bin/assets/sounds`
  (target `sounds`).
