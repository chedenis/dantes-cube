# Block textures: pack game/assets/textures/blocks into the array file, manifest
# and PNG copies next to the executables (bin/assets/textures/blocks), where
# the client's Renderer::loadBlockTextures() looks for them.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

# DC_BLOCK_TEXTURE_SRC can point at a texture folder outside the repo (same
# layout: textures.json plus one PNG per layer, any power-of-two size) to try
# a personal texture set locally without committing it:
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
set(texgen_dir ${PROJECT_SOURCE_DIR}/tools/texgen)

add_custom_command(
    OUTPUT ${DC_BLOCK_TEXTURE_DIR}/block_textures.dcta ${DC_BLOCK_TEXTURE_DIR}/block_textures.json
    COMMAND Python3::Interpreter -B ${texgen_dir}/pack_block_textures.py
            --src ${block_texture_src} --out ${DC_BLOCK_TEXTURE_DIR}
    DEPENDS ${block_texture_src}/textures.json ${block_texture_pngs}
            ${texgen_dir}/pack_block_textures.py ${texgen_dir}/pngio.py
    COMMENT "Packing block textures"
    VERBATIM)
add_custom_target(block_textures ALL
    DEPENDS ${DC_BLOCK_TEXTURE_DIR}/block_textures.dcta ${DC_BLOCK_TEXTURE_DIR}/block_textures.json)
set_target_properties(block_textures PROPERTIES FOLDER "assets")
