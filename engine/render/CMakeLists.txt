dc_add_module(render
    SOURCES
        src/renderer_null.cpp
        src/view.cpp
    DEPS
        core
        platform
        world
        meshing)

if(DC_WITH_VULKAN)
    # WS1: add the Vulkan backend sources, compile shaders/*.glsl to SPIR-V
    # (glslc/glslangValidator) as a build step, and make Renderer::create pick Vulkan.
    find_package(VulkanHeaders CONFIG REQUIRED)
    find_package(volk CONFIG REQUIRED)
    find_package(vk-bootstrap CONFIG REQUIRED)
    find_package(VulkanMemoryAllocator CONFIG REQUIRED)
    target_link_libraries(dc_render PRIVATE
        Vulkan::Headers volk::volk vk-bootstrap::vk-bootstrap GPUOpen::VulkanMemoryAllocator)
    target_compile_definitions(dc_render PRIVATE DC_WITH_VULKAN=1)
endif()
