#!/bin/sh
# Fit the Tripo3D creature exports into game/assets/models/townsfolk/.
# Usage: fit_creatures.sh RAW_DIR   (Ches's raw Tripo GLBs, one per creature,
# named after the archetype: the project files keep them in creatures/tripo/raw/). Heights are the
# creatures' hitbox heights in engine/creatures/src/roster.cpp (reef fish: its
# box model's fin tip). Eye windows turn Tripo's modelled eyes into flat paint.
set -e
here=$(dirname "$0")
src=${1:?raw Tripo GLB folder}
dst=$here/../../game/assets/models/townsfolk
fit() { name=$1; shift; python3 "$here/fit_tripo.py" -- "$src/$name.glb" "$dst/$name.glb" "$@"; }
fit chicken 0.5 --yaw -90
fit duck 0.55 --yaw -90
fit hedgehog 0.3
fit frog 0.25
fit crab 0.3
fit minnow 0.12 --eyes "S:0.78,1.0,0.3,0.9"
fit reef_fish 0.3 --eyes "0.2,0.9,0.24,0.62"
fit pufferfish 0.3 --eyes "0.06,0.62,0.38,0.68"
fit jellyfish 0.5
fit bat 0.3
fit cave_newt 0.2 --yaw 90
fit ash_imp 1.2
fit gloomling 0.95
fit bone_knight 1.8
