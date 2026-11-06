# Coded Arms (USA, ULUS-10019) profile.
#
# Expects profiles/codedarms/generated/ to hold the AOT corpus produced from the
# user's own BOOT.BIN:
#   psp_recomp game/BOOT.BIN --auto generated 0x08804000
#
# For now this builds the corpus plus a link check that registers every
# generated unit with the runtime. There is no HLE, renderer or game loop yet.

set(CODEDARMS_PROFILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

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
