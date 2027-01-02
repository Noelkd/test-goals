cmake_minimum_required(VERSION 3.21)
project(test_goals VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(TEST_GOALS_BUILD_GAME "Build the raylib game client" ON)
option(TEST_GOALS_BUILD_TESTS "Build the test suite" ON)
# On its own (Linux only) this gives a window that behaves like the phone, to try things out: see android/README.md.
option(TEST_GOALS_MOBILE "Touch controls, lighter graphics and OpenGL ES 3, as on Android" ${ANDROID})

find_package(Threads REQUIRED)

add_library(goalsim STATIC
  src/core/xml.cpp
  src/core/util.cpp
  src/core/thread_pool.cpp
  src/sim/goal.cpp
  src/sim/jobs.cpp
  src/sim/needs.cpp
  src/sim/economy.cpp
  src/sim/farming.cpp
  src/sim/teams.cpp
  src/sim/goods.cpp
  src/sim/belongings.cpp
  src/sim/livestock.cpp
  src/sim/stables.cpp
  src/sim/arms.cpp
  src/sim/clothes.cpp
  src/sim/candles.cpp
  src/sim/hearths.cpp
  src/sim/contracts.cpp
  src/sim/leases.cpp
  src/sim/apprentices.cpp
  src/sim/elders.cpp
  src/sim/sales.cpp
  src/sim/dairy.cpp
  src/sim/debts.cpp
  src/sim/grudges.cpp
  src/sim/harbour.cpp
  src/sim/goldfields.cpp
  src/sim/minds.cpp
  src/sim/mines.cpp
  src/sim/hoards.cpp
  src/sim/woodland.cpp
  src/sim/hunting.cpp
  src/sim/fishing.cpp
  src/sim/foraging.cpp
  src/sim/outfitters.cpp
  src/sim/rustlers.cpp
  src/sim/tables.cpp
  src/sim/theft.cpp
  src/sim/expeditions.cpp
  src/sim/workspots.cpp
  src/sim/shows.cpp
  src/sim/taverns.cpp
  src/sim/habit.cpp
  src/sim/dialogue.cpp
  src/sim/diplomacy.cpp
  src/gpu/thinker.cpp
  src/world/world.cpp
  src/world/worldgen.cpp
  src/world/town.cpp
  src/world/landforms.cpp
  src/world/signs.cpp
  src/world/signposts.cpp
  src/world/roomlamps.cpp
  src/world/sightline.cpp
  src/world/caves.cpp
  src/world/climbs.cpp
  src/world/lodes.cpp
  src/sim/sim.cpp
  src/sim/family.cpp
  src/sim/bloodlines.cpp
  src/sim/nobility.cpp
  src/sim/planning.cpp
  src/sim/remedies.cpp
  src/sim/pets.cpp
  src/sim/feud.cpp
  src/combat/duel.cpp
  src/combat/skirmish.cpp
  src/wild/wildlife.cpp
  src/wild/birds.cpp
  src/wild/town_animals.cpp
  src/wild/herds.cpp
  src/myth/realm.cpp
  src/myth/bodies.cpp
  src/myth/parley.cpp
  src/sim/crowd.cpp
  src/sim/children.cpp
  src/audio/sounds.cpp
  src/audio/mixer.cpp
  src/audio/soundscape.cpp
  src/audio/recordings.cpp
)
target_include_directories(goalsim PUBLIC src)
target_link_libraries(goalsim PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
  target_compile_definitions(goalsim PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
  target_compile_options(goalsim PRIVATE /W3 /utf-8)
  target_compile_definitions(goalsim PUBLIC _SILENCE_ALL_CXX20_DEPRECATION_WARNINGS)
else()
  target_compile_options(goalsim PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# Headless world generator + simulation runner
if(NOT ANDROID)
  add_executable(test_goals_sim src/sim_main.cpp)
  target_link_libraries(test_goals_sim PRIVATE goalsim)
  add_executable(pageant src/pageant_main.cpp)
  target_link_libraries(pageant PRIVATE goalsim winmm)
endif()

if(TEST_GOALS_BUILD_TESTS)
  enable_testing()
  add_executable(test_goals_tests tests/test_main.cpp)
  target_link_libraries(test_goals_tests PRIVATE goalsim)
  # One CTest entry per TEST(name), so `ctest -j` runs them side by side. The slowest start first.
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS tests/test_main.cpp)
  file(STRINGS tests/test_main.cpp test_lines REGEX "^TEST\\([a-z0-9_]+\\)")
  foreach(line IN LISTS test_lines)
    string(REGEX REPLACE "^TEST\\(([a-z0-9_]+)\\).*" "\\1" name "${line}")
    add_test(NAME ${name} COMMAND test_goals_tests ${CMAKE_SOURCE_DIR}/assets =${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 600)
  endforeach()
  # CI runs each long-* label on a machine of its own, and everything without one on another.
  set_tests_properties(economy_sustainability PROPERTIES COST 100 LABELS long-1)
  set_tests_properties(villagers_change_trades the_farming_year_goes_round PROPERTIES COST 60 LABELS long-2)
  set_tests_properties(tools_wear_out_and_are_replaced seed_corn_is_kept_and_sown PROPERTIES COST 30 LABELS long-2)
  set_tests_properties(coins_hold_steady_over_a_year PROPERTIES COST 60 LABELS long-2)
  set_tests_properties(herds_through_the_year fishers_go_out_in_boats PROPERTIES COST 60 LABELS long-3)
  set_tests_properties(battles_and_prisoners commoners_rise_to_free_seats the_player_becomes_a_lord the_crown_speaks_for_all_humans
    noble_houses_are_families prices_follow_want_and_plenty myth_villagers_and_woods_survive underworld PROPERTIES COST 30 LABELS long-3)
  set_tests_properties(myth_trade_only_in_peace hides_soak_in_the_pits vellum_needs_calves no_beasts_no_meat
    farmers_work_their_fields the_player_marries candles_last_through_the_weeks milkmen_walk_their_rounds towns_strike_the_earth_for_gold gold_makes_only_the_coin_that_is_struck bandits_come_for_the_gold gold_caravans_buy_their_tools poor_gear_catches_less PROPERTIES COST 30)
endif()

if(TEST_GOALS_BUILD_GAME)
  include(FetchContent)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(SUPPORT_CUSTOM_FRAME_CONTROL OFF CACHE BOOL "" FORCE)
  if(TEST_GOALS_MOBILE)
    set(OPENGL_VERSION "ES 3.0" CACHE STRING "" FORCE)
    if(ANDROID)
      set(PLATFORM "Android" CACHE STRING "" FORCE)
      set(RAYLIB_PATCH PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/android/patch_raylib.cmake)
    endif()
  endif()
  FetchContent_Declare(raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
    ${RAYLIB_PATCH}
  )
  FetchContent_MakeAvailable(raylib)
  if(ANDROID)
    target_compile_definitions(raylib PRIVATE glDrawBuffersEXT=glDrawBuffers)  # part of ES 3 itself; the old name is in no library
  endif()

  set(GAME_SOURCES
    src/game/main.cpp
    src/game/app.cpp
    src/game/combat_view.cpp
    src/game/talk.cpp
    src/game/family_view.cpp
    src/game/court_view.cpp
    src/game/planning_view.cpp
    src/game/papers_view.cpp
    src/game/items_view.cpp
    src/game/sound_view.cpp
    src/game/render.cpp
    src/game/sprites.cpp
    src/game/sign_art.cpp
    src/game/lettering.cpp
    src/game/notices.cpp
    src/game/lighting.cpp
    src/game/shade.cpp src/game/smooth.cpp
    src/game/figure.cpp
    src/game/held.cpp
    src/game/wares.cpp
    src/game/foliage.cpp
    src/game/beast.cpp
    src/game/creature.cpp
    src/game/bird.cpp
    src/game/wild_view.cpp
    src/game/pet_view.cpp
    src/game/myth_view.cpp
    src/game/fishing_view.cpp
    src/game/camp_view.cpp
    src/game/gold_view.cpp
    src/game/horse_view.cpp
    src/game/places.cpp
    src/game/cave_view.cpp
    src/game/lamps.cpp
    src/game/ui.cpp
  )
  if(ANDROID)
    add_library(test_goals SHARED ${GAME_SOURCES})  # an app is a library that Android loads
  else()
    add_executable(test_goals ${GAME_SOURCES})
  endif()
  target_link_libraries(test_goals PRIVATE goalsim raylib)
  target_include_directories(test_goals PRIVATE src/game)
  if(TEST_GOALS_MOBILE)
    target_sources(test_goals PRIVATE src/mobile/screen.cpp src/mobile/touch.cpp src/mobile/assets.cpp)
    target_compile_definitions(test_goals PRIVATE TEST_GOALS_MOBILE)
    # Sends the calls to raylib that differ on a phone to src/mobile; see there.
    target_compile_options(test_goals PRIVATE "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/mobile/remap.h")
    set_source_files_properties(src/mobile/screen.cpp src/mobile/touch.cpp src/mobile/assets.cpp PROPERTIES COMPILE_DEFINITIONS MOBILE_REAL_RAYLIB)
    if(ANDROID)
      target_include_directories(test_goals PRIVATE ${ANDROID_NDK}/sources/android/native_app_glue)
      target_link_libraries(test_goals PRIVATE GLESv3 EGL OpenSLES android log)
      target_link_options(test_goals PRIVATE -u ANativeActivity_onCreate -Wl,-z,max-page-size=16384)
    else()
      target_link_libraries(test_goals PRIVATE GLESv2)
    endif()
  endif()
  if(NOT MSVC)
    target_compile_options(test_goals PRIVATE -Wall -Wextra -Wno-unused-parameter)
  endif()
endif()
