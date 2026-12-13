# Block textures: pack game/assets/textures/blocks into the array file, manifest
# and PNG copies next to the executables (bin/assets/textures/blocks), where
# the client's Renderer::loadBlockTextures() looks for them.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(DC_BLOCK_TEXTURE_SRC ${CMAKE_CURRENT_SOURCE_DIR}/textures/blocks)
set(DC_BLOCK_TEXTURE_DIR ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/textures/blocks
    CACHE INTERNAL "Packed block textures (block_textures.dcta, manifest, PNGs)")

file(GLOB block_texture_pngs CONFIGURE_DEPENDS ${DC_BLOCK_TEXTURE_SRC}/*.png)
set(texgen_dir ${PROJECT_SOURCE_DIR}/tools/texgen)

add_custom_command(
    OUTPUT ${DC_BLOCK_TEXTURE_DIR}/block_textures.dcta ${DC_BLOCK_TEXTURE_DIR}/block_textures.json
    COMMAND Python3::Interpreter -B ${texgen_dir}/pack_block_textures.py
            --src ${DC_BLOCK_TEXTURE_SRC} --out ${DC_BLOCK_TEXTURE_DIR}
    DEPENDS ${DC_BLOCK_TEXTURE_SRC}/textures.json ${DC_BLOCK_TEXTURE_SRC}/palette.json ${block_texture_pngs}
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
add_custom_target(game_data ALL DEPENDS ${DC_GAME_DATA_DIR}/content.dcc)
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
