# Block textures: pack game/assets/textures/blocks into the array file, manifest
# and PNG copies next to the executables (bin/assets/textures/blocks), where
# the client's Renderer::loadBlockTextures() looks for them.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

# DC_BLOCK_TEXTURE_SRC can point at a texture folder outside the repo (same
# layout: textures.json plus one PNG per layer, any power-of-two size) to try
# a personal texture set locally without committing it. Its palette.json may
# leave out "ramps" (or be absent if no layer is tinted) to allow any colours:
#   cmake -B build -DDC_BLOCK_TEXTURE_SRC=C:/path/to/my-textures
# Reset with -DDC_BLOCK_TEXTURE_SRC= (empty) to go back to the repo's textures.
set(DC_BLOCK_TEXTURE_SRC "" CACHE PATH "Optional local block texture folder (default: game/assets/textures/blocks)")
if(DC_BLOCK_TEXTURE_SRC)
    set(block_texture_src ${DC_BLOCK_TEXTURE_SRC})
    message(STATUS "Block textures: using local folder ${block_texture_src}")
else()
    set(block_texture_src ${CMAKE_CURRENT_SOURCE_DIR}/textures/blocks)
endif()
set(DC_BLOCK_TEXTURE_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/textures/blocks
    CACHE INTERNAL "Packed block textures (block_textures.dcta, manifest, PNGs)")

file(GLOB block_texture_pngs CONFIGURE_DEPENDS ${block_texture_src}/*.png)
# palette.json is optional in a local folder; depend on it only when it is there.
set(block_texture_palette)
if(EXISTS ${block_texture_src}/palette.json)
    set(block_texture_palette ${block_texture_src}/palette.json)
endif()
set(texgen_dir ${PROJECT_SOURCE_DIR}/tools/texgen)

add_custom_command(
    OUTPUT ${DC_BLOCK_TEXTURE_DIR}/block_textures.dcta ${DC_BLOCK_TEXTURE_DIR}/block_textures.json
    COMMAND Python3::Interpreter -B ${texgen_dir}/pack_block_textures.py
            --src ${block_texture_src} --out ${DC_BLOCK_TEXTURE_DIR}
    DEPENDS ${block_texture_src}/textures.json ${block_texture_palette} ${block_texture_pngs}
            ${texgen_dir}/pack_block_textures.py ${texgen_dir}/pngio.py
    COMMENT "Packing block textures"
    VERBATIM)
add_custom_target(block_textures ALL
    DEPENDS ${DC_BLOCK_TEXTURE_DIR}/block_textures.dcta ${DC_BLOCK_TEXTURE_DIR}/block_textures.json)
set_target_properties(block_textures PROPERTIES FOLDER "assets")

# Item content (items, drops, recipes): copied next to the executables
# (bin/assets/data), where game::defaultContentPath() looks for it.
set(DC_GAME_DATA_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/data
    CACHE INTERNAL "Game data files (content.dcc)")
add_custom_command(
    OUTPUT ${DC_GAME_DATA_DIR}/content.dcc
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/data/content.dcc ${DC_GAME_DATA_DIR}/content.dcc
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/data/content.dcc
    COMMENT "Copying item content"
    VERBATIM)
add_custom_command(
    OUTPUT ${DC_GAME_DATA_DIR}/advancements.dca
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/data/advancements.dca ${DC_GAME_DATA_DIR}/advancements.dca
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/data/advancements.dca
    COMMENT "Copying advancements"
    VERBATIM)
add_custom_target(game_data ALL DEPENDS ${DC_GAME_DATA_DIR}/content.dcc ${DC_GAME_DATA_DIR}/advancements.dca)
set_target_properties(game_data PROPERTIES FOLDER "assets")

# Models (glTF/GLB): copied next to the executables (bin/assets/models), where
# the client loads ClientConfig::avatarModel and figureModels from.
set(DC_MODEL_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/models
    CACHE INTERNAL "glTF models next to the executables")
# Subfolders (models/townsfolk: ClientConfig::figureModels) keep their paths.
file(GLOB_RECURSE model_files CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/models
     ${CMAKE_CURRENT_SOURCE_DIR}/models/*.glb)
set(model_outputs)
foreach(model_name IN LISTS model_files)
    set(model ${CMAKE_CURRENT_SOURCE_DIR}/models/${model_name})
    get_filename_component(model_subdir ${DC_MODEL_DIR}/${model_name} DIRECTORY)
    add_custom_command(
        OUTPUT ${DC_MODEL_DIR}/${model_name}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${model_subdir}
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${model} ${DC_MODEL_DIR}/${model_name}
        DEPENDS ${model}
        COMMENT "Copying model ${model_name}"
        VERBATIM)
    list(APPEND model_outputs ${DC_MODEL_DIR}/${model_name})
endforeach()
add_custom_target(models ALL DEPENDS ${model_outputs})
set_target_properties(models PROPERTIES FOLDER "assets")

# Music (music.cfg plus the tracks it names): copied next to the executables
# (bin/assets/music), where the client's AudioEngine reads them.
set(DC_MUSIC_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/music
    CACHE INTERNAL "Background music next to the executables")
file(GLOB music_files CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/music
     ${CMAKE_CURRENT_SOURCE_DIR}/music/*.mp3 ${CMAKE_CURRENT_SOURCE_DIR}/music/*.flac
     ${CMAKE_CURRENT_SOURCE_DIR}/music/*.wav ${CMAKE_CURRENT_SOURCE_DIR}/music/music.cfg)
set(music_outputs)
foreach(music_name IN LISTS music_files)
    add_custom_command(
        OUTPUT ${DC_MUSIC_DIR}/${music_name}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_MUSIC_DIR}
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/music/${music_name} ${DC_MUSIC_DIR}/${music_name}
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/music/${music_name}
        COMMENT "Copying music ${music_name}"
        VERBATIM)
    list(APPEND music_outputs ${DC_MUSIC_DIR}/${music_name})
endforeach()
add_custom_target(music ALL DEPENDS ${music_outputs})
set_target_properties(music PROPERTIES FOLDER "assets")

# Sound effects (sounds.cfg, materials.cfg and the WAVs they name, made by
# tools/sfx/make_sounds.py): copied next to the executables
# (bin/assets/sounds), where the client's AudioEngine reads them.
set(DC_SOUNDS_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/sounds
    CACHE INTERNAL "Sound effects next to the executables")
file(GLOB sound_files CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/sounds
     ${CMAKE_CURRENT_SOURCE_DIR}/sounds/*.wav ${CMAKE_CURRENT_SOURCE_DIR}/sounds/*.cfg)
set(sound_outputs)
foreach(sound_name IN LISTS sound_files)
    add_custom_command(
        OUTPUT ${DC_SOUNDS_DIR}/${sound_name}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${DC_SOUNDS_DIR}
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/sounds/${sound_name} ${DC_SOUNDS_DIR}/${sound_name}
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/sounds/${sound_name}
        COMMENT "Copying sound ${sound_name}"
        VERBATIM)
    list(APPEND sound_outputs ${DC_SOUNDS_DIR}/${sound_name})
endforeach()
add_custom_target(sounds ALL DEPENDS ${sound_outputs})
set_target_properties(sounds PROPERTIES FOLDER "assets")
