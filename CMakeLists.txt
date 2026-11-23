cmake_minimum_required(VERSION 3.14)
project(mqtt_console)

# Lets clangd (and other tooling) see the real include paths, defines, and
# standard version CMake actually used — without this, clangd falls back to
# guessing and won't find headers pulled in via FetchContent.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# set(CMAKE_CXX_CLANG_TIDY clang-tidy)
# nlohmann/Glaze removed: JSON pretty-printing is now hand-rolled in ui.cpp,
# so no JSON library dependency, and C++17 is sufficient again.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to a Release build if the user didn't pick one, so a bare
# `cmake /path/to/project` gives an optimized binary, not a debug one.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# STATIC_LINKING: fully static executable (use it on musl/Alpine).
# STATIC_PAHO:    only Paho is linked statically; libc, OpenSSL and ncurses stay
#                 dynamic. Without it a "dynamic" build would depend on
#                 libpaho-*.so files that only exist in the build directory.
option(STATIC_LINKING "Fully static executable" OFF)
option(STATIC_PAHO "Link Paho statically, system libraries dynamically" OFF)
if(STATIC_LINKING OR STATIC_PAHO)
    set(USE_STATIC_PAHO ON)
    # Static libraries end up inside a (usually position-independent) executable.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

if(STATIC_LINKING)
    message(STATUS "Building with static linking")
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
    set(PAHO_BUILD_STATIC ON CACHE BOOL "Build static libraries")
    set(CMAKE_EXE_LINKER_FLAGS "-static")  # Force static linking
else()
    message(STATUS "Building with dynamic linking")
endif()

# --- Paho MQTT C++ ---
include(FetchContent)
# Try to find Paho MQTT C++ system-wide
if(USE_STATIC_PAHO)
    message(STATUS "Forcing Paho MQTT C++ static build from source...")
    FetchContent_Declare(
        paho_mqtt_cpp
        GIT_REPOSITORY https://github.com/eclipse/paho.mqtt.cpp.git
        GIT_TAG v1.5.3
    )
    FetchContent_GetProperties(paho_mqtt_cpp)
    if(NOT paho_mqtt_cpp_POPULATED)
        FetchContent_Populate(paho_mqtt_cpp)
        execute_process(
            COMMAND git submodule init
            WORKING_DIRECTORY ${paho_mqtt_cpp_SOURCE_DIR}
        )
        execute_process(
            COMMAND git submodule update
            WORKING_DIRECTORY ${paho_mqtt_cpp_SOURCE_DIR}
        )
    endif()

    # Build Paho MQTT C++ and C statically
    set(PAHO_WITH_MQTT_C ON CACHE BOOL "Build Paho C library with C++ library")
    set(PAHO_BUILD_EXAMPLES OFF CACHE BOOL "Do not build Paho examples")
    set(PAHO_BUILD_STATIC ON CACHE BOOL "Build static libraries")
    set(PAHO_BUILD_SHARED OFF CACHE BOOL "Do not build shared libraries")
    set(PAHO_BUILD_DOCUMENTATION OFF CACHE BOOL "Do not build documentation")

    add_subdirectory(${paho_mqtt_cpp_SOURCE_DIR} ${paho_mqtt_cpp_BINARY_DIR})

    # Set variables for Paho MQTT C++
    set(PAHO_MQTT_CPP_LIBRARIES paho-mqttpp3)
    set(PAHO_MQTT_CPP_INCLUDE_DIRS ${paho_mqtt_cpp_SOURCE_DIR}/src)
else()
    find_package(PahoMqttCpp QUIET)
    if(NOT PahoMqttCpp_FOUND)
        message(
          STATUS "Paho MQTT C++ not found. Fetching and building from source."
        )
        # Fetch and build Paho MQTT C++ (which includes the C library)
        FetchContent_Declare(
            paho_mqtt_cpp
            GIT_REPOSITORY https://github.com/eclipse/paho.mqtt.cpp.git
            GIT_TAG v1.5.3
        )
        # Initialize and update submodules (required for Paho MQTT C)
        FetchContent_GetProperties(paho_mqtt_cpp)
        if(NOT paho_mqtt_cpp_POPULATED)
            FetchContent_Populate(paho_mqtt_cpp)
            execute_process(
                COMMAND git submodule init
                WORKING_DIRECTORY ${paho_mqtt_cpp_SOURCE_DIR}
            )
            execute_process(
                COMMAND git submodule update
                WORKING_DIRECTORY ${paho_mqtt_cpp_SOURCE_DIR}
            )
        endif()
        # Build Paho MQTT C++ and C
        set(
          PAHO_WITH_MQTT_C ON CACHE BOOL "Build Paho C library with C++ lib"
        )
        set(PAHO_BUILD_EXAMPLES OFF CACHE BOOL "Do not build Paho examples")
        if(STATIC_LINKING)
            set(PAHO_BUILD_STATIC ON CACHE BOOL "Build static libraries")
        endif()
        add_subdirectory(
          ${paho_mqtt_cpp_SOURCE_DIR} ${paho_mqtt_cpp_BINARY_DIR}
        )
        # Set variables for Paho MQTT C++
        set(PAHO_MQTT_CPP_LIBRARIES paho-mqttpp3)
        set(PAHO_MQTT_CPP_INCLUDE_DIRS ${paho_mqtt_cpp_SOURCE_DIR}/src)
    else()
        message(STATUS "Paho MQTT C++ found: ${PahoMqttCpp_LIBRARIES}")
    endif()
endif()

# --- ncurses ---
find_package(Curses REQUIRED)
if(NOT CURSES_FOUND)
    message(WARNING "ncurses library not found. Attempting to install...")
    set(NCURSES_PACKES
        "libncurses5-dev"
        "libncursesw5-dev"
        "libncurses++-dev"
    )

    execute_process(
      COMMAND bash -c "sudo apt update && sudo apt install -y ${NCURSES_PACKES}"
      RESULT_VARIABLE NCURSES_RESULT
    )
    if(NOT NCURSES_RESULT EQUAL 0)
        message(
          FATAL_ERROR "Failed to install ncurses lib. Please install manually."
        )
    endif()
    find_package(Curses REQUIRED)
endif()
if(STATIC_LINKING)
    # For static linking, explicitly link against static ncurses libraries
    set(CURSES_LIBRARIES ncurses tinfo)
endif()
# --- Threads ---
find_package(Threads REQUIRED)
# --- Your executable ---
add_executable(mqtt_console
    src/main.cpp
    src/ui.cpp
    src/mqtt.cpp
    src/payload_ring.cpp
    src/topic_tree.cpp
)

# Include directories for mqtt_console
target_include_directories(mqtt_console
    PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/include
    ${PAHO_MQTT_CPP_INCLUDE_DIRS}
)

# --- Version baked into the binary ---
# CI passes -DAPP_VERSION=<release tag>. For local builds fall back to
# `git describe`, then to "unknown".
set(APP_VERSION "" CACHE STRING "Version string baked into the binary")
if(NOT APP_VERSION)
    execute_process(
        COMMAND git describe --tags --always --dirty
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        OUTPUT_VARIABLE APP_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
endif()
if(NOT APP_VERSION)
    set(APP_VERSION "unknown")
endif()
message(STATUS "mqtt_console version: ${APP_VERSION}")
target_compile_definitions(mqtt_console PRIVATE APP_VERSION="${APP_VERSION}")


if(USE_STATIC_PAHO)
    target_link_libraries(mqtt_console
        PRIVATE
        paho-mqttpp3-static  # Use the static target name
        paho-mqtt3a-static   # Use the static target name for the C library
        ${CURSES_LIBRARIES}
        ssl
        crypto
        Threads::Threads
    )
else()
    target_link_libraries(mqtt_console
        PRIVATE
        ${PAHO_MQTT_CPP_LIBRARIES}
        ${CURSES_LIBRARIES}
        paho-mqttpp3
        paho-mqtt3a
        ssl
        crypto
        Threads::Threads
    )
endif()
if(STATIC_LINKING)
    # Force static linking for the final executable
    set_target_properties(mqtt_console PROPERTIES LINK_FLAGS "-static")
endif()


# Copy example/default config into the build directory
if(EXISTS "${CMAKE_SOURCE_DIR}/client_config.json")
configure_file(
  ${CMAKE_SOURCE_DIR}/client_config.json
  ${CMAKE_BINARY_DIR}/client_config.json
  COPYONLY
)
endif()

# --- Tests (Catch2) ---
enable_testing()

find_package(Catch2 3 QUIET)
if(NOT Catch2_FOUND)
    message(STATUS "Catch2 not found system-wide: Fetching via FetchContent...")
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.8.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
else()
    message(STATUS "Catch2 found system-wide")
endif()

include(Catch)
include(CTest)
include(Catch)
add_executable(unit_tests
              tests/json_test.cpp
              tests/ring_test.cpp
              src/payload_ring.cpp
              tests/shared_data_test.cpp)
target_include_directories(unit_tests PRIVATE
                          ${CMAKE_SOURCE_DIR}/src
                          ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(unit_tests PRIVATE
                      Catch2::Catch2WithMain)
catch_discover_tests(unit_tests)

# --- Install rules ---
# Default prefix is /usr/local, so /usr/local/bin ends up on PATH on virtually
# every Linux system already; no extra symlink is needed to "run from anywhere".
install(TARGETS mqtt_console RUNTIME DESTINATION bin)

if(EXISTS "${CMAKE_SOURCE_DIR}/client_config.json")
    install(FILES ${CMAKE_SOURCE_DIR}/client_config.json
            DESTINATION share/mqtt_console)
endif()

# Optional: if you ever install the binary somewhere off-PATH (e.g. a custom
# CMAKE_INSTALL_PREFIX like /opt/mqtt_console), uncomment this to also drop a
# symlink into /usr/local/bin so it's reachable from anywhere regardless of
# prefix. Requires root, same as `sudo cmake --install .` already does.
# install(CODE "
#     execute_process(COMMAND \${CMAKE_COMMAND} -E create_symlink
#         \${CMAKE_INSTALL_PREFIX}/bin/mqtt_console
#         /usr/local/bin/mqtt_console)
# ")
