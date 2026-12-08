# Coded Arms (USA, ULUS-10019) profile.
#
# Expects profiles/codedarms/generated/ to hold the AOT corpus produced from the
# user's own BOOT.BIN:
#   psp_recomp game/BOOT.BIN --auto generated 0x08804000
#
# The host (HLE, GE renderer, DX12 backend, audio, input) is forked from the VCS
# profile; GTA-specific guest hooks are not installed. FFmpeg is shared with the
# VCS profile's bundled copy rather than duplicated.

set(CODEDARMS_PROFILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(CODEDARMS_FFMPEG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../vcs/third_party/ffmpeg")

file(GLOB CODEDARMS_GENERATED CONFIGURE_DEPENDS "${CODEDARMS_PROFILE_DIR}/generated/*.cpp")
if(NOT CODEDARMS_GENERATED)
    message(FATAL_ERROR "profiles/codedarms/generated is empty; run psp_recomp --auto first")
endif()

if(MSVC)
    set_source_files_properties(${CODEDARMS_GENERATED} PROPERTIES COMPILE_OPTIONS
        "/O${PSPRECOMP_GENERATED_OPT_LEVEL};/bigobj")
else()
    set_source_files_properties(${CODEDARMS_GENERATED} PROPERTIES COMPILE_OPTIONS
        "-O${PSPRECOMP_GENERATED_OPT_LEVEL};-g0")
endif()

add_library(codedarms_generated STATIC ${CODEDARMS_GENERATED})
target_include_directories(codedarms_generated PRIVATE "${CODEDARMS_PROFILE_DIR}/generated")
target_link_libraries(codedarms_generated PUBLIC psprecomp_core)

add_executable(codedarms_link_check host/link_check.cpp)
target_link_libraries(codedarms_link_check PRIVATE codedarms_generated)

set(CODEDARMS_HOST_SOURCES
    host/codedarms_hle.cpp
    host/guest_symbols.cpp
    host/console.cpp
    host/codedarms_console.cpp
    host/console_lua.cpp
    host/lua_mod_api.cpp
    host/lua_media_api.cpp
    host/lua_ui.cpp
    host/mod_game_font.cpp
    host/mod_retarget.cpp
    host/mod_anim.cpp
    host/mod_dao.cpp
    host/mod_dao_audio.cpp
    host/mod_sky.cpp
    host/mod_collision.cpp
    host/mod_collision_hooks.cpp
    host/game_tweaks.cpp
    host/mod_assets.cpp
    host/mod_audio.cpp
    host/mod_hooks.cpp
    host/guest_profiler.cpp
    host/precise_sleep.cpp
    host/vcs_bootstrap_paths.cpp
    host/vcs_profile.cpp
    host/vcs_native_fast_paths.cpp
    host/framebuffer_capture.cpp
    host/display_window.cpp
    host/audio_output.cpp
    host/vcs_config.cpp
    host/vcs_camera_input.cpp
    host/vcs_vehicle_input.cpp
    host/vcs_fps_overlay.cpp
    host/vcs_media_decoder.cpp
    host/vcs_project2dfx.cpp
    host/vcs_project2dfx_lights.cpp
    host/vcs_draw_distance_patch.cpp
    host/vcs_runtime_log.cpp
    host/vcs_hdr_post_dx12_stub.cpp
    host/ge_renderer.cpp
    host/ge_gpu_backend_dx12.cpp
    host/dx12_presenter.cpp
)

# Lua 5.5 for the console's scripting (third_party/lua, unmodified). Built as
# C++ so a Lua error unwinds the host's bindings like any C++ exception.
file(GLOB CODEDARMS_LUA_SOURCES "${CODEDARMS_PROFILE_DIR}/third_party/lua/src/*.c")
add_library(codedarms_lua STATIC ${CODEDARMS_LUA_SOURCES})
set_source_files_properties(${CODEDARMS_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
target_include_directories(codedarms_lua PUBLIC "${CODEDARMS_PROFILE_DIR}/third_party/lua/src")
if(NOT MSVC)
    target_compile_options(codedarms_lua PRIVATE -x c++ -w)
endif()

add_executable(CodedArmsNative host/main.cpp ${CODEDARMS_HOST_SOURCES})
target_include_directories(CodedArmsNative PRIVATE
    "${CODEDARMS_PROFILE_DIR}/host"
    "${CODEDARMS_FFMPEG_DIR}/include")
target_link_libraries(CodedArmsNative PRIVATE codedarms_generated codedarms_lua ${CMAKE_DL_LIBS})
psprecomp_enable_host_avx(CodedArmsNative)
# Guest symbol names for diagnostics (re/symbols.txt + re/out/functions.tsv).
set_source_files_properties(host/guest_symbols.cpp PROPERTIES COMPILE_DEFINITIONS
    "CODEDARMS_RE_SOURCE_DIR=\"${CODEDARMS_PROFILE_DIR}/re\"")
# Scripts fall back to the profile's lua/ folder in the source tree.
set_source_files_properties(host/console_lua.cpp PROPERTIES COMPILE_DEFINITIONS
    "CODEDARMS_LUA_SOURCE_DIR=\"${CODEDARMS_PROFILE_DIR}/lua\";CODEDARMS_MODS_SOURCE_DIR=\"${CODEDARMS_PROFILE_DIR}/mods\"")
if(WIN32)
    foreach(CODEDARMS_FFMPEG_LIB avcodec avformat avutil swresample swscale)
        target_link_libraries(CodedArmsNative PRIVATE
            "${CODEDARMS_FFMPEG_DIR}/lib/${CODEDARMS_FFMPEG_LIB}.lib")
    endforeach()
    target_link_libraries(CodedArmsNative PRIVATE winmm msacm32 d3d12 dxgi d3dcompiler dxguid)
    if(MSVC)
        target_link_options(CodedArmsNative PRIVATE /STACK:67108864)
    else()
        # -static: bundle the C++ runtime so the executable needs no toolchain
        # DLLs (FFmpeg and system DLLs stay dynamic through their import libs).
        target_link_options(CodedArmsNative PRIVATE -Wl,--stack,67108864 -static)
    endif()
    add_custom_command(TARGET CodedArmsNative POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CODEDARMS_FFMPEG_DIR}/bin" "$<TARGET_FILE_DIR:CodedArmsNative>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CODEDARMS_FFMPEG_DIR}/COPYING.LGPLv2.1"
            "$<TARGET_FILE_DIR:CodedArmsNative>/COPYING.LGPLv2.1")
endif()
add_custom_command(TARGET CodedArmsNative POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CODEDARMS_PROFILE_DIR}/config/CodedArmsNative.ini"
        "$<TARGET_FILE_DIR:CodedArmsNative>/CodedArmsNative.ini")
