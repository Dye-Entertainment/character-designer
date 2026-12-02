cmake_minimum_required(VERSION 3.28)

set(EVOGINE_DIR "${CMAKE_CURRENT_LIST_DIR}/../evogine" CACHE PATH "Path to the evogine checkout")
get_filename_component(EVOGINE_DIR "${EVOGINE_DIR}" ABSOLUTE)

include(${EVOGINE_DIR}/src/cmake/evogine.cmake)
include(${EVOGINE_DIR}/src/cmake/cmake.cmake)

set(APPLICATION_TARGET character-designer)
project(character-designer CXX C)

set(PROJECT_ROOT_DIR ${CMAKE_CURRENT_LIST_DIR})
file(GLOB_RECURSE PROJECT_SOURCE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/src/*.cpp")
file(GLOB_RECURSE PROJECT_HEADER_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/src/*.h")
add_executable(${APPLICATION_TARGET} ${PROJECT_SOURCE_FILES} ${PROJECT_HEADER_FILES})
target_include_directories(${APPLICATION_TARGET} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src/")

set(WINDOW_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(WINDOW_BACKEND sdl CACHE STRING "Set backend" FORCE)
set(ECS_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(GRAPHICS_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(GRAPHICS_BACKEND opengl CACHE STRING "Set backend" FORCE)
set(RESOURCE_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(NLOHMANNJSON_EXTENSION_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(SDL_EXTENSION_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(FASTGLTF_EXTENSION_ENABLED OFF CACHE BOOL "Enable feature" FORCE)
set(STB_EXTENSION_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(UTILS_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(INPUT_ENABLED ON CACHE BOOL "Enable feature" FORCE)
set(FILE_ENABLED OFF CACHE BOOL "Enable feature" FORCE)
add_subdirectory(${EVOGINE_DIR}/src engine_build)

target_link_libraries(${APPLICATION_TARGET} PRIVATE evogine)
ADD_RESOURCE_PATH("game,${CMAKE_CURRENT_LIST_DIR}/resources")
GENERATE_RESOURCE_HEADER()
generate_components()
GENERATE_ECS_HEADER()

if(EMSCRIPTEN)
    set(WEB_OUTPUT_DIR "${CMAKE_BINARY_DIR}/web")
    set_target_properties(${APPLICATION_TARGET} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${WEB_OUTPUT_DIR}"
            OUTPUT_NAME "engine"
            SUFFIX ".js"
    )

    set(PRELOAD_ARGS
            "SHELL:--preload-file ${CMAKE_CURRENT_LIST_DIR}/resources@/game"
            "SHELL:--preload-file ${EVOGINE_DIR}/resources@/engine"
    )
    foreach(template_dir IN LISTS COMPONENT_TEMPLATE_DIR_PATHS)
        list(APPEND PRELOAD_ARGS "SHELL:--preload-file ${template_dir}@/game/templates")
    endforeach()

    target_link_options(${APPLICATION_TARGET} PRIVATE
            ${PRELOAD_ARGS}
            "-sEXPORTED_FUNCTIONS=['_main','_malloc','_free']"
            "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','HEAPU8','UTF8ToString','stringToNewUTF8','ENV']"
            "-sMODULARIZE=0"
            "-sALLOW_MEMORY_GROWTH=1"
            "-sSTACK_SIZE=1048576"
            "-sENVIRONMENT=web"
    )

    add_custom_target(web_frontend ALL
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_LIST_DIR}/web" "${WEB_OUTPUT_DIR}"
            COMMENT "Copying web front-end into ${WEB_OUTPUT_DIR}"
    )
    add_dependencies(web_frontend ${APPLICATION_TARGET})
endif()
