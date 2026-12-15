# Items, inventories and data-driven crafting recipes. Pure game logic with no
# platform or render code, so the headless sim and the client both link it.
dc_add_module(items
    SOURCES
        src/item.cpp
        src/inventory.cpp
        src/content.cpp
        src/furnace.cpp
        src/campfire.cpp
        src/hunger.cpp
        src/player_save.cpp
        src/tools.cpp
        src/armor.cpp
        src/enchant.cpp
        src/effects.cpp
        src/brewing.cpp
        src/trading.cpp
        src/progress.cpp
    DEPS
        core
        world)
