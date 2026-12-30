include(GoogleTest)

add_executable(lobsim_tests
  backtest/exchange_property_test.cpp
  backtest/exchange_test.cpp
  backtest/market_maker_test.cpp
  backtest/simulator_test.cpp
  book/book_builder_test.cpp
  book/order_book_property_test.cpp
  book/order_book_test.cpp
  common/price_test.cpp
  common/timestamp_test.cpp
  common/types_test.cpp
  itch/mapped_file_test.cpp
  itch/reader_test.cpp
  playground/playground_test.cpp
  signal/features_test.cpp)
target_link_libraries(lobsim_tests PRIVATE lobsim_playground lobsim_warnings GTest::gtest_main)
gtest_discover_tests(lobsim_tests)

add_executable(lobsim_allocation_tests book/allocation_test.cpp)
target_link_libraries(lobsim_allocation_tests PRIVATE lobsim_allocation_counter lobsim_engine
                                                      lobsim_warnings GTest::gtest_main)
gtest_discover_tests(lobsim_allocation_tests)
