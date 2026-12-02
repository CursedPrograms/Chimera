cmake_minimum_required(VERSION 3.20)
project(Chimera VERSION 2.0.0 LANGUAGES C CXX)
# Chimera: an image editor. SDL2 (window, input), OpenGL 3, Dear ImGui (the interface), stb (PNG/JPG), and
# ONNX Runtime's C header (Select Subject; onnxruntime.dll is loaded at run time, next to the exe).
# Only SDL2 has to be installed; the rest is fetched here (or taken from external/ when it's there).
#
#   Windows: build.bat (fetches SDL2's VC package and ONNX Runtime into external/)    Linux: ./build.sh (libsdl2-dev)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
if(EXISTS ${CMAKE_SOURCE_DIR}/external/imgui-1.90.4/imgui.h)
    set(FETCHCONTENT_SOURCE_DIR_IMGUI ${CMAKE_SOURCE_DIR}/external/imgui-1.90.4)
endif()
FetchContent_Declare(imgui URL https://github.com/ocornut/imgui/archive/refs/tags/v1.90.4.tar.gz)
FetchContent_MakeAvailable(imgui)

# stb_image / stb_image_write and ONNX Runtime's C API header: single files
set(STB_DIR ${CMAKE_SOURCE_DIR}/external/stb)
foreach(f stb_image.h stb_image_write.h stb_truetype.h)
    if(NOT EXISTS ${STB_DIR}/${f})
        file(DOWNLOAD https://raw.githubusercontent.com/nothings/stb/master/${f} ${STB_DIR}/${f})
    endif()
endforeach()
# nanosvg (zlib): draws the tool strip's SVG icons
set(NANOSVG_DIR ${CMAKE_SOURCE_DIR}/external/nanosvg)
foreach(f nanosvg.h nanosvgrast.h)
    if(NOT EXISTS ${NANOSVG_DIR}/${f})
        file(DOWNLOAD https://raw.githubusercontent.com/memononen/nanosvg/master/src/${f} ${NANOSVG_DIR}/${f})
    endif()
endforeach()
set(ORT_DIR ${CMAKE_SOURCE_DIR}/external/onnxruntime)
if(NOT EXISTS ${ORT_DIR}/onnxruntime_c_api.h)
    file(DOWNLOAD https://raw.githubusercontent.com/microsoft/onnxruntime/v1.20.1/include/onnxruntime/core/session/onnxruntime_c_api.h ${ORT_DIR}/onnxruntime_c_api.h)
endif()

if(WIN32 AND NOT SDL2_DIR AND EXISTS ${CMAKE_SOURCE_DIR}/external/SDL2-2.30.9/cmake)
    set(SDL2_DIR ${CMAKE_SOURCE_DIR}/external/SDL2-2.30.9/cmake)
endif()
find_package(SDL2 REQUIRED)
find_package(OpenGL REQUIRED)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL2::SDL2 OpenGL::GL)

set(SOURCES src/main.cpp src/app.cpp src/crop.cpp src/merge_align.cpp src/merge_blend.cpp src/merge_hdr.cpp src/merge_stack.cpp src/psd.cpp src/psd_blocks.cpp src/psd_import.cpp src/psd_export.cpp src/tiff_codec.cpp src/exr_codec.cpp src/hdr_codec.cpp src/pnm_codec.cpp src/tga_pcx_codec.cpp src/dds_codec.cpp src/qoi_codec.cpp src/doc.cpp src/ops.cpp src/brush_engine.cpp src/tools_parity.cpp src/quicksel.cpp src/magnetic.cpp src/inpaint.cpp src/shape.cpp src/text.cpp src/spell.cpp src/stylewarp.cpp src/blend.cpp src/adjust.cpp src/refine.cpp src/fx.cpp src/fx2.cpp src/filters.cpp src/filter_blur.cpp src/filter_blur_gallery.cpp src/filter_distort.cpp src/filter_noise.cpp src/filter_pixelate.cpp src/filter_render.cpp src/filter_sharpen.cpp src/filter_stylize.cpp src/filter_video.cpp src/filter_other.cpp src/filter_cutout.cpp src/filter_gallery.cpp src/filter_liquify.cpp src/filter_lens_geo.cpp src/filter_camera_raw.cpp src/menu_file.cpp src/menu_edit.cpp src/menu_image.cpp src/menu_layer.cpp src/menu_type.cpp src/menu_select.cpp src/menu_view.cpp src/panels_window.cpp src/segment.cpp src/style.cpp src/changeling.cpp src/bathos.cpp src/mimicplug.cpp src/inoculantplug.cpp src/atelier.cpp src/splash.cpp src/toolbar.cpp src/layerfx.cpp src/stylepresets.cpp src/contours.cpp src/vector_trace.cpp src/lutfile.cpp src/icc_lut.cpp tests/group_tests.cpp tests/crop_tests.cpp tests/merge_tests.cpp tests/psd_tests.cpp tests/codec_tests.cpp tests/filter_tests.cpp tests/menu_tests.cpp tests/artboard_tests.cpp tests/tools_tests.cpp tests/icc_lut_tests.cpp tests/spell_tests.cpp tests/brush_tests.cpp)
if(WIN32)
    list(APPEND SOURCES src/app.rc)
endif()
add_executable(Chimera WIN32 ${SOURCES})
target_include_directories(Chimera PRIVATE ${STB_DIR} ${ORT_DIR} ${NANOSVG_DIR} src)
target_link_libraries(Chimera PRIVATE imgui)
target_compile_definitions(Chimera PRIVATE LT_VERSION="${PROJECT_VERSION}")
if(TARGET SDL2::SDL2main)
    target_link_libraries(Chimera PRIVATE SDL2::SDL2main)
endif()
if(MSVC)
    target_compile_options(Chimera PRIVATE /W3 /utf-8 /O2 /fp:fast /D_CRT_SECURE_NO_WARNINGS)
else()
    target_link_libraries(Chimera PRIVATE dl)
endif()

# assets next to the exe; SDL2 and ONNX Runtime's DLLs too
add_custom_command(TARGET Chimera POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:Chimera>/assets)
if(WIN32)
    add_custom_command(TARGET Chimera POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:Chimera>)
    if(EXISTS ${ORT_DIR}/onnxruntime.dll)
        add_custom_command(TARGET Chimera POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ORT_DIR}/onnxruntime.dll $<TARGET_FILE_DIR:Chimera>)
    endif()
endif()

# a timing check of the operations (not shipped)
add_executable(ltbench src/bench.cpp src/doc.cpp src/psd.cpp src/psd_blocks.cpp src/psd_import.cpp src/psd_export.cpp src/tiff_codec.cpp src/exr_codec.cpp src/hdr_codec.cpp src/pnm_codec.cpp src/tga_pcx_codec.cpp src/dds_codec.cpp src/qoi_codec.cpp src/layerfx.cpp src/lutfile.cpp src/icc_lut.cpp src/ops.cpp src/blend.cpp src/adjust.cpp src/refine.cpp src/fx.cpp src/fx2.cpp src/inpaint.cpp src/shape.cpp src/text.cpp src/stylewarp.cpp)
target_include_directories(ltbench PRIVATE ${STB_DIR} src)
if(MSVC)
    target_compile_options(ltbench PRIVATE /utf-8 /O2 /fp:fast /D_CRT_SECURE_NO_WARNINGS)
endif()

# tests: content-aware fill on its own (tools/inpainttest.cpp)
add_executable(inpainttest tools/inpainttest.cpp src/inpaint.cpp)
target_include_directories(inpainttest PRIVATE ${STB_DIR} src)
if(MSVC)
    target_compile_options(inpainttest PRIVATE /utf-8 /O2 /fp:fast /D_CRT_SECURE_NO_WARNINGS)
endif()
