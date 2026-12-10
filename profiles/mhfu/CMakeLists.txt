# Monster Hunter Freedom Unite (USA, ULUS-10391 v1.01) profile.
#
# The AOT corpus is generated from the user's own disc, outside the repo
# (never commit it):
#   node profiles/mhfu/tools/extract_overlays.js <DATA.BIN> <BOOT.BIN> <overlays>
#   node profiles/mhfu/tools/prepare_recomp.js <BOOT.BIN> <overlays> <work>
#   profiles/mhfu/tools/run_codegen.sh <psp_recomp> <BOOT.BIN> <work> <generated>
# <generated>/main holds the EXEC, <generated>/ovl/<name> one corpus per code
# overlay, <generated>/overlay_table.inc the overlay index -> register table.
#
# The host (HLE, GE renderer, DX12 backend, audio, input, console, Lua mod
# layer) is forked from the Coded Arms profile.

set(MHFU_PROFILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(MHFU_GENERATED_DIR "C:/dev/mhfu/generated" CACHE PATH "psp_recomp output for MHFU (main/, ovl/<name>/, overlay_table.inc)")
set(MHFU_RE_DIR "C:/dev/mhfu/re" CACHE PATH "MHFU RE database (symbols.txt, out/functions.tsv) for diagnostics")
set(MHFU_FFMPEG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../vcs/third_party/ffmpeg")

file(GLOB MHFU_GENERATED_MAIN CONFIGURE_DEPENDS "${MHFU_GENERATED_DIR}/main/*.cpp")
file(GLOB MHFU_GENERATED_OVL CONFIGURE_DEPENDS "${MHFU_GENERATED_DIR}/ovl/*/*.cpp")
if(NOT MHFU_GENERATED_MAIN OR NOT MHFU_GENERATED_OVL OR NOT EXISTS "${MHFU_GENERATED_DIR}/overlay_table.inc")
    message(FATAL_ERROR "MHFU generated corpus missing in ${MHFU_GENERATED_DIR}; see profiles/mhfu/CMakeLists.txt")
endif()

if(MSVC)
    set(MHFU_GENERATED_OPTIONS "/O${PSPRECOMP_GENERATED_OPT_LEVEL};/bigobj")
else()
    set(MHFU_GENERATED_OPTIONS "-O${PSPRECOMP_GENERATED_OPT_LEVEL};-g0")
endif()
set_source_files_properties(${MHFU_GENERATED_MAIN} ${MHFU_GENERATED_OVL}
    PROPERTIES COMPILE_OPTIONS "${MHFU_GENERATED_OPTIONS}")

# Each unit includes "generated_units.hpp" from its own directory.
add_library(mhfu_generated_main STATIC ${MHFU_GENERATED_MAIN})
target_link_libraries(mhfu_generated_main PUBLIC psprecomp_core)
add_library(mhfu_generated_ovl STATIC ${MHFU_GENERATED_OVL})
target_link_libraries(mhfu_generated_ovl PUBLIC psprecomp_core)

add_executable(mhfu_link_check host/link_check.cpp host/mhfu_overlays.cpp)
target_include_directories(mhfu_link_check PRIVATE "${MHFU_PROFILE_DIR}/host" "${MHFU_GENERATED_DIR}")
target_link_libraries(mhfu_link_check PRIVATE mhfu_generated_main mhfu_generated_ovl)

set(MHFU_HOST_SOURCES
    host/mhfu_overlays.cpp
    host/mhfu_hle.cpp
    host/mhfu_font.cpp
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

# Lua 5.5 (third_party/lua, unmodified), built as C++ so Lua errors unwind
# the host's bindings like any C++ exception.
file(GLOB MHFU_LUA_SOURCES "${MHFU_PROFILE_DIR}/third_party/lua/src/*.c")
add_library(mhfu_lua STATIC ${MHFU_LUA_SOURCES})
set_source_files_properties(${MHFU_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
target_include_directories(mhfu_lua PUBLIC "${MHFU_PROFILE_DIR}/third_party/lua/src")
if(NOT MSVC)
    target_compile_options(mhfu_lua PRIVATE -x c++ -w)
endif()

add_executable(MHFUNative host/main.cpp ${MHFU_HOST_SOURCES})
target_include_directories(MHFUNative PRIVATE
    "${MHFU_PROFILE_DIR}/host"
    "${MHFU_GENERATED_DIR}"
    "${MHFU_FFMPEG_DIR}/include")
target_link_libraries(MHFUNative PRIVATE mhfu_generated_main mhfu_generated_ovl mhfu_lua ${CMAKE_DL_LIBS})
psprecomp_enable_host_avx(MHFUNative)
set_source_files_properties(host/guest_symbols.cpp PROPERTIES COMPILE_DEFINITIONS
    "CODEDARMS_RE_SOURCE_DIR=\"${MHFU_RE_DIR}\"")
set_source_files_properties(host/console_lua.cpp PROPERTIES COMPILE_DEFINITIONS
    "CODEDARMS_LUA_SOURCE_DIR=\"${MHFU_PROFILE_DIR}/lua\";CODEDARMS_MODS_SOURCE_DIR=\"${MHFU_PROFILE_DIR}/mods\"")
if(WIN32)
    foreach(MHFU_FFMPEG_LIB avcodec avformat avutil swresample swscale)
        target_link_libraries(MHFUNative PRIVATE "${MHFU_FFMPEG_DIR}/lib/${MHFU_FFMPEG_LIB}.lib")
    endforeach()
    target_link_libraries(MHFUNative PRIVATE winmm msacm32 d3d12 dxgi d3dcompiler dxguid gdi32)
    if(MSVC)
        target_link_options(MHFUNative PRIVATE /STACK:67108864)
    else()
        target_link_options(MHFUNative PRIVATE -Wl,--stack,67108864 -static)
    endif()
    add_custom_command(TARGET MHFUNative POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${MHFU_FFMPEG_DIR}/bin" "$<TARGET_FILE_DIR:MHFUNative>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MHFU_FFMPEG_DIR}/COPYING.LGPLv2.1"
            "$<TARGET_FILE_DIR:MHFUNative>/COPYING.LGPLv2.1")
endif()
add_custom_command(TARGET MHFUNative POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${MHFU_PROFILE_DIR}/config/MHFUNative.ini"
        "$<TARGET_FILE_DIR:MHFUNative>/MHFUNative.ini")
