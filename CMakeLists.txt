cmake_minimum_required(VERSION 3.20)

project(archvim
  VERSION 0.1.0
  LANGUAGES CXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Default to a Debug build if the user didn't pick one
# (choices: Debug, Release, RelWithDebInfo, MinSizeRel).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()


add_executable(archvim
  src/archvim.cpp
)

target_include_directories(archvim PRIVATE include)

# Which C++ standard to use. PRIVATE means "only for building this target".
# cxx_std_20 asks for C++20 or newer.
target_compile_features(archvim PRIVATE cxx_std_20)

# Turn on compiler warnings. Generator expressions ($<...>) let us pick
# flags per compiler: MSVC uses /W4, GCC/Clang use -Wall -Wextra etc.
target_compile_options(archvim PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/W4>
  $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -Wpedantic>
)
