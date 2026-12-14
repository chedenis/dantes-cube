# Audio: background music (zones, crossfades) on miniaudio; sound effects later.
# Client only: sim and the dedicated server never link it.
dc_add_module(audio
    SOURCES
        src/music.cpp
        src/audio.cpp
    DEPS
        core
    PRIVATE_LIBS
        dc::miniaudio)
