# Include from the top level so both profile runners share the local test tools.
# Full prepared images replayed in scene order against the complete corpus.
add_executable(overlay_stream "${PSPRECOMP_PROFILE_DIR}/tests/overlay_stream.cpp"
                              "${PSPRECOMP_PROFILE_DIR}/host/mhfu_overlays.cpp")
target_include_directories(overlay_stream PRIVATE "${PSPRECOMP_PROFILE_DIR}/host" "${MHFU_GENERATED_DIR}")
target_link_libraries(overlay_stream PRIVATE mhfu_generated_ovl)
add_test(NAME overlay_stream COMMAND "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/scene_differential.js"
         "$<TARGET_FILE:overlay_stream>" "${PSPRECOMP_DIFFERENTIAL_OVERLAYS}")
set_tests_properties(overlay_stream PROPERTIES TIMEOUT 60)

set(overlay_dir "${CMAKE_CURRENT_BINARY_DIR}/diff-overlays-$<CONFIG>")
set(overlay_images)
set(overlay_sources)
set(overlay_headers)
foreach(image game_task lobby_task stage066 stage139 stage210)
    list(APPEND overlay_images "${PSPRECOMP_DIFFERENTIAL_OVERLAYS}/${image}.elf")
    list(APPEND overlay_sources "${overlay_dir}/${image}/generated_unit_0000.cpp"
                                "${overlay_dir}/${image}/generated_registry.cpp")
    list(APPEND overlay_headers "${overlay_dir}/${image}/generated_units.hpp")
endforeach()
add_custom_command(
    OUTPUT ${overlay_sources} ${overlay_headers} "${overlay_dir}/program.hpp" "${overlay_dir}/subset/overlay_table.inc"
    COMMAND "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/game_differential.js"
            mhfu "${PSPRECOMP_DIFFERENTIAL_BOOT}" "$<TARGET_FILE:psp_recomp>" "${overlay_dir}"
            "${PSPRECOMP_DIFFERENTIAL_OVERLAYS}"
    DEPENDS psp_recomp tests/game_differential.js "${game_spec}" "${PSPRECOMP_PROFILE_DIR}/tests/overlays.js"
            "${PSPRECOMP_DIFFERENTIAL_BOOT}" ${overlay_images}
    VERBATIM)
add_library(overlay_diff_fixture STATIC ${overlay_sources})
target_link_libraries(overlay_diff_fixture PUBLIC psprecomp_core)
foreach(runner overlay_differential overlay_corpus)
    add_executable(${runner} tests/differential.cpp "${PSPRECOMP_PROFILE_DIR}/host/mhfu_overlays.cpp")
    add_dependencies(${runner} overlay_diff_fixture)
    target_compile_definitions(${runner} PRIVATE DIFF_GAME DIFF_OVERLAYS)
    target_include_directories(${runner} PRIVATE "${overlay_dir}" "${PSPRECOMP_PROFILE_DIR}/tests"
                               "${PSPRECOMP_PROFILE_DIR}/host")
endforeach()
target_include_directories(overlay_differential PRIVATE "${overlay_dir}/subset")
target_include_directories(overlay_corpus PRIVATE "${MHFU_GENERATED_DIR}")
target_link_libraries(overlay_differential PRIVATE overlay_diff_fixture)
target_link_libraries(overlay_corpus PRIVATE mhfu_generated_ovl)
add_dependencies(overlay_differential overlay_corpus)
set(overlay_compare "${PSPRECOMP_NODE}" "${diff_tool}" --game mhfu --overlays
                    --baseline "$<TARGET_FILE:overlay_corpus>" "$<TARGET_FILE:overlay_differential>")
add_test(NAME overlay_differential COMMAND ${overlay_compare})
set_tests_properties(overlay_differential PROPERTIES TIMEOUT 60)
add_test(NAME overlay_controls COMMAND "${PSPRECOMP_NODE}" "${PSPRECOMP_PROFILE_DIR}/tests/overlay_controls.js"
         "$<TARGET_FILE:overlay_differential>" "$<TARGET_FILE:overlay_corpus>")
set_tests_properties(overlay_controls PROPERTIES TIMEOUT 60)
if(NOT PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
    add_test(NAME overlay_differential_watched COMMAND ${overlay_compare} --watched)
    set_tests_properties(overlay_differential_watched PROPERTIES TIMEOUT 60)
endif()
