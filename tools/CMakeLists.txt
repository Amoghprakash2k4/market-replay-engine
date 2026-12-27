foreach(tool book_bench itch_stats replay)
  add_executable(${tool} ${tool}.cpp)
  target_link_libraries(${tool} PRIVATE lobsim_engine lobsim_warnings)
endforeach()
