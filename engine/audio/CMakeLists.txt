# Audio: background music (zones, crossfades) and sound effects on miniaudio.
# Client only: sim and the dedicated server never link it.
dc_add_module(audio
    SOURCES
        src/music.cpp
        src/sfx.cpp
        src/audio.cpp
    DEPS
        core
    PRIVATE_LIBS
        dc::miniaudio)
