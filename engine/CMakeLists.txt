add_library(lobsim_engine STATIC
  book/book_builder.cpp
  book/fast_order_book.cpp
  book/order_book.cpp
  common/price.cpp
  common/timestamp.cpp
  itch/mapped_file.cpp)
target_include_directories(lobsim_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lobsim_engine PRIVATE lobsim_warnings)
