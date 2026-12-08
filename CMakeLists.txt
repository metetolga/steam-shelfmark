cmake_minimum_required(VERSION 3.20)
# The version lives in VERSION (also read by the macOS app build).
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SHELFMARK_VERSION LIMIT_COUNT 1)
# Reconfigure when VERSION changes, so --version never goes stale.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
project(steam-shelfmark VERSION ${SHELFMARK_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)
option(BUILD_TESTING "Build the tests" ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# AddressSanitizer + UndefinedBehaviorSanitizer for every target (used in CI).
option(SHELFMARK_SANITIZE "Build with -fsanitize=address,undefined" OFF)
if(SHELFMARK_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=address,undefined)
endif()

# --- Core library: no platform code except the default Steam path -----------
add_library(appinfo
  src/core/appinfo.cpp
  src/core/kv.cpp
  src/core/sha1.cpp
)
target_include_directories(appinfo
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/core
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(appinfo PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- I/O layer: Steam process check, backup + atomic replace (POSIX/macOS) ---
add_library(shelfmark_io
  src/io/file_lock.cpp
  src/io/safe_replace.cpp
  src/io/steam_library.cpp
  src/io/steam_process.cpp
)
target_link_libraries(shelfmark_io PUBLIC appinfo)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(shelfmark_io PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- Overrides: the user's saved edits (JSON) and applying them --------------
# nlohmann/json: `brew install nlohmann-json`. Linked PRIVATE so no JSON types
# leak into shelfmark/overrides.hpp.
find_package(nlohmann_json 3.11 REQUIRED)
add_library(shelfmark_overrides
  src/overrides/overrides.cpp
  src/overrides/apply.cpp
)
target_link_libraries(shelfmark_overrides
  PUBLIC  appinfo
  PRIVATE nlohmann_json::nlohmann_json
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(shelfmark_overrides PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- Session: the library API front ends use (CLI, macOS app) ---------------
add_library(shelfmark_session src/session/session.cpp)
target_link_libraries(shelfmark_session PUBLIC shelfmark_io shelfmark_overrides)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(shelfmark_session PRIVATE -Wall -Wextra -Wpedantic)
endif()

# --- CLI ---------------------------------------------------------------------
add_executable(steam-shelfmark
  src/cli/main.cpp
  src/cli/edit.cpp
)
target_link_libraries(steam-shelfmark PRIVATE shelfmark_session)
target_compile_definitions(steam-shelfmark PRIVATE SHELFMARK_VERSION="${PROJECT_VERSION}")
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(steam-shelfmark PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS steam-shelfmark RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES man/steam-shelfmark.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)

# --- Tests -------------------------------------------------------------------
if(NOT BUILD_TESTING)
  return()
endif()
enable_testing()
add_executable(appinfo_tests tests/roundtrip_test.cpp)
target_link_libraries(appinfo_tests PRIVATE shelfmark_io)
target_include_directories(appinfo_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
add_test(NAME appinfo_tests COMMAND appinfo_tests)

add_executable(overrides_tests tests/overrides_test.cpp)
target_link_libraries(overrides_tests PRIVATE shelfmark_overrides)
add_test(NAME overrides_tests COMMAND overrides_tests)

add_executable(apply_tests tests/apply_test.cpp)
target_link_libraries(apply_tests PRIVATE shelfmark_overrides)
target_include_directories(apply_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
add_test(NAME apply_tests COMMAND apply_tests)

add_executable(session_tests tests/session_test.cpp)
target_link_libraries(session_tests PRIVATE shelfmark_session)
target_include_directories(session_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
add_test(NAME session_tests COMMAND session_tests)

# End to end: the real binary on generated files, with HOME in a temp dir.
add_executable(make_fixture tests/make_fixture.cpp)
target_link_libraries(make_fixture PRIVATE appinfo)
target_include_directories(make_fixture PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
add_executable(fake_process tests/fake_process.cpp)
add_test(NAME cli_tests
  COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_test.sh $<TARGET_FILE:steam-shelfmark> $<TARGET_FILE:make_fixture>
          ${CMAKE_CURRENT_SOURCE_DIR}/man/steam-shelfmark.1 ${CMAKE_CURRENT_SOURCE_DIR}/VERSION
          $<TARGET_FILE:fake_process>)
# A hang (e.g. apply --when-steam-quits never seeing "Steam" quit) fails instead of blocking.
set_tests_properties(cli_tests PROPERTIES TIMEOUT 300)
