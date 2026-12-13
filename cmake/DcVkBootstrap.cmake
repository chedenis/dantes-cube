# vk-bootstrap: from vcpkg or an installed package when available, otherwise
# fetched at a tag that matches the Vulkan headers (Ubuntu 24.04 ships 1.3.275
# and has no vk-bootstrap package).
find_package(vk-bootstrap CONFIG QUIET)
if(NOT vk-bootstrap_FOUND)
    include(FetchContent)
    find_package(VulkanHeaders CONFIG REQUIRED)
    set(dc_vkb_tag "v${VulkanHeaders_VERSION}")
    message(STATUS "vk-bootstrap not found; fetching ${dc_vkb_tag}")
    set(VK_BOOTSTRAP_TEST OFF CACHE BOOL "" FORCE)
    set(VK_BOOTSTRAP_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(vk_bootstrap
        GIT_REPOSITORY https://github.com/charles-lunarg/vk-bootstrap.git
        GIT_TAG ${dc_vkb_tag}
        GIT_SHALLOW TRUE
        SYSTEM)
    FetchContent_MakeAvailable(vk_bootstrap)
    if(NOT TARGET vk-bootstrap::vk-bootstrap)
        add_library(vk-bootstrap::vk-bootstrap ALIAS vk-bootstrap)
    endif()
endif()
