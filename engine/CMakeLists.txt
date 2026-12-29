add_library(lobsim_engine STATIC
  backtest/exchange.cpp
  backtest/market_event.cpp
  backtest/market_maker.cpp
  backtest/queue_position.cpp
  backtest/results.cpp
  backtest/simulator.cpp
  backtest/strategies.cpp
  book/book_builder.cpp
  book/fast_order_book.cpp
  book/order_book.cpp
  common/price.cpp
  common/timestamp.cpp
  itch/mapped_file.cpp
  signal/features.cpp)
target_include_directories(lobsim_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lobsim_engine PRIVATE lobsim_warnings)

# No fused multiply-add here: it rounds once instead of twice, so the quotes could
# differ from the same formula in Python.
set_source_files_properties(backtest/market_maker.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)

# Objects, not a library: a linker may leave out a library's operator new.
add_library(lobsim_allocation_counter OBJECT common/allocation_counter.cpp)
target_include_directories(lobsim_allocation_counter PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lobsim_allocation_counter PRIVATE lobsim_warnings)
