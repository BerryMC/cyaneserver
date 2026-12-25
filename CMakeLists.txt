cmake_minimum_required(VERSION 3.25)
project(cyaneserver LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  message(FATAL_ERROR "CyaneServer requires Clang, got ${CMAKE_CXX_COMPILER_ID}")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerFlags)
include(Dependencies)

# 构建加速：ccache 作为编译器前端缓存；链接优先用 lld（比 BFD ld 快数倍）
if(NOT CMAKE_CXX_COMPILER_LAUNCHER AND NOT DEFINED ENV{CYANE_NO_CCACHE})
  find_program(CYANE_CCACHE NAMES ccache)
  if(CYANE_CCACHE)
    set(CMAKE_CXX_COMPILER_LAUNCHER "${CYANE_CCACHE}" CACHE STRING "Compiler launcher" FORCE)
  endif()
endif()

option(CYANE_FAST_LINK "Use lld when available" ON)
if(CYANE_FAST_LINK)
  find_program(CYANE_LLD NAMES ld.lld lld)
  if(CYANE_LLD)
    add_link_options(-fuse-ld=lld)
  endif()
endif()

option(CYANE_BUILD_TESTS "Build unit tests" ON)
# 开发/测试期临时关闭 LTO（-flto 会显著拖慢编译与链接）；发布构建时改回 ON
option(CYANE_LTO "Enable thin LTO" OFF)
option(CYANE_SANITIZE "Enable ASan+UBSan" OFF)
option(CYANE_WERROR "Treat warnings as errors" OFF)
option(CYANE_PCH "Use precompiled headers for heavy shared headers" ON)

add_library(cyane_flags INTERFACE)
target_compile_options(cyane_flags INTERFACE ${CYANE_WARNINGS} ${CYANE_OPT_FLAGS})
target_compile_definitions(cyane_flags INTERFACE ${CYANE_DEFINES})

if(CYANE_LTO)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(cyane_flags INTERFACE -flto)
    target_link_options(cyane_flags INTERFACE -flto)
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(cyane_flags INTERFACE -flto=auto)
    target_link_options(cyane_flags INTERFACE -flto=auto)
  endif()
endif()

if(CYANE_SANITIZE)
  target_compile_options(cyane_flags INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(cyane_flags INTERFACE -fsanitize=address,undefined)
endif()

# 代码生成：data/registry.toml -> generated/cyane/generated/registry_meta.hpp
set(CYANE_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(CYANE_REGISTRY_HEADER "${CYANE_GENERATED_DIR}/cyane/generated/registry_meta.hpp")

add_executable(gen_registry tools/gen_registry/main.cpp)
target_link_libraries(gen_registry PRIVATE cyane::core)
target_include_directories(gen_registry PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")

add_custom_command(
  OUTPUT "${CYANE_REGISTRY_HEADER}"
  COMMAND gen_registry
          --data "${CMAKE_CURRENT_SOURCE_DIR}/data/registry.toml"
          --out "${CYANE_REGISTRY_HEADER}"
  DEPENDS gen_registry "${CMAKE_CURRENT_SOURCE_DIR}/data/registry.toml"
  COMMENT "Generating registry metadata"
  VERBATIM
)

add_library(cyane_core
  src/core/log.cpp
  src/core/config.cpp
  src/core/thread_pool.cpp
  src/core/uuid.cpp
)
target_include_directories(cyane_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cyane_core PUBLIC cyane_flags cyane::deps)
add_library(cyane::core ALIAS cyane_core)

add_library(cyane_crypto
  src/crypto/cipher.cpp
  src/crypto/digest.cpp
  src/crypto/rsa.cpp
)
target_include_directories(cyane_crypto PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cyane_crypto PUBLIC cyane::core cyane::deps)
add_library(cyane::crypto ALIAS cyane_crypto)

add_library(cyane_proto
  src/proto/frame.cpp
)
target_include_directories(cyane_proto PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cyane_proto PUBLIC cyane::core)
add_library(cyane::proto ALIAS cyane_proto)

add_library(cyane_world
  src/world/nbt.cpp
  src/world/region.cpp
  src/world/anvil.cpp
  src/world/world.cpp
  src/world/level_dat.cpp
  src/world/save_handler.cpp
  src/world/save_format.cpp
  src/world/light_tables.cpp
  src/world/world_lighting.cpp
  src/world/redstone_runtime.cpp
)
target_include_directories(cyane_world PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cyane_world PUBLIC cyane::core cyane::proto)
add_library(cyane::world ALIAS cyane_world)

add_library(cyane_net
  src/net/connection.cpp
  src/net/connection_login.cpp
  src/net/connection_play.cpp
  src/net/connection_world.cpp
  src/net/connection_inventory.cpp
  src/net/connection_combat.cpp
  src/net/connection_drops.cpp
  src/net/connection_container.cpp
  src/net/connection_furnace.cpp
  src/net/connection_anvil.cpp
  src/net/connection_brewing.cpp
  src/net/connection_effect.cpp
  src/net/connection_enchant.cpp
  src/net/connection_table.cpp
  src/net/connection_mobs.cpp
  src/net/connection_persistence.cpp
  src/net/connection_experience.cpp
  src/net/connection_recipe_book.cpp
  src/net/recipe_placement.cpp
  src/net/connection_recipe_place.cpp
  src/net/connection_advancement.cpp
  src/net/connection_commands.cpp
  src/net/mob_manager.cpp
  src/net/block_ticks.cpp
  src/net/projectile_manager.cpp
  src/net/xp_orb.cpp
  src/net/net_service.cpp
  src/net/session_service.cpp
)
target_include_directories(cyane_net PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(cyane_net PUBLIC cyane::crypto cyane::proto cyane::world)
add_library(cyane::net ALIAS cyane_net)
if(CYANE_PCH AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  target_precompile_headers(cyane_net PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include/cyane/net/connection.hpp")
endif()

add_library(cyane_game
  src/game/command.cpp
  src/game/scoreboard.cpp
  src/game/command_tab.cpp
  src/game/server.cpp
  src/game/status.cpp
  src/game/op_manager.cpp
  src/game/player_data.cpp
  src/game/world_persistence.cpp
  src/item/crafting.cpp

  "${CYANE_REGISTRY_HEADER}"
)
target_include_directories(cyane_game PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CYANE_GENERATED_DIR}"
)
target_link_libraries(cyane_game PUBLIC cyane::net)
add_library(cyane::game ALIAS cyane_game)
if(CYANE_PCH AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  target_precompile_headers(cyane_game PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include/cyane/game/server.hpp")
endif()

add_executable(cyane src/main.cpp)
target_link_libraries(cyane PRIVATE cyane::game)
set_target_properties(cyane PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

add_custom_target(cyane_codegen DEPENDS "${CYANE_REGISTRY_HEADER}")



if(CYANE_BUILD_TESTS)
  enable_testing()
  add_executable(cyane_tests
    tests/test_main.cpp
    tests/test_mpmc_queue.cpp
    tests/test_inline_function.cpp
    tests/test_config.cpp
    tests/test_log.cpp
    tests/test_time.cpp
    tests/test_crypto.cpp
    tests/test_generated.cpp
  tests/test_server.cpp
  tests/test_bytes.cpp
  tests/test_packets.cpp
  tests/test_slot_click.cpp
    tests/test_frame.cpp
    tests/test_json.cpp
    tests/test_status.cpp
    tests/test_status_ping.cpp
    tests/test_item.cpp
    tests/test_crafting.cpp
    tests/test_recipe_placement.cpp
    tests/test_furnace.cpp
    tests/test_nbt.cpp
    tests/test_anvil.cpp
    tests/test_player_data.cpp
    tests/test_save_handler.cpp
    tests/test_gen_village.cpp
    tests/test_gen_woodland_mansion.cpp
    tests/test_gen_stronghold.cpp
    tests/test_gen_portal_shape.cpp
    tests/test_gen_portal_travel.cpp
    tests/test_hell_terrain.cpp
    tests/test_end_terrain.cpp
    tests/test_structure_select.cpp
    tests/test_gen_mineshaft.cpp
    tests/test_gen_nether_fortress.cpp
    tests/test_gen_end_city.cpp
    tests/test_gen_desert_pyramid.cpp
    tests/test_gen_swamp_hut.cpp
    tests/test_gen_jungle_temple.cpp
    tests/test_advancement.cpp
    tests/test_game_rule_effects.cpp
    tests/test_redstone.cpp
    tests/test_redstone_runtime.cpp
    tests/test_light.cpp
    tests/test_world_lighting.cpp
    tests/test_world.cpp
    tests/test_dragon.cpp
    tests/test_enchant.cpp
    tests/test_scoreboard.cpp
    tests/test_command_wiring.cpp
    tests/test_durability.cpp
    tests/test_spawner.cpp
    tests/test_potion.cpp
    tests/test_item_nbt.cpp
    tests/test_loot.cpp
    tests/test_mobs.cpp
  )
  target_include_directories(cyane_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
  target_link_libraries(cyane_tests PRIVATE cyane::game)
  if(CYANE_PCH AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_precompile_headers(cyane_tests PRIVATE
      <algorithm>
      <array>
      <atomic>
      <chrono>
      <cstdint>
      <cstdio>
      <cstdlib>
      <cstring>
      <deque>
      <filesystem>
      <format>
      <functional>
      <limits>
      <map>
      <memory>
      <mutex>
      <optional>
      <random>
      <set>
      <span>
      <string>
      <string_view>
      <thread>
      <unordered_map>
      <unordered_set>
      <utility>
      <vector>
      "${CMAKE_CURRENT_SOURCE_DIR}/include/cyane/core/bytes.hpp"
      "${CMAKE_CURRENT_SOURCE_DIR}/include/cyane/core/error.hpp"
      "${CMAKE_CURRENT_SOURCE_DIR}/include/cyane/item/item_stack.hpp"
      "${CMAKE_CURRENT_SOURCE_DIR}/include/cyane/world/blocks.hpp"
      "${CMAKE_CURRENT_SOURCE_DIR}/include/cyane/world/nbt.hpp"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_framework.hpp"
    )
  endif()
  # 测试既要在构建目录里跑（CI/常规开发），也要在任意树外目录里跑：注入 fixture 绝对路径
  target_compile_definitions(cyane_tests PRIVATE
    CYANE_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/"
  )
  configure_file(
    tests/fixtures/vanilla_player_oracle.dat
    "${CMAKE_CURRENT_BINARY_DIR}/vanilla_player_oracle.dat"
    COPYONLY
  )
  # 测试运行目录固定为源码根：测试与内嵌服务器按相对路径读取 assets/、data/。
  # 这样 `ctest --test-dir build` 与 `./build/cyane_tests` 行为一致。
  add_test(NAME cyane_tests COMMAND cyane_tests)
  set_tests_properties(cyane_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

message(STATUS "")
message(STATUS "CyaneServer ${CMAKE_BUILD_TYPE} | clang ${CMAKE_CXX_COMPILER_VERSION} | C++23")
message(STATUS "  LTO: ${CYANE_LTO}  sanitize: ${CYANE_SANITIZE}  tests: ${CYANE_BUILD_TESTS}")
message(STATUS "  launcher: ${CMAKE_CXX_COMPILER_LAUNCHER}  fast_link(lld): ${CYANE_LLD}")
message(STATUS "  deps: ${CYANE_ZLIB_IMPL} | openssl=${CYANE_HAVE_OPENSSL} liburing=${CYANE_HAVE_LIBURING}")
message(STATUS "")
