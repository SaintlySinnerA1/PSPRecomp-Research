# Coded Arms (USA, ULUS-10019) profile.
#
# CODEDARMS_GENERATED_DIR (default profiles/codedarms/generated, git-ignored)
# holds the AOT corpus produced from the user's own BOOT.BIN; never commit it:
#   psp_recomp game/BOOT.BIN --auto generated 0x08804000
#
# The host (PSP HLE, GE renderer, DX12, window, audio, Lua, mod SDK) is the
# shared one in host/ (docs/FRAMEWORK.md); this profile adds the game adapter
# and the Coded Arms-only parts.

include("${CMAKE_CURRENT_SOURCE_DIR}/../../host/host.cmake")

set(CODEDARMS_PROFILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(CODEDARMS_GENERATED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/generated" CACHE PATH "psp_recomp output for Coded Arms")

file(GLOB CODEDARMS_GENERATED CONFIGURE_DEPENDS "${CODEDARMS_GENERATED_DIR}/*.cpp")
if(NOT CODEDARMS_GENERATED)
    message(FATAL_ERROR "${CODEDARMS_GENERATED_DIR} is empty; run psp_recomp --auto first")
endif()

if(MSVC)
    set_source_files_properties(${CODEDARMS_GENERATED} PROPERTIES COMPILE_OPTIONS
        "/O${PSPRECOMP_GENERATED_OPT_LEVEL};/bigobj")
else()
    set_source_files_properties(${CODEDARMS_GENERATED} PROPERTIES COMPILE_OPTIONS
        "-O${PSPRECOMP_GENERATED_OPT_LEVEL};-g0")
endif()

add_library(codedarms_generated STATIC ${CODEDARMS_GENERATED})
target_include_directories(codedarms_generated PRIVATE "${CODEDARMS_GENERATED_DIR}")
target_link_libraries(codedarms_generated PUBLIC psprecomp_core)
set(PSPRECOMP_TEST_CORPUS codedarms_generated PARENT_SCOPE)

add_executable(codedarms_link_check host/link_check.cpp)
target_link_libraries(codedarms_link_check PRIVATE codedarms_generated)

psprecomp_add_game(
    TARGET CodedArmsNative
    PROFILE_DIR "${CODEDARMS_PROFILE_DIR}"
    SOURCES
        host/codedarms_adapter.cpp     # the game adapter (+ codedarms_adapter_moved.inc)
        host/codedarms_console.cpp     # console commands on the game's own functions
        host/game_tweaks.cpp           # optional changes to the game's behaviour
        host/mod_collision_hooks.cpp   # mod collision fed to the game's collision
    LIBRARIES codedarms_generated
    RE_DIR "${CODEDARMS_PROFILE_DIR}/re"
    INI config/CodedArmsNative.ini)
