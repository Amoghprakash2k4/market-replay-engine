include(FetchContent)

# Pinned by commit, not tag: a tag can be moved, and benchmark numbers in
# RESULTS.md must stay reproducible.
if(LOBSIM_BUILD_TESTS)
  set(INSTALL_GTEST OFF)
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG 063de7e9578f82b369302001269680b4b1553359 # v1.18.0
    SYSTEM)
  FetchContent_MakeAvailable(googletest)
endif()

if(LOBSIM_BUILD_BENCH)
  set(BENCHMARK_ENABLE_TESTING OFF)
  set(BENCHMARK_ENABLE_INSTALL OFF)
  FetchContent_Declare(
    benchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG a6b4a9f00b36c19af9997d68a1cf6e0b5b3d032c # v1.10.0
    SYSTEM)
  FetchContent_MakeAvailable(benchmark)
endif()
