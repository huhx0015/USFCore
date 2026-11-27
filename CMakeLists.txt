# The Nintendo 64 core on its own: a library, and the harness that plays a song through it.
#   cmake -S . -B build && cmake --build build
# (from this folder; the sound processor's submodule must be there: git submodule update --init).
# A build that takes the core into something of its own includes usf_core.cmake instead, as
# RetroTunes' builds do (Android, the web, iOS).
cmake_minimum_required(VERSION 3.22.1)
project(usf_core LANGUAGES C)

include("${CMAKE_CURRENT_SOURCE_DIR}/usf_core.cmake")

add_library(usf_core ${USF_CORE_SOURCES})
target_include_directories(usf_core PUBLIC ${USF_CORE_INCLUDE_DIRS} PRIVATE ${USF_CORE_PRIVATE_DIRS})
# An emulator that is not optimized does not keep up with the console.
target_compile_options(usf_core PRIVATE -O3)
target_link_libraries(usf_core PRIVATE m)

add_executable(usf_trial tools/usf_trial.c)
target_link_libraries(usf_trial PRIVATE usf_core m)
