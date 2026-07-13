cmake_minimum_required(VERSION 3.25)

project(mohaa_dx12_wrapper VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32)
    message(FATAL_ERROR "renderer_dx12 is Windows-only")
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_SHARED_LIBRARY_PREFIX "")

set(SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/code")

include(CTest)

set(RENDERER_DX12_SOURCES
    ${SOURCE_DIR}/rendererdx12/tr_dx12_device.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_draw.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_effects.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_3d.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_atmosphere.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_lighting.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_light_query_cache.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_lightgrid.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_materials.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_model.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_models3d.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_modules.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_overlay.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_public.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_scene.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_shaders.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_shadows.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_skins.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_swipe.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_surface_picker.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_transparency.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_utils.cpp
    ${SOURCE_DIR}/rendererdx12/tr_dx12_world.cpp
)

set(RENDERER_COMMON_SOURCES
    ${SOURCE_DIR}/renderercommon/puff.c
    ${SOURCE_DIR}/renderercommon/tr_image_bmp.c
    ${SOURCE_DIR}/renderercommon/tr_image_jpg.c
    ${SOURCE_DIR}/renderercommon/tr_image_pcx.c
    ${SOURCE_DIR}/renderercommon/tr_image_png.c
    ${SOURCE_DIR}/renderercommon/tr_image_tga.c
    ${SOURCE_DIR}/renderercommon/tr_noise.c
    ${SOURCE_DIR}/renderercommon/tr_subs.c
    ${SOURCE_DIR}/qcommon/q_shared.c
    ${SOURCE_DIR}/qcommon/q_math.c
    ${SOURCE_DIR}/corepp/str.cpp
)

file(GLOB JPEG_SOURCES CONFIGURE_DEPENDS
    ${SOURCE_DIR}/thirdparty/jpeg-9f/j*.c)

add_library(renderer_dx12 SHARED
    ${RENDERER_DX12_SOURCES}
    ${RENDERER_COMMON_SOURCES}
    ${JPEG_SOURCES})

set(RENDERER_INCLUDE_DIRS
    ${SOURCE_DIR}
    ${SOURCE_DIR}/rendererdx12
    ${SOURCE_DIR}/renderercommon
    ${SOURCE_DIR}/qcommon
    ${SOURCE_DIR}/corepp
    ${SOURCE_DIR}/tiki
    ${SOURCE_DIR}/skeletor
    ${SOURCE_DIR}/thirdparty/jpeg-9f
    ${SOURCE_DIR}/thirdparty/SDL2-2.32.8/include)

target_include_directories(renderer_dx12 PRIVATE ${RENDERER_INCLUDE_DIRS})

target_compile_definitions(renderer_dx12 PRIVATE
    REF_DLL=1
    USE_RENDERER_DLOPEN
    USE_INTERNAL_SDL_HEADERS
    USE_INTERNAL_JPEG)

if(MSVC)
    target_compile_options(renderer_dx12 PRIVATE /MP)
    set_source_files_properties(${RENDERER_DX12_SOURCES} PROPERTIES
        COMPILE_OPTIONS "/W4;/permissive-;/wd4201;/wd4458")
endif()

target_link_libraries(renderer_dx12 PRIVATE
    ${SOURCE_DIR}/thirdparty/libs/win64/SDL2main.lib
    ${SOURCE_DIR}/thirdparty/libs/win64/SDL2.lib
    d3d12
    dxgi
    dxguid
    d3dcompiler
    ws2_32
    winmm
    psapi
    dbghelp)

set_target_properties(renderer_dx12 PROPERTIES
    OUTPUT_NAME "renderer_dx12"
    VERSION "${PROJECT_VERSION}"
    WINDOWS_EXPORT_ALL_SYMBOLS OFF)

install(TARGETS renderer_dx12
    RUNTIME DESTINATION .
    LIBRARY DESTINATION .)

if(BUILD_TESTING)
    add_executable(dx12_utils_tests
        ${SOURCE_DIR}/rendererdx12/tests/tr_dx12_utils_tests.cpp
        ${SOURCE_DIR}/rendererdx12/tr_dx12_light_query_cache.cpp
        ${SOURCE_DIR}/rendererdx12/tr_dx12_shaders.cpp
        ${SOURCE_DIR}/rendererdx12/tr_dx12_utils.cpp)
    target_include_directories(dx12_utils_tests PRIVATE ${RENDERER_INCLUDE_DIRS})
    target_compile_definitions(dx12_utils_tests PRIVATE
        REF_DLL=1
        USE_INTERNAL_SDL_HEADERS)
    if(MSVC)
        target_compile_options(dx12_utils_tests PRIVATE /W4 /permissive- /wd4201 /wd4458)
    endif()
    target_link_libraries(dx12_utils_tests PRIVATE d3dcompiler)
    add_test(NAME dx12_utils COMMAND dx12_utils_tests)
endif()
