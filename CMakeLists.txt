cmake_minimum_required(VERSION 3.20)
project(PSPRecomp VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(PSPRECOMP_BUILD_TESTS "Build reusable PSPRecomp tests" ON)
option(PSPRECOMP_BUILD_PROFILE_TESTS "Build tests supplied by the selected profile" ON)
set(PSPRECOMP_PROFILE "" CACHE STRING "Profile to build from profiles/<name>; empty builds only the framework")

set(PSPRECOMP_GENERATED_OPT_LEVEL "2" CACHE STRING
    "Optimization level for generated AOT units (0, 1, 2 or 3)")
set_property(CACHE PSPRECOMP_GENERATED_OPT_LEVEL PROPERTY STRINGS 0 1 2 3)
if(NOT PSPRECOMP_GENERATED_OPT_LEVEL MATCHES "^[0-3]$")
    message(FATAL_ERROR "PSPRECOMP_GENERATED_OPT_LEVEL must be 0, 1, 2 or 3")
endif()

option(PSPRECOMP_LTO "Enable link-time/whole-program optimization" OFF)
option(PSPRECOMP_NATIVE_AVX2 "Use AVX2 code generation for optimized MSVC builds" OFF)
option(PSPRECOMP_HOST_AVX "Use AVX for host-side scalar floor/ceil hot paths on MSVC" ON)
option(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH
    "Remove per-store write-watch branch from production AOT fast memory" OFF)
option(PSPRECOMP_AOT_PRODUCTION_FASTPATHS
    "Compile out AOT chain diagnostic/counter branches for production builds" OFF)
set(PSPRECOMP_MSVC_CGTHREADS "0" CACHE STRING
    "MSVC LTCG code-generation threads (0 = compiler default)")
if(NOT PSPRECOMP_MSVC_CGTHREADS MATCHES "^[0-9]+$")
    message(FATAL_ERROR "PSPRECOMP_MSVC_CGTHREADS must be a non-negative integer")
endif()

# Bare /MP lets cl.exe spawn one front-end per logical core, and MSBuild /m
# multiplies that by the number of projects it builds in parallel.  On the VCS
# profile each generated AOT unit costs well over a gigabyte at /Ox /Ob3, so the
# unbounded product exhausts physical memory.  Cap the per-cl.exe degree here and
# let the build scripts pick a memory-aware value.
set(PSPRECOMP_MSVC_MP_JOBS "0" CACHE STRING
    "Max cl.exe front-ends (0 = logical-core default, 1 = disable /MP)")
if(NOT PSPRECOMP_MSVC_MP_JOBS MATCHES "^[0-9]+$")
    message(FATAL_ERROR "PSPRECOMP_MSVC_MP_JOBS must be a non-negative integer")
endif()
if(PSPRECOMP_MSVC_MP_JOBS STREQUAL "0")
    set(PSPRECOMP_MSVC_MP_FLAG "/MP")
elseif(PSPRECOMP_MSVC_MP_JOBS STREQUAL "1")
    # Omitting /MP is materially different from /MP1: the latter still creates
    # and communicates with a child compiler process and can fail with D8040.
    set(PSPRECOMP_MSVC_MP_FLAG "")
else()
    set(PSPRECOMP_MSVC_MP_FLAG "/MP${PSPRECOMP_MSVC_MP_JOBS}")
endif()

if(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
    add_compile_definitions(PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH=1)
endif()
if(PSPRECOMP_AOT_PRODUCTION_FASTPATHS)
    add_compile_definitions(PSPRECOMP_AOT_PRODUCTION_FASTPATHS=1)
endif()
if(MSVC AND PSPRECOMP_NATIVE_AVX2)
    add_compile_options($<$<CONFIG:Release>:/arch:AVX2>
                        $<$<CONFIG:RelWithDebInfo>:/arch:AVX2>)
endif()

if(PSPRECOMP_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT PSPRECOMP_LTO_SUPPORTED OUTPUT PSPRECOMP_LTO_REASON)
    if(PSPRECOMP_LTO_SUPPORTED)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
    else()
        message(WARNING "Whole-program optimization unavailable: ${PSPRECOMP_LTO_REASON}")
    endif()
endif()

add_library(psprecomp_core STATIC
    src/decoder.cpp
    src/deflate.cpp
    src/elf32.cpp
    src/guest_memory.cpp
    src/nid_registry.cpp
    src/program_analysis.cpp
    src/runtime.cpp
    src/sha256.cpp
)
target_include_directories(psprecomp_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(psprecomp_core PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:_CRT_SECURE_NO_WARNINGS>)
if(MSVC)
    target_compile_options(psprecomp_core PRIVATE /W4 /permissive- /EHsc ${PSPRECOMP_MSVC_MP_FLAG}
        $<$<CONFIG:Release>:/Ob3> $<$<CONFIG:RelWithDebInfo>:/Ob3>)
else()
    target_compile_options(psprecomp_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

add_executable(psp_audit_image tools/audit_image.cpp)
target_link_libraries(psp_audit_image PRIVATE psprecomp_core)

add_executable(psp_analyze tools/analyzer_main.cpp)
target_link_libraries(psp_analyze PRIVATE psprecomp_core)

add_executable(psp_recomp tools/codegen_main.cpp)
target_link_libraries(psp_recomp PRIVATE psprecomp_core)

add_executable(dump_function tools/dump_function.cpp)
target_link_libraries(dump_function PRIVATE psprecomp_core)

function(psprecomp_enable_host_avx target)
    # /arch:AVX appears after the directory-wide /arch:AVX2 option in MSVC's
    # command line and therefore silently downgrades the whole target. AVX2
    # already includes the AVX scalar instructions this compatibility switch
    # was introduced for, so do not emit the weaker override in an AVX2 build.
    if(PSPRECOMP_HOST_AVX AND MSVC AND NOT PSPRECOMP_NATIVE_AVX2)
        target_compile_options(${target} PRIVATE /arch:AVX)
    endif()
endfunction()

if(PSPRECOMP_BUILD_TESTS)
    enable_testing()
    add_executable(psprecomp_tests tests/test_main.cpp)
    target_link_libraries(psprecomp_tests PRIVATE psprecomp_core)
    add_dependencies(psprecomp_tests psp_recomp)
    target_compile_definitions(psprecomp_tests PRIVATE
        PSPRECOMP_CODEGEN_PATH="$<TARGET_FILE:psp_recomp>")
    add_test(NAME psprecomp_tests COMMAND psprecomp_tests)

    # Platform-neutral host tests need no profile, game assets, display or Node.
    function(psprecomp_host_test name)
        add_executable(host_${name} tests/host_${name}.cpp ${ARGN})
        target_include_directories(host_${name} PRIVATE host include)
        add_test(NAME host_${name} COMMAND host_${name})
    endfunction()
    psprecomp_host_test(adapter host/game_adapter.cpp)
    psprecomp_host_test(navigation host/nav/nav_grid.cpp)
    psprecomp_host_test(collision host/mod/mod_collision.cpp)
    psprecomp_host_test(transforms)
    psprecomp_host_test(mod_heap)
    psprecomp_host_test(atrac_timeline)
    # A profile's own logic that needs neither its game nor the runtime.
    add_executable(mhfu_ecology profiles/mhfu/tests/ecology_test.cpp profiles/mhfu/mods/living_world/mhfu_ecology.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_ecology PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_ecology COMMAND mhfu_ecology)
    add_executable(mhfu_guild profiles/mhfu/tests/guild_test.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_guild PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_guild COMMAND mhfu_guild)
    add_executable(mhfu_wild profiles/mhfu/tests/wild_test.cpp profiles/mhfu/mods/living_world/mhfu_ecology.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_wild PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_wild COMMAND mhfu_wild)
    add_executable(mhfu_market profiles/mhfu/tests/market_test.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_market PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_market COMMAND mhfu_market)
    add_executable(mhfu_purse profiles/mhfu/tests/purse_test.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_purse PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_purse COMMAND mhfu_purse)
    add_executable(mhfu_prices profiles/mhfu/tests/prices_test.cpp profiles/mhfu/mods/living_world/mhfu_stalls.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_prices PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_prices COMMAND mhfu_prices)
    add_executable(mhfu_pack profiles/mhfu/tests/pack_test.cpp profiles/mhfu/mods/living_world/mhfu_talk.cpp profiles/mhfu/mods/living_world/mhfu_stalls.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_pack PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_pack COMMAND mhfu_pack)
    add_executable(mhfu_asks profiles/mhfu/tests/asks_test.cpp profiles/mhfu/mods/living_world/mhfu_talk.cpp profiles/mhfu/mods/living_world/mhfu_stalls.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_asks PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_asks COMMAND mhfu_asks)
    add_executable(mhfu_errand profiles/mhfu/tests/errand_test.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_talk.cpp profiles/mhfu/mods/living_world/mhfu_stalls.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_errand PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_errand COMMAND mhfu_errand)
    add_executable(mhfu_lighting profiles/mhfu/tests/lighting_test.cpp profiles/mhfu/mods/living_world/mhfu_lighting_rules.cpp)
    target_include_directories(mhfu_lighting PRIVATE profiles/mhfu/mods/living_world)
    add_test(NAME mhfu_lighting COMMAND mhfu_lighting)
    add_executable(mhfu_moves profiles/mhfu/tests/moves_test.cpp profiles/mhfu/mods/living_world/mhfu_moves.cpp)
    target_include_directories(mhfu_moves PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_moves COMMAND mhfu_moves)
    add_executable(mhfu_talk profiles/mhfu/tests/talk_test.cpp profiles/mhfu/mods/living_world/mhfu_talk.cpp profiles/mhfu/mods/living_world/mhfu_stalls.cpp profiles/mhfu/mods/living_world/mhfu_guild.cpp profiles/mhfu/mods/living_world/mhfu_market.cpp profiles/mhfu/mods/living_world/mhfu_pack.cpp profiles/mhfu/mods/living_world/mhfu_asks.cpp profiles/mhfu/mods/living_world/mhfu_errand.cpp profiles/mhfu/mods/living_world/mhfu_maps.cpp)
    target_include_directories(mhfu_talk PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_talk COMMAND mhfu_talk)
    add_executable(mhfu_item_bar profiles/mhfu/tests/item_bar_test.cpp profiles/mhfu/mods/modern_controls/mhfu_item_bar_rules.cpp)
    target_include_directories(mhfu_item_bar PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_item_bar COMMAND mhfu_item_bar)
    add_executable(mhfu_camera_walls profiles/mhfu/tests/camera_walls_test.cpp profiles/mhfu/mods/modern_controls/mhfu_camera_walls.cpp)
    target_include_directories(mhfu_camera_walls PRIVATE profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_camera_walls COMMAND mhfu_camera_walls)
    add_executable(mhfu_menu_mouse profiles/mhfu/tests/menu_mouse_test.cpp profiles/mhfu/mods/modern_controls/mhfu_menu_mouse_rules.cpp)
    target_include_directories(mhfu_menu_mouse PRIVATE profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_menu_mouse COMMAND mhfu_menu_mouse)
    add_executable(mhfu_key_caps profiles/mhfu/tests/key_caps_test.cpp profiles/mhfu/mods/modern_controls/mhfu_key_caps_rules.cpp)
    target_include_directories(mhfu_key_caps PRIVATE profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_key_caps COMMAND mhfu_key_caps)
    add_executable(mhfu_slot_file profiles/mhfu/tests/slot_file_test.cpp profiles/mhfu/mods/living_world/mhfu_slot_file.cpp host/platform/safe_file.cpp)
    target_include_directories(mhfu_slot_file PRIVATE profiles/mhfu/mods/living_world host/platform)
    add_test(NAME mhfu_slot_file COMMAND mhfu_slot_file)
    add_executable(safe_file tests/safe_file.cpp host/platform/safe_file.cpp)
    target_include_directories(safe_file PRIVATE host/platform)
    add_test(NAME safe_file COMMAND safe_file)
    add_executable(ge_join tests/ge_join.cpp)
    target_include_directories(ge_join PRIVATE host/psp tests)
    add_test(NAME ge_join COMMAND ge_join)
    add_executable(mhfu_canteen_wall profiles/mhfu/tests/canteen_test.cpp)
    target_include_directories(mhfu_canteen_wall PRIVATE profiles/mhfu/mods/living_world)
    add_test(NAME mhfu_canteen_wall COMMAND mhfu_canteen_wall)
    add_executable(mhfu_mods profiles/mhfu/tests/mods_test.cpp profiles/mhfu/host/mhfu_mods_rules.cpp)
    target_include_directories(mhfu_mods PRIVATE profiles/mhfu/host profiles/mhfu/mods/living_world profiles/mhfu/mods/modern_controls)
    add_test(NAME mhfu_mods COMMAND mhfu_mods)

    if(WIN32 AND NOT CMAKE_CROSSCOMPILING)
        option(PSPRECOMP_TEST_GE "Build the offscreen software and DX12 texture tests" OFF)
        if(PSPRECOMP_TEST_GE)
            add_executable(texture_reuse tests/texture_reuse.cpp tests/dx12_skin.cpp
                host/psp/ge_renderer.cpp host/psp/ge_gpu_backend_dx12.cpp)
            target_compile_definitions(texture_reuse PRIVATE PSPRECOMP_GE_TEXTURE_TEST=1)
            target_include_directories(texture_reuse PRIVATE
                host host/platform host/psp host/psp/legacy_vcs host/mod)
            target_link_libraries(texture_reuse PRIVATE psprecomp_core d3d12 dxgi d3dcompiler dxguid gdi32)
            add_test(NAME texture_t8 COMMAND texture_reuse --t8)
            add_test(NAME texture_t8_serial COMMAND texture_reuse --t8)
            set_tests_properties(texture_t8 PROPERTIES ENVIRONMENT "PSPRECOMP_GE_PARALLEL_TEXTURE_DECODE=1")
            set_tests_properties(texture_t8_serial PROPERTIES ENVIRONMENT "PSPRECOMP_GE_PARALLEL_TEXTURE_DECODE=0")
            add_test(NAME texture_software COMMAND texture_reuse)
            add_test(NAME texture_dx12 COMMAND texture_reuse --dx12)
            add_test(NAME skin_dx12 COMMAND texture_reuse --skin)
            add_test(NAME skin_dx12_indexed COMMAND texture_reuse --skin --indexed)
            add_test(NAME skin_dx12_off COMMAND texture_reuse --skin-off)
            set_tests_properties(skin_dx12 PROPERTIES ENVIRONMENT
                "PSPRECOMP_DX12_CLEAR_DISPLAY=1;PSPRECOMP_DX12_NATIVE_INDEXED_DRAW=0")
            set_tests_properties(skin_dx12_indexed PROPERTIES ENVIRONMENT
                "PSPRECOMP_DX12_CLEAR_DISPLAY=1;PSPRECOMP_DX12_NATIVE_INDEXED_DRAW=1;PSPRECOMP_DX12_SKIN_REUSE=1")
            set_tests_properties(skin_dx12_off PROPERTIES ENVIRONMENT
                "PSPRECOMP_DX12_CLEAR_DISPLAY=1;PSPRECOMP_DX12_NATIVE_INDEXED_DRAW=0;PSPRECOMP_DX12_SKIN_REUSE=0")
            add_test(NAME texture_dx12_reserve COMMAND texture_reuse --reserve)
            add_test(NAME texture_dx12_reserve_off COMMAND texture_reuse --no-reserve)
            add_test(NAME texture_dx12_committed COMMAND texture_reuse --no-reserve)
            set_tests_properties(texture_dx12_reserve PROPERTIES
                ENVIRONMENT "PSPRECOMP_DX12_TEXTURE_HEAPS=1;PSPRECOMP_DX12_TEXTURE_RESERVE=1")
            set_tests_properties(texture_dx12_reserve_off PROPERTIES
                ENVIRONMENT "PSPRECOMP_DX12_TEXTURE_HEAPS=1;PSPRECOMP_DX12_TEXTURE_RESERVE=0")
            set_tests_properties(texture_dx12_committed PROPERTIES
                ENVIRONMENT "PSPRECOMP_DX12_TEXTURE_HEAPS=0;PSPRECOMP_DX12_TEXTURE_RESERVE=1")
        endif()
    endif()
    find_program(PSPRECOMP_PWSH NAMES pwsh powershell)
    if(PSPRECOMP_PWSH)
        # Windows by default runs no script files; this allows local ones, for this process only.
        add_test(NAME regression_stop COMMAND "${PSPRECOMP_PWSH}" -NoProfile -NonInteractive
            -ExecutionPolicy RemoteSigned -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/regression_stop.ps1")
    endif()
    find_program(PSPRECOMP_NODE node)
    if(PSPRECOMP_NODE)
        if(NOT CMAKE_CROSSCOMPILING)
            # Compile and execute the generated instructions, including register aliases.
            set(products_dir "${CMAKE_CURRENT_BINARY_DIR}/products-$<CONFIG>")
            add_custom_command(OUTPUT "${products_dir}/products.cpp"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${products_dir}"
                COMMAND "${CMAKE_COMMAND}" -E chdir "${products_dir}"
                        "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/vfpu_products.js"
                COMMAND psp_recomp "${products_dir}/products.elf" "${products_dir}/products.csv"
                        "${products_dir}/products.cpp"
                DEPENDS psp_recomp tests/vfpu_products.js
                VERBATIM)
            add_executable(vfpu_products tests/vfpu_products.cpp "${products_dir}/products.cpp")
            target_link_libraries(vfpu_products PRIVATE psprecomp_core)
            add_test(NAME vfpu_products COMMAND vfpu_products)

            set(madd_dir "${CMAKE_CURRENT_BINARY_DIR}/madd-$<CONFIG>")
            add_custom_command(OUTPUT "${madd_dir}/madd.cpp" "${madd_dir}/madd_vectors.inc"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${madd_dir}"
                COMMAND "${CMAKE_COMMAND}" -E chdir "${madd_dir}"
                        "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/madd.js"
                COMMAND psp_recomp "${madd_dir}/madd.elf" "${madd_dir}/madd.csv" "${madd_dir}/madd.cpp"
                DEPENDS psp_recomp tests/madd.js
                VERBATIM)
            add_executable(madd tests/madd.cpp "${madd_dir}/madd.cpp" "${madd_dir}/madd_vectors.inc")
            target_include_directories(madd PRIVATE "${madd_dir}")
            target_link_libraries(madd PRIVATE psprecomp_core)
            add_test(NAME madd COMMAND madd)

            # Exercise normal AOT dispatch within and across generated units.
            set(branch_dir "${CMAKE_CURRENT_BINARY_DIR}/branches-$<CONFIG>")
            set(branch_sources "${branch_dir}/generated_unit_0000.cpp"
                               "${branch_dir}/generated_unit_0001.cpp"
                               "${branch_dir}/generated_registry.cpp")
            add_custom_command(OUTPUT ${branch_sources} "${branch_dir}/generated_units.hpp"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${branch_dir}"
                COMMAND "${CMAKE_COMMAND}" -E chdir "${branch_dir}"
                        "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/branches.js"
                COMMAND psp_recomp "${branch_dir}/branches.elf" --auto "${branch_dir}" 0x08804000 256
                        --prefix branches --seeds "${branch_dir}/branches.seeds"
                DEPENDS psp_recomp tests/branches.js
                VERBATIM)
            add_executable(branches tests/branches.cpp ${branch_sources})
            target_link_libraries(branches PRIVATE psprecomp_core)
            add_test(NAME branches COMMAND "${CMAKE_COMMAND}" -E env
                --unset=PSPRECOMP_WATCH_WRITE "$<TARGET_FILE:branches>")
            set_tests_properties(branches PROPERTIES TIMEOUT 30)
            if(NOT PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
                add_test(NAME branches_watched COMMAND branches --watched)
                set_tests_properties(branches_watched PROPERTIES TIMEOUT 30 ENVIRONMENT
                    "PSPRECOMP_WATCH_WRITE=0x04000000;PSPRECOMP_WATCH_WRITE_SIZE=0x05000000")
            endif()

            # Feed identical architectural states to generated functions and a JS reference.
            set(diff_dir "${CMAKE_CURRENT_BINARY_DIR}/differential-$<CONFIG>")
            set(diff_sources "${diff_dir}/generated_unit_0000.cpp"
                             "${diff_dir}/generated_unit_0001.cpp"
                             "${diff_dir}/generated_registry.cpp")
            add_custom_command(OUTPUT ${diff_sources} "${diff_dir}/generated_units.hpp" "${diff_dir}/program.hpp"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${diff_dir}"
                COMMAND "${CMAKE_COMMAND}" -E chdir "${diff_dir}"
                        "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/differential_cases.js"
                COMMAND psp_recomp "${diff_dir}/diff.elf" --auto "${diff_dir}" 0x08804000 256
                        --prefix diff --seeds "${diff_dir}/diff.seeds"
                DEPENDS psp_recomp tests/differential_cases.js
                VERBATIM)
            add_executable(differential tests/differential.cpp ${diff_sources} "${diff_dir}/program.hpp")
            target_include_directories(differential PRIVATE "${diff_dir}")
            target_link_libraries(differential PRIVATE psprecomp_core)
            set(diff_tool "${CMAKE_CURRENT_SOURCE_DIR}/tools/test/differential.js")
            add_test(NAME differential COMMAND "${PSPRECOMP_NODE}" "${diff_tool}" "$<TARGET_FILE:differential>")
            add_test(NAME differential_controls COMMAND "${PSPRECOMP_NODE}"
                     "${CMAKE_CURRENT_SOURCE_DIR}/tests/differential.js" "$<TARGET_FILE:differential>")
            set_tests_properties(differential differential_controls PROPERTIES TIMEOUT 60)
            if(NOT PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
                add_test(NAME differential_watched COMMAND "${PSPRECOMP_NODE}" "${diff_tool}"
                         --watched "$<TARGET_FILE:differential>")
                set_tests_properties(differential_watched PROPERTIES TIMEOUT 60)
            endif()

            # Exercise actual prefixed overlay registrations at a shared load address.
            set(overlay_dir "${CMAKE_CURRENT_BINARY_DIR}/overlay-test-$<CONFIG>")
            set(overlay_sources)
            foreach(image alpha beta)
                list(APPEND overlay_sources "${overlay_dir}/${image}/generated_unit_0000.cpp"
                                            "${overlay_dir}/${image}/generated_registry.cpp")
            endforeach()
            add_custom_command(OUTPUT ${overlay_sources} "${overlay_dir}/alpha.elf" "${overlay_dir}/beta.elf"
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${overlay_dir}"
                COMMAND "${CMAKE_COMMAND}" -E chdir "${overlay_dir}"
                        "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/overlay_identity.js"
                        "$<TARGET_FILE:psp_recomp>"
                DEPENDS psp_recomp tests/overlay_identity.js
                VERBATIM)
            add_executable(overlay_identity tests/overlay_identity.cpp ${overlay_sources})
            target_link_libraries(overlay_identity PRIVATE psprecomp_core)
            add_test(NAME overlay_identity COMMAND overlay_identity WORKING_DIRECTORY "${overlay_dir}")
            add_test(NAME overlay_overlap COMMAND overlay_identity --overlap WORKING_DIRECTORY "${overlay_dir}")
        endif()
        add_test(NAME game_reference COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/game_reference.js")
        add_test(NAME function_map COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/function_map.js")
        add_test(NAME live_landmarks COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/profiles/mhfu/tests/live_landmarks.js")
        add_test(NAME stage_usage COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/profiles/mhfu/tests/stage_usage.js")
        add_test(NAME world_navigation COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/profiles/mhfu/tests/world_navigation.js")
        add_test(NAME navigation_report COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/profiles/mhfu/tests/navigation_report.js")
        add_test(NAME camera_report COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/profiles/mhfu/tests/camera_report.js")
        add_test(NAME projection_coverage COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/profiles/mhfu/tests/projection_coverage.js")
        add_test(NAME projection_routes COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/profiles/mhfu/tests/projection_routes.js")
        add_test(NAME scene_differential COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/scene_differential.js")
        add_test(NAME frame_pacing COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/frame_pacing.js")
        add_test(NAME compare_shots COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/compare_shots.js")
        add_test(NAME compatibility_audit COMMAND "${PSPRECOMP_NODE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/compatibility_audit.js" "$<TARGET_FILE:psp_audit_image>"
            "$<TARGET_FILE:psp_recomp>")
    endif()
endif()

if(NOT PSPRECOMP_PROFILE STREQUAL "")
    set(PSPRECOMP_PROFILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/profiles/${PSPRECOMP_PROFILE}")
    if(NOT EXISTS "${PSPRECOMP_PROFILE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "Unknown PSPRecomp profile: ${PSPRECOMP_PROFILE}")
    endif()
    add_subdirectory("${PSPRECOMP_PROFILE_DIR}" "profiles/${PSPRECOMP_PROFILE}")
endif()

# Opt in with the local disc image. Compile the selected functions again
# with this build's generator and compare with the profile's main corpus.
set(PSPRECOMP_DIFFERENTIAL_BOOT "" CACHE FILEPATH "Private BOOT.BIN for game differential tests")
if(PSPRECOMP_DIFFERENTIAL_BOOT)
    if(NOT PSPRECOMP_BUILD_TESTS OR NOT PSPRECOMP_NODE OR CMAKE_CROSSCOMPILING OR
       NOT PSPRECOMP_TEST_CORPUS OR NOT TARGET "${PSPRECOMP_TEST_CORPUS}")
        message(FATAL_ERROR "Game differential tests require a supported native profile build, tests and Node")
    endif()
    set(game_dir "${CMAKE_CURRENT_BINARY_DIR}/game-differential-${PSPRECOMP_PROFILE}-$<CONFIG>")
    set(game_spec "${PSPRECOMP_PROFILE_DIR}/tests/differential.js")
    add_custom_command(
        OUTPUT "${game_dir}/generated_unit_0000.cpp" "${game_dir}/generated_registry.cpp"
               "${game_dir}/generated_units.hpp" "${game_dir}/program.hpp"
        COMMAND "${PSPRECOMP_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/game_differential.js"
                "${PSPRECOMP_PROFILE}" "${PSPRECOMP_DIFFERENTIAL_BOOT}" "$<TARGET_FILE:psp_recomp>" "${game_dir}"
        DEPENDS psp_recomp tests/game_differential.js "${game_spec}" "${PSPRECOMP_DIFFERENTIAL_BOOT}"
        VERBATIM)
    add_library(game_diff_fixture STATIC "${game_dir}/generated_unit_0000.cpp" "${game_dir}/generated_registry.cpp")
    target_link_libraries(game_diff_fixture PUBLIC psprecomp_core)
    foreach(runner game_differential game_corpus)
        add_executable(${runner} tests/differential.cpp)
        add_dependencies(${runner} game_diff_fixture)
        target_include_directories(${runner} PRIVATE "${game_dir}")
        target_compile_definitions(${runner} PRIVATE DIFF_GAME)
    endforeach()
    target_link_libraries(game_differential PRIVATE game_diff_fixture)
    target_link_libraries(game_corpus PRIVATE ${PSPRECOMP_TEST_CORPUS})
    target_compile_definitions(game_corpus PRIVATE DIFF_CORPUS)
    add_dependencies(game_differential game_corpus)
    set(game_compare "${PSPRECOMP_NODE}" "${diff_tool}" --game "${PSPRECOMP_PROFILE}"
                     --baseline "$<TARGET_FILE:game_corpus>" "$<TARGET_FILE:game_differential>")
    add_test(NAME game_differential COMMAND ${game_compare})
    if(EXISTS "${PSPRECOMP_PROFILE_DIR}/tests/gameplay.js")
        add_test(NAME game_sequences COMMAND "${PSPRECOMP_NODE}" "${PSPRECOMP_PROFILE_DIR}/tests/gameplay.js"
                 "$<TARGET_FILE:game_differential>" "$<TARGET_FILE:game_corpus>")
        set_tests_properties(game_sequences PROPERTIES TIMEOUT 60)
    endif()
    set_tests_properties(game_differential PROPERTIES TIMEOUT 60)
    if(NOT PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH)
        add_test(NAME game_differential_watched COMMAND ${game_compare} --watched)
        set_tests_properties(game_differential_watched PROPERTIES TIMEOUT 60)
    endif()
endif()

set(PSPRECOMP_DIFFERENTIAL_OVERLAYS "" CACHE PATH "Private directory of prepared overlay ELF images")
if(PSPRECOMP_DIFFERENTIAL_OVERLAYS)
    if(NOT TARGET game_differential OR NOT EXISTS "${PSPRECOMP_PROFILE_DIR}/tests/overlays.cmake")
        message(FATAL_ERROR "Overlay tests require a supported game differential build and BOOT.BIN")
    endif()
    include("${PSPRECOMP_PROFILE_DIR}/tests/overlays.cmake")
endif()
