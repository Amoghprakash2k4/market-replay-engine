add_executable(lobsim_bench 
  common/price_bench.cpp
  itch/parse_bench.cpp)
target_link_libraries(lobsim_bench PRIVATE lobsim_engine lobsim_warnings benchmark::benchmark_main)
