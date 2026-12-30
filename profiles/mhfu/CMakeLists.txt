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
# The host is the shared one in host/ (docs/FRAMEWORK.md); this profile adds
# the game adapter, the overlay manager and MHFU's own HLE.

include("${CMAKE_CURRENT_SOURCE_DIR}/../../host/host.cmake")

set(MHFU_PROFILE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(MHFU_GENERATED_DIR "C:/dev/mhfu/generated" CACHE PATH "psp_recomp output for MHFU (main/, ovl/<name>/, overlay_table.inc)")
set(MHFU_RE_DIR "C:/dev/mhfu/re" CACHE PATH "MHFU RE database (symbols.txt, out/functions.tsv) for diagnostics")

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
set(PSPRECOMP_TEST_CORPUS mhfu_generated_main PARENT_SCOPE)
add_library(mhfu_generated_ovl STATIC ${MHFU_GENERATED_OVL})
target_link_libraries(mhfu_generated_ovl PUBLIC psprecomp_core)

add_executable(mhfu_link_check host/link_check.cpp host/mhfu_overlays.cpp)
target_include_directories(mhfu_link_check PRIVATE "${MHFU_PROFILE_DIR}/host" "${MHFU_GENERATED_DIR}")
target_link_libraries(mhfu_link_check PRIVATE mhfu_generated_main mhfu_generated_ovl)

psprecomp_add_game(
    TARGET MHFUNative
    PROFILE_DIR "${MHFU_PROFILE_DIR}"
    SOURCES
        host/mhfu_adapter.cpp    # the game adapter
        host/mhfu_overlays.cpp   # swaps overlay code registrations
        host/mhfu_hle.cpp        # imports only MHFU needs so far
        host/mhfu_font.cpp       # sceLibFont from Windows GDI
        mods/modern_controls/mhfu_camera.cpp     # mouse camera
        mods/modern_controls/mhfu_controls.cpp   # modern keyboard, mouse and gamepad layout
        mods/modern_controls/mhfu_item_bar.cpp   # the item bar from the keys: steps and quick items
        mods/modern_controls/mhfu_item_bar_rules.cpp # its rules, without the game
        mods/modern_controls/mhfu_camera_walls.cpp # the hunt camera before a wall, without the game
        mods/modern_controls/mhfu_key_caps.cpp   # the player's keys where the game shows a PSP button
        mods/modern_controls/mhfu_key_caps_rules.cpp # how they look, without the game
        mods/modern_controls/mhfu_model_viewer.cpp # the shops' model, turned with the mouse
        mods/modern_controls/mhfu_menu_mouse.cpp # the pointer in the game's own lists
        mods/modern_controls/mhfu_menu_mouse_rules.cpp # its rules, without the game
        mods/living_world/mhfu_world.cpp      # Living World mode (regions, travel)
        mods/living_world/mhfu_guild.cpp      # the village's hunters and their quests, unseen
        mods/living_world/mhfu_maps.cpp       # the hunting maps: areas, exits, camp, day and night
        mods/living_world/mhfu_talk.cpp       # what people say about their lives
        mods/living_world/mhfu_stalls.cpp     # what the lower lane's stalls sell
        mods/living_world/mhfu_market.cpp     # what the hunters bring home and sell
        mods/living_world/mhfu_pack.cpp       # what they had to leave in the field
        mods/living_world/mhfu_pack_host.cpp  # the same, lying there for the player to find
        mods/living_world/mhfu_asks.cpp       # what they ask the player for
        mods/living_world/mhfu_asks_host.cpp  # the same, a card on the Elder's list
        mods/living_world/mhfu_errand.cpp     # what the lane's keepers ask the player for
        mods/living_world/mhfu_lighting.cpp       # colours and shadows by place, over the 3D scene
        mods/living_world/mhfu_lighting_rules.cpp # which place has which, without the game
        mods/living_world/mhfu_shelf.cpp      # their goods in the game's own shop list
        mods/living_world/mhfu_guild_host.cpp # the same, run by the game's clock and saved
        mods/living_world/mhfu_slot_file.cpp  # one world per save slot: the files
        mods/living_world/mhfu_slots.cpp      # which character is loaded or saved, and when
        mods/living_world/mhfu_guild_board.cpp # their list on the Guild Hall's wall, and their names
        host/mhfu_letters.cpp    # letters for what is drawn over the picture
        host/mhfu_mods.cpp       # the mod manager: the mods' folders, their switches, the restart
        host/mhfu_mods_rules.cpp # its list and rules, without the game
        host/mhfu_mods_menu.cpp  # MODS in the Game Menu
        host/mhfu_photo.cpp      # the photo key
        host/mhfu_draw_room.cpp  # more room for the game's drawing commands
        mods/living_world/mhfu_ecology.cpp    # what changes in its regions meanwhile
        mods/living_world/mhfu_village.cpp    # Lively Pokke (villager scripts)
        mods/living_world/mhfu_fishing.cpp    # a hunter of ours with a rod
        mods/living_world/mhfu_bodies.cpp     # hunter bodies in real armour, for the village and the field
        mods/living_world/mhfu_field.cpp      # the village's hunters, met on a quest
        mods/living_world/mhfu_moves.cpp      # what they learn of the monsters' moves
        mods/living_world/mhfu_people.cpp     # room for more than 20 people in the village
        mods/living_world/mhfu_roam.cpp       # a hunting map without a quest
        mods/living_world/mhfu_roam_page.cpp  # where to, asked at the gate
        mods/living_world/mhfu_paper.cpp      # the game's quest paper, for pages of ours
        host/mhfu_stage_edit.cpp # stage editing (copies of village buildings)
        host/mhfu_ground.cpp     # new ground round the village
        mods/living_world/mhfu_lane.cpp       # the lower lane: homes on land of their own
        mods/living_world/mhfu_village_ground.cpp # where the village's own ground stops
        mods/living_world/mhfu_canteen.cpp    # the Guild Hall's dining room, south of it
        host/mhfu_map_look.cpp   # the town maps' unbuilt sides, for the free camera
        host/mhfu_farm_back.cpp # the far side of Pokke Farm, for it
        host/mhfu_house_backs.cpp # the backs of Pokke's houses, for it
    LIBRARIES mhfu_generated_main mhfu_generated_ovl windowscodecs ole32
    INCLUDES "${MHFU_GENERATED_DIR}" "${MHFU_PROFILE_DIR}/mods/living_world" "${MHFU_PROFILE_DIR}/mods/modern_controls"
    RE_DIR "${MHFU_RE_DIR}"
    INI config/MHFUNative.ini)
