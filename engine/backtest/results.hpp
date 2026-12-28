#pragma once

#include <filesystem>

#include "backtest/simulator.hpp"

namespace lobsim::backtest {

// Writes orders.csv, acks.csv, fills.csv and pnl.csv, replacing any that exist and
// creating the directory if needed. Prices and money are in dollars with four
// decimals, times in nanoseconds since midnight. Throws std::runtime_error if a
// file can't be written.
void write_csv(const RunResult& result, const std::filesystem::path& directory);

}  // namespace lobsim::backtest
