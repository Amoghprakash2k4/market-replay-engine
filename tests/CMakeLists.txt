include(GoogleTest)

add_executable(lobsim_tests
  book/book_builder_test.cpp
  book/order_book_property_test.cpp
  book/order_book_test.cpp
  common/price_test.cpp
  common/timestamp_test.cpp
  common/types_test.cpp
  itch/mapped_file_test.cpp
  itch/reader_test.cpp)
target_link_libraries(lobsim_tests PRIVATE lobsim_engine lobsim_warnings GTest::gtest_main)
gtest_discover_tests(lobsim_tests)
