cmake_minimum_required(VERSION 3.14)
project(mqtt_console)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Glaze needs C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Default to a Release build if the user didn't pick one, so a bare
# `cmake /path/to/project` gives an optimized binary, not a debug one.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Add an option to enable static linking
option(STATIC_LINKING "Enable static linking" OFF)

if(STATIC_LINKING)
    message(STATUS "Building with static linking")
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a")
    set(PAHO_BUILD_STATIC ON CACHE BOOL "Build static libraries")
    set(CMAKE_EXE_LINKER_FLAGS "-static")  # Force static linking for the final executable
else()
    message(STATUS "Building with dynamic linking")
endif()

# --- Paho MQTT C++ ---
include(FetchContent)
# Try to find Paho MQTT C++ system-wide
if(STATIC_LINKING)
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
        message(STATUS "Paho MQTT C++ not found. Fetching and building from source...")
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
        set(PAHO_WITH_MQTT_C ON CACHE BOOL "Build Paho C library with C++ library")
        set(PAHO_BUILD_EXAMPLES OFF CACHE BOOL "Do not build Paho examples")
        if(STATIC_LINKING)
            set(PAHO_BUILD_STATIC ON CACHE BOOL "Build static libraries")
        endif()
        add_subdirectory(${paho_mqtt_cpp_SOURCE_DIR} ${paho_mqtt_cpp_BINARY_DIR})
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
    execute_process(COMMAND bash -c "sudo apt update && sudo apt install -y libncurses5-dev libncursesw5-dev libncurses++-dev" RESULT_VARIABLE NCURSES_RESULT)
    if(NOT NCURSES_RESULT EQUAL 0)
        message(FATAL_ERROR "Failed to install ncurses library. Please install manually.")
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
)

# Include directories for mqtt_console
target_include_directories(mqtt_console
    PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/include
    ${PAHO_MQTT_CPP_INCLUDE_DIRS}
)

# --- Glaze (header-only) ---
find_package(glaze QUIET)
if(NOT glaze_FOUND)
    message(STATUS "glaze not found system-wide: Fetching via FetchContent...")
    FetchContent_Declare(
        glaze
        GIT_REPOSITORY https://github.com/stephenberry/glaze.git
        GIT_TAG v7.9.1   # pinned: v8.x+ requires CMake 3.31, which you may not have
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(glaze)
else()
    message(STATUS "glaze found system-wide")
endif()

# Some toolchains (e.g. GCC 12's libstdc++) don't ship a working <format>
# header, which Glaze otherwise includes for float formatting. Probe for it
# and fall back to Glaze's <cstdio>-based float formatting if missing.
include(CheckIncludeFileCXX)
set(CMAKE_REQUIRED_FLAGS "-std=c++20")
check_include_file_cxx("format" GLZ_HAVE_STD_FORMAT)
unset(CMAKE_REQUIRED_FLAGS)
if(NOT GLZ_HAVE_STD_FORMAT)
    message(STATUS "<format> not available: telling glaze to skip std::format for floats")
    target_compile_definitions(mqtt_console PRIVATE GLZ_USE_STD_FORMAT_FLOAT=0)
endif()

target_link_libraries(mqtt_console PRIVATE glaze::glaze)

# Link libraries
if(STATIC_LINKING)
    target_link_libraries(mqtt_console
        PRIVATE
        paho-mqttpp3-static  # Use the static target name
        paho-mqtt3a-static   # Use the static target name for the C library
        ${CURSES_LIBRARIES}
        ssl
        crypto
        Threads::Threads
    )
    # Force static linking for the final executable
    set_target_properties(mqtt_console PROPERTIES LINK_FLAGS "-static")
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


# Copy example/default config into the build directory
if(EXISTS "${CMAKE_SOURCE_DIR}/client_config.json")
    configure_file(${CMAKE_SOURCE_DIR}/client_config.json ${CMAKE_BINARY_DIR}/client_config.json COPYONLY)
endif()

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
