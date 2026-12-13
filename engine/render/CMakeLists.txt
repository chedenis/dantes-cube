dc_add_module(render
    SOURCES
        src/renderer.cpp
        src/renderer_null.cpp
        src/view.cpp
        src/view_math.cpp
        src/range_allocator.cpp
        src/chunk_table.cpp
        src/test_scene.cpp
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
        src/vk/vk_memory.cpp
        src/image_io.cpp)
    if(NOT MSVC)
        # Vulkan's `VkFooCreateInfo info{VK_STRUCTURE_TYPE_...}` idiom zero-initialises the rest on purpose.
        set_source_files_properties(src/vk/vk_device.cpp src/vk/vk_renderer.cpp src/vk/vk_textures.cpp
            PROPERTIES COMPILE_OPTIONS "-Wno-missing-field-initializers")
    endif()
    target_link_libraries(dc_render PRIVATE
        Vulkan::Headers volk::volk vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator)
    target_include_directories(dc_render SYSTEM PRIVATE ${DC_STB_INCLUDE_DIR})
    target_compile_definitions(dc_render PRIVATE DC_WITH_VULKAN=1 VK_NO_PROTOTYPES)

    # ---- Shaders: GLSL -> SPIR-V -> C++ arrays embedded in the library --------
    find_program(DC_GLSLANG NAMES glslangValidator glslang
        HINTS
            ${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/glslang
            ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/glslang
            $ENV{VULKAN_SDK}/bin
        REQUIRED)
    set(shader_dir ${CMAKE_CURRENT_SOURCE_DIR}/shaders)
    set(shader_out ${CMAKE_CURRENT_BINARY_DIR}/shaders)
    set(shaders chunk.vert chunk.frag cull.comp hiz_reduce.comp lines.vert lines.frag)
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
