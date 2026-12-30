cmake_minimum_required(VERSION 3.25)
project(lobsim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(LOBSIM_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(LOBSIM_NATIVE "Optimise for the CPU of the build machine" OFF)
option(LOBSIM_BUILD_TESTS "Build unit tests" ON)
option(LOBSIM_BUILD_BENCH "Build microbenchmarks" OFF)
option(LOBSIM_BUILD_PYTHON "Build the Python module" OFF)

# These flags are global, not per target, so that GoogleTest is instrumented
# too: ASan can report false container overflows when only half of a program
# that shares std:: containers is instrumented.
if(LOBSIM_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all
                      -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()
if(LOBSIM_NATIVE)
  add_compile_options(-march=native)
endif()

# A Python module is a shared library, so the engine inside it must work at any address.
if(LOBSIM_BUILD_PYTHON)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# Warnings are per target, so -Werror never applies to third-party code.
add_library(lobsim_warnings INTERFACE)
target_compile_options(lobsim_warnings INTERFACE -Wall -Wextra -Wpedantic -Werror)

include(cmake/Dependencies.cmake)

if(EMSCRIPTEN)
  # C++ exceptions are off by default there, and everything has to agree.
  add_compile_options(-fwasm-exceptions)
  add_link_options(-fwasm-exceptions)
  add_subdirectory(engine)
  add_subdirectory(playground)
  return()
endif()

add_subdirectory(engine)
add_subdirectory(tools)
add_subdirectory(playground)
if(LOBSIM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
if(LOBSIM_BUILD_BENCH)
  add_subdirectory(bench)
endif()
if(LOBSIM_BUILD_PYTHON)
  add_subdirectory(python)
endif()
