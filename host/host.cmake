# The shared PC host (docs/FRAMEWORK.md). A profile builds its game with
#
#   psprecomp_add_game(
#       TARGET     CodedArmsNative             # executable name (= adapter exe_name())
#       PROFILE_DIR ${CMAKE_CURRENT_SOURCE_DIR}
#       SOURCES    host/codedarms_adapter.cpp ...   # the game's own files
#       LIBRARIES  codedarms_generated               # its generated code
#       INCLUDES   <extra include dirs>
#       RE_DIR     <folder with symbols.txt and out/functions.tsv>
#       INI        config/CodedArmsNative.ini)
#
# Everything else (PSP HLE, GE renderer, DX12, window, audio, Lua, mod SDK)
# comes from host/ and is the same for every game.

set(PSPRECOMP_HOST_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(PSPRECOMP_REPO_DIR "${CMAKE_CURRENT_LIST_DIR}/..")
set(PSPRECOMP_FFMPEG_DIR "${PSPRECOMP_REPO_DIR}/profiles/vcs/third_party/ffmpeg")

set(PSPRECOMP_HOST_SOURCES
    # platform: window, presentation, audio out, config, timing
    platform/main.cpp
    platform/display_window.cpp
    platform/dx12_presenter.cpp
    platform/audio_output.cpp
    platform/vcs_config.cpp
    platform/vcs_bootstrap_paths.cpp
    platform/vcs_runtime_log.cpp
    platform/vcs_fps_overlay.cpp
    platform/vcs_camera_input.cpp
    platform/framebuffer_capture.cpp
    platform/precise_sleep.cpp
    platform/safe_file.cpp     # saves: written beside the old one, then in its place
    platform/utf8_paths.rc     # folders with any letters
    # psp: the PSP's OS (HLE), GPU (GE) and media
    psp/vcs_profile.cpp
    psp/ge_renderer.cpp
    psp/ge_gpu_backend_dx12.cpp
    psp/vcs_hdr_post_dx12_stub.cpp
    psp/vcs_media_decoder.cpp
    psp/vcs_native_fast_paths.cpp
    psp/guest_profiler.cpp
    psp/guest_symbols.cpp
    psp/psp_hle_extra.cpp      # PSP imports beyond the upstream HLE (any game)
    # psp/legacy_vcs: GTA Vice City Stories features the host was forked
    # with; installed only for that game's addresses, kept until removed.
    psp/legacy_vcs/vcs_vehicle_input.cpp
    psp/legacy_vcs/vcs_project2dfx.cpp
    psp/legacy_vcs/vcs_project2dfx_lights.cpp
    psp/legacy_vcs/vcs_draw_distance_patch.cpp
    # lua: Lua host, console, menus, Lua API
    lua/console.cpp
    lua/console_lua.cpp
    lua/console_commands.cpp   # command engine + game-neutral commands
    lua/lua_mod_api.cpp
    lua/lua_media_api.cpp
    lua/lua_ui.cpp
    # mod: the mod SDK
    mod/mod_assets.cpp
    mod/mod_anim.cpp
    mod/mod_retarget.cpp
    mod/mod_audio.cpp
    mod/mod_collision.cpp
    mod/mod_hooks.cpp
    mod/mod_sky.cpp
    mod/mod_game_font.cpp
    mod/importers/mod_dao.cpp
    mod/importers/mod_dao_audio.cpp
    # the game adapter registry
    game_adapter.cpp
    # nav: navigation over a game's collision (test autopilots)
    nav/nav_grid.cpp
)
list(TRANSFORM PSPRECOMP_HOST_SOURCES PREPEND "${PSPRECOMP_HOST_DIR}/")

# -DPSPRECOMP_HOST_LINE_TABLES=ON: line tables (DWARF, no change to the code
# generated) in the host, so a profile's host samples map to source lines
# (PSPRECOMP_GUEST_PROFILE writes them; llvm-symbolizer --inlines reads them).
option(PSPRECOMP_HOST_LINE_TABLES "Host line tables for profiling" OFF)
if(PSPRECOMP_HOST_LINE_TABLES AND NOT MSVC)
    set_source_files_properties(${PSPRECOMP_HOST_SOURCES} PROPERTIES COMPILE_OPTIONS "-gline-tables-only")
endif()

set(PSPRECOMP_HOST_INCLUDES
    "${PSPRECOMP_HOST_DIR}"
    "${PSPRECOMP_HOST_DIR}/platform"
    "${PSPRECOMP_HOST_DIR}/psp"
    "${PSPRECOMP_HOST_DIR}/psp/legacy_vcs"
    "${PSPRECOMP_HOST_DIR}/lua"
    "${PSPRECOMP_HOST_DIR}/mod"
    "${PSPRECOMP_HOST_DIR}/mod/importers"
    "${PSPRECOMP_HOST_DIR}/test"
    "${PSPRECOMP_FFMPEG_DIR}/include")

# Lua 5.5 (third_party/lua, unmodified), built as C++ so a Lua error unwinds
# the host's bindings like any C++ exception. One library for every game.
if(NOT TARGET psprecomp_lua)
    file(GLOB PSPRECOMP_LUA_SOURCES "${PSPRECOMP_REPO_DIR}/third_party/lua/src/*.c")
    add_library(psprecomp_lua STATIC ${PSPRECOMP_LUA_SOURCES})
    set_source_files_properties(${PSPRECOMP_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
    target_include_directories(psprecomp_lua PUBLIC "${PSPRECOMP_REPO_DIR}/third_party/lua/src")
    if(NOT MSVC)
        target_compile_options(psprecomp_lua PRIVATE -x c++ -w)
    endif()
endif()

function(psprecomp_add_game)
    cmake_parse_arguments(GAME "" "TARGET;PROFILE_DIR;RE_DIR;INI" "SOURCES;LIBRARIES;INCLUDES" ${ARGN})
    if(NOT GAME_TARGET OR NOT GAME_PROFILE_DIR)
        message(FATAL_ERROR "psprecomp_add_game needs TARGET and PROFILE_DIR")
    endif()
    add_executable(${GAME_TARGET} ${PSPRECOMP_HOST_SOURCES} ${GAME_SOURCES})
    if(PSPRECOMP_BUILD_TESTS AND PSPRECOMP_BUILD_PROFILE_TESTS AND NOT CMAKE_CROSSCOMPILING)
        # Use the profile's actual linked HLE, without booting the game.
        set_property(SOURCE "${PSPRECOMP_HOST_DIR}/platform/main.cpp" APPEND
            PROPERTY COMPILE_DEFINITIONS PSPRECOMP_HOST_SELF_TESTS=1)
        add_test(NAME host_psp COMMAND ${GAME_TARGET} --host-self-test)
        set_tests_properties(host_psp PROPERTIES TIMEOUT 60
            ENVIRONMENT "PSPRECOMP_WINDOW=0;PSPRECOMP_HOST_INPUT=0;PSPRECOMP_AUDIO=0;PSPRECOMP_GE_ASYNC=0")
    endif()
    target_include_directories(${GAME_TARGET} PRIVATE
        "${GAME_PROFILE_DIR}/host" ${GAME_INCLUDES} ${PSPRECOMP_HOST_INCLUDES})
    target_link_libraries(${GAME_TARGET} PRIVATE ${GAME_LIBRARIES} psprecomp_lua ${CMAKE_DL_LIBS})
    psprecomp_enable_host_avx(${GAME_TARGET})
    # Where the game's re/, lua/ and mods/ live in the source tree (the
    # adapter's profile_source_dir() and the symbol loader fall back to them).
    target_compile_definitions(${GAME_TARGET} PRIVATE
        "PSPRECOMP_PROFILE_SOURCE_DIR=\"${GAME_PROFILE_DIR}\""
        "PSPRECOMP_RE_SOURCE_DIR=\"${GAME_RE_DIR}\"")
    if(WIN32)
        foreach(lib avcodec avformat avutil swresample swscale)
            target_link_libraries(${GAME_TARGET} PRIVATE "${PSPRECOMP_FFMPEG_DIR}/lib/${lib}.lib")
        endforeach()
        target_link_libraries(${GAME_TARGET} PRIVATE winmm msacm32 d3d12 dxgi d3dcompiler dxguid gdi32)
        if(MSVC)
            target_link_options(${GAME_TARGET} PRIVATE /STACK:67108864)
        else()
            # -static: bundle the C++ runtime so the executable needs no
            # toolchain DLLs (FFmpeg and system DLLs stay dynamic).
            target_link_options(${GAME_TARGET} PRIVATE -Wl,--stack,67108864 -static)
        endif()
        add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
            # (only what differs, so that a build can link while a copied game runs)
            COMMAND ${CMAKE_COMMAND} -E $<IF:$<VERSION_GREATER_EQUAL:${CMAKE_VERSION},3.26>,copy_directory_if_different,copy_directory>
                "${PSPRECOMP_FFMPEG_DIR}/bin" "$<TARGET_FILE_DIR:${GAME_TARGET}>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${PSPRECOMP_FFMPEG_DIR}/COPYING.LGPLv2.1"
                "$<TARGET_FILE_DIR:${GAME_TARGET}>/COPYING.LGPLv2.1")
    endif()
    if(GAME_INI)
        add_custom_command(TARGET ${GAME_TARGET} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${GAME_PROFILE_DIR}/${GAME_INI}"
                "$<TARGET_FILE_DIR:${GAME_TARGET}>/${GAME_TARGET}.ini")
    endif()
endfunction()
