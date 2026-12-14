dc_add_module(render
    SOURCES
        src/renderer.cpp
        src/renderer_null.cpp
        src/view.cpp
        src/view_math.cpp
        src/atmosphere.cpp
        src/range_allocator.cpp
        src/chunk_table.cpp
        src/test_scene.cpp
        src/lit_scene.cpp
        src/hud_text.cpp
        src/texture_pack.cpp
    DEPS
        core
        platform
        world
        meshing)

if(DC_WITH_VULKAN)
    find_package(VulkanHeaders CONFIG REQUIRED)
    find_package(volk CONFIG REQUIRED)
    find_package(VulkanMemoryAllocator CONFIG REQUIRED)
    include(DcVkBootstrap) # vk-bootstrap from vcpkg/system, else FetchContent

    # stb_image for block textures: vcpkg installs it at the include root,
    # Debian/Ubuntu (libstb-dev) under stb/.
    find_path(DC_STB_INCLUDE_DIR stb_image.h PATH_SUFFIXES stb REQUIRED)

    target_sources(dc_render PRIVATE
        src/vk/vk_device.cpp
        src/vk/vk_renderer.cpp
        src/vk/vk_textures.cpp
        src/vk/vk_models.cpp
        src/vk/vk_memory.cpp
        src/image_io.cpp)
    if(NOT MSVC)
        # Vulkan's `VkFooCreateInfo info{VK_STRUCTURE_TYPE_...}` idiom zero-initialises the rest on purpose.
        set_source_files_properties(src/vk/vk_device.cpp src/vk/vk_renderer.cpp src/vk/vk_textures.cpp src/vk/vk_models.cpp
            PROPERTIES COMPILE_OPTIONS "-Wno-missing-field-initializers")
    endif()
    target_link_libraries(dc_render PRIVATE
        Vulkan::Headers volk::volk vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator)
    target_include_directories(dc_render SYSTEM PRIVATE ${DC_STB_INCLUDE_DIR})
    target_compile_definitions(dc_render PRIVATE DC_WITH_VULKAN=1 VK_NO_PROTOTYPES)

    # ---- Shaders: GLSL -> SPIR-V -> C++ arrays embedded in the library --------
    # vcpkg installs the compiler as a host tool, under <installed>/<host triplet>/tools/glslang;
    # the host triplet (e.g. x64-windows) can differ from the target (x64-windows-static-md).
    set(dc_glslang_hints)
    foreach(dir IN ITEMS "${VCPKG_INSTALLED_DIR}" "${_VCPKG_INSTALLED_DIR}")
        if(dir)
            file(GLOB found LIST_DIRECTORIES true "${dir}/*/tools/glslang")
            list(APPEND dc_glslang_hints ${found})
        endif()
    endforeach()
    find_program(DC_GLSLANG NAMES glslangValidator glslang
        HINTS ${dc_glslang_hints} $ENV{VULKAN_SDK}/bin
        REQUIRED)
    message(STATUS "render: shader compiler ${DC_GLSLANG}")
    set(shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/shaders)
    set(shader_out ${CMAKE_CURRENT_BINARY_DIR}/shaders)
    set(shaders chunk.vert chunk.frag chunk_fluid.frag sky.vert sky.frag cull.comp hiz_reduce.comp lines.vert lines.frag entity.vert entity.frag model.vert model.frag ui.vert ui.frag
        world_quad.vert world_quad.frag world_quad_multiply.frag)
    file(GLOB shader_includes CONFIGURE_DEPENDS ${shader_dir}/*.glsl)
    set(shader_headers)
    foreach(shader IN LISTS shaders)
        string(MAKE_C_IDENTIFIER ${shader} id)
        set(spv ${shader_out}/${shader}.spv)
        set(hdr ${shader_out}/${id}.spv.h)
        add_custom_command(
            OUTPUT ${hdr}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${shader_out}
            COMMAND ${DC_GLSLANG} -V --target-env vulkan1.3 -I${shader_dir} -o ${spv} ${shader_dir}/${shader}
            COMMAND ${CMAKE_COMMAND} -DINPUT=${spv} -DOUTPUT=${hdr} -DNAME=k_${id}
                    -P ${PROJECT_SOURCE_DIR}/cmake/DcEmbedSpirv.cmake
            DEPENDS ${shader_dir}/${shader} ${shader_includes} ${PROJECT_SOURCE_DIR}/cmake/DcEmbedSpirv.cmake
            COMMENT "Compiling shader ${shader}"
            VERBATIM)
        list(APPEND shader_headers ${hdr})
    endforeach()
    add_custom_target(dc_render_shaders DEPENDS ${shader_headers})
    add_dependencies(dc_render dc_render_shaders)
    target_include_directories(dc_render PRIVATE ${shader_out})
endif()
