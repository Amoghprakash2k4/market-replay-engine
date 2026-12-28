#include "backtest/results.hpp"

#include <fstream>
#include <stdexcept>

namespace lobsim::backtest {

namespace {

const char* name(Side side) {
    return side == Side::Buy ? "buy" : "sell";
}

const char* name(OrderStatus status) {
    switch (status) {
        case OrderStatus::InFlight:
            return "in_flight";
        case OrderStatus::Working:
            return "working";
        case OrderStatus::Filled:
            return "filled";
        case OrderStatus::Cancelled:
            return "cancelled";
        case OrderStatus::Rejected:
            return "rejected";
    }
    return "unknown";
}

const char* name(AckType type) {
    switch (type) {
        case AckType::Accepted:
            return "accepted";
        case AckType::Rejected:
            return "rejected";
        case AckType::Cancelled:
            return "cancelled";
        case AckType::CancelRejected:
            return "cancel_rejected";
    }
    return "unknown";
}

const char* name(FillReason reason) {
    switch (reason) {
        case FillReason::Took:
            return "took";
        case FillReason::Queue:
            return "queue";
        case FillReason::Through:
            return "through";
        case FillReason::Incoming:
            return "incoming";
        case FillReason::Touch:
            return "touch";
    }
    return "unknown";
}

template <typename WriteRows>
void write_file(const std::filesystem::path& path, const char* header, WriteRows write_rows) {
    std::ofstream out{path};
    out << header << '\n';
    write_rows(out);
    out.close();
    if (!out) {
        throw std::runtime_error("could not write " + path.string());
    }
}

}  // namespace

void write_csv(const RunResult& result, const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    write_file(directory / "orders.csv",
               "id,side,type,limit,qty,filled,status,sent_ns,arrived_ns,finished_ns,"
               "ahead_at_entry,ahead_at_end,hidden_qty",
               [&](std::ostream& out) {
                   for (const OrderRecord& o : result.orders) {
                       out << o.id << ',' << name(o.side) << ',' << (o.limit ? "limit" : "market")
                           << ',' << (o.limit ? to_string(*o.limit) : "") << ',' << o.qty << ','
                           << o.filled << ',' << name(o.status) << ',' << o.sent.ns << ','
                           << o.arrived.ns << ',' << o.finished.ns << ',' << o.ahead_at_entry << ','
                           << o.ahead_at_end << ',' << o.hidden_qty << '\n';
                   }
               });
    write_file(directory / "acks.csv", "time_ns,order,type", [&](std::ostream& out) {
        for (const Ack& a : result.acks) {
            out << a.time.ns << ',' << a.id << ',' << name(a.type) << '\n';
        }
    });
    write_file(directory / "fills.csv",
               "time_ns,order,side,price,qty,liquidity,reason,ahead_at_entry",
               [&](std::ostream& out) {
                   for (const Fill& f : result.fills) {
                       out << f.time.ns << ',' << f.order << ',' << name(f.side) << ','
                           << to_string(f.price) << ',' << f.qty << ','
                           << (f.liquidity == Liquidity::Maker ? "maker" : "taker") << ','
                           << name(f.reason) << ',' << f.ahead_at_entry << '\n';
                   }
               });
    write_file(directory / "pnl.csv", "time_ns,position,profit", [&](std::ostream& out) {
        for (const PnlPoint& p : result.pnl) {
            out << p.time.ns << ',' << p.position << ',' << to_string(p.profit) << '\n';
        }
    });
}

}  // namespace lobsim::backtest
