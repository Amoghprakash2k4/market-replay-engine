// The compiled half of the `lobsim` Python module. __init__.py is the other half.
//
// Prices cross as whole numbers of 1/10000 dollar and times as nanoseconds since
// midnight, exactly as in C++. A float price is a TypeError, not a rounding.

#include <pybind11/chrono.h>
#include <pybind11/native_enum.h>
#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "backtest/market_event.hpp"
#include "backtest/market_maker.hpp"
#include "backtest/simulator.hpp"
#include "backtest/strategies.hpp"
#include "itch/mapped_file.hpp"
#include "signal/features.hpp"

namespace py = pybind11;

namespace lobsim::backtest {
namespace {

using std::chrono::nanoseconds;

constexpr std::size_t kDepth = 10;

std::optional<std::int64_t> raw(std::optional<Price> price) {
    return price ? std::optional{price->raw} : std::nullopt;
}

// Python may keep these two objects after the run, when the engine's side is gone.
// So they hold a pointer that is cleared at the end, and using them then raises.
template <typename T>
class Borrowed {
public:
    explicit Borrowed(T& target) : target_(&target) {}
    void close() noexcept { target_ = nullptr; }
    [[nodiscard]] T& get() const {
        if (target_ == nullptr) {
            throw std::runtime_error("the backtest is over: this object works only during a run");
        }
        return *target_;
    }

private:
    T* target_;
};

using PyGateway = Borrowed<OrderGateway>;

// The best levels, copied into flat arrays that NumPy can look at directly. The
// book itself is a tree, which NumPy can't read.
class PyBook : public Borrowed<const BookView> {
public:
    using Borrowed::Borrowed;

    struct Levels {
        std::array<std::int64_t, kDepth> prices{};
        std::array<std::int64_t, kDepth> qtys{};
    };

    // A read-only view of our memory. `self` is the Python object that owns it, and
    // stays alive as long as the array does.
    static py::array view(const py::object& self, Side side,
                          std::array<std::int64_t, kDepth> Levels::* column) {
        auto& book = self.cast<PyBook&>();
        Levels& levels = side == Side::Buy ? book.bids_ : book.asks_;
        std::size_t count = 0;
        for (const book::LevelSummary& level : book.get().depth(side, kDepth)) {
            levels.prices.at(count) = level.price.raw;
            levels.qtys.at(count) = static_cast<std::int64_t>(level.qty);
            ++count;
        }
        py::array_t<std::int64_t> array{static_cast<py::ssize_t>(count), (levels.*column).data(),
                                        self};
        array.attr("flags").attr("writeable") = false;
        return array;
    }

private:
    Levels bids_;
    Levels asks_;
};

// The trampoline: C++ calls these functions, and they call the Python methods of the
// same name. The engine runs without the GIL, so each takes it first. Methods the
// strategy doesn't define are never called, and then cost almost nothing.
class PyStrategy : public Strategy, public py::trampoline_self_life_support {
public:
    void on_start(OrderGateway& gateway, const BookView& book) override {
        const py::gil_scoped_acquire gil;
        gateway_ = py::cast(PyGateway{gateway});
        book_ = py::cast(PyBook{book});
        open_gateway_ = gateway_.cast<PyGateway*>();
        open_book_ = book_.cast<PyBook*>();
        has_book_update_ = static_cast<bool>(method("on_book_update"));
        has_trade_ = static_cast<bool>(method("on_trade"));
        has_fill_ = static_cast<bool>(method("on_fill"));
        has_ack_ = static_cast<bool>(method("on_order_ack"));
        has_timer_ = static_cast<bool>(method("on_timer"));
        if (const py::function f = method("on_start")) {
            f(gateway_, book_);
        }
    }
    void on_book_update(const BookView& /*book*/, Timestamp now) override {
        if (has_book_update_) {
            const py::gil_scoped_acquire gil;
            method("on_book_update")(book_, now.ns);
        }
    }
    void on_trade(const MarketTrade& trade) override { tell(has_trade_, "on_trade", trade); }
    void on_fill(const Fill& fill) override { tell(has_fill_, "on_fill", fill); }
    void on_order_ack(const Ack& ack) override { tell(has_ack_, "on_order_ack", ack); }
    void on_timer(Timestamp now) override { tell(has_timer_, "on_timer", now.ns); }

    // Needs the GIL.
    void finish() noexcept {
        if (open_gateway_ != nullptr && open_book_ != nullptr) {
            open_gateway_->close();
            open_book_->close();
        }
        open_gateway_ = nullptr;
        open_book_ = nullptr;
        gateway_ = py::object{};
        book_ = py::object{};
    }

private:
    [[nodiscard]] py::function method(const char* name) const {
        return py::get_override(static_cast<const Strategy*>(this), name);
    }
    template <typename T>
    void tell(bool defined, const char* name, const T& value) const {
        if (defined) {
            const py::gil_scoped_acquire gil;
            method(name)(value);
        }
    }

    py::object gateway_;
    py::object book_;
    // Into the two objects above, so that finish() can't fail.
    PyGateway* open_gateway_ = nullptr;
    PyBook* open_book_ = nullptr;
    bool has_book_update_ = false;
    bool has_trade_ = false;
    bool has_fill_ = false;
    bool has_ack_ = false;
    bool has_timer_ = false;
};

// Marks a strategy as running, and tidies up however the run ends. A strategy holds
// the state of one run, so two at once would corrupt it. Guarded by the GIL.
class ActiveRun {
public:
    explicit ActiveRun(Strategy& strategy) : strategy_(strategy) {
        if (!running().insert(&strategy).second) {
            throw std::runtime_error("this strategy object is already in a run: create another");
        }
    }
    ActiveRun(const ActiveRun&) = delete;
    ActiveRun& operator=(const ActiveRun&) = delete;
    ~ActiveRun() {
        running().erase(&strategy_);
        if (auto* const python = dynamic_cast<PyStrategy*>(&strategy_)) {
            python->finish();
        }
    }

private:
    static std::set<const Strategy*>& running() {
        static std::set<const Strategy*> strategies;
        return strategies;
    }
    Strategy& strategy_;
};

struct Day {
    std::string symbol;
    std::vector<MarketEvent> events;
};

// One NumPy array from one field of every record.
template <typename T, typename Records, typename Get>
py::array_t<T> column(const Records& records, Get get) {
    py::array_t<T> array{static_cast<py::ssize_t>(records.size())};
    std::ranges::transform(records, array.mutable_data(),
                           [&](const auto& record) { return static_cast<T>(get(record)); });
    return array;
}

using I64 = std::int64_t;

py::dict tables(const RunResult& r) {
    using py::arg;
    // Enums become their numbers here. __init__.py puts the names back.
    const auto& o = r.orders;
    const py::dict orders(
        arg("id") = column<I64>(o, [](const auto& x) { return x.id; }),
        arg("side") = column<std::int8_t>(o, [](const auto& x) { return x.side; }),
        arg("is_limit") = column<bool>(o, [](const auto& x) { return x.limit.has_value(); }),
        arg("limit") = column<I64>(o, [](const auto& x) { return x.limit.value_or(Price{}).raw; }),
        arg("qty") = column<I64>(o, [](const auto& x) { return x.qty; }),
        arg("filled") = column<I64>(o, [](const auto& x) { return x.filled; }),
        arg("status") = column<std::int8_t>(o, [](const auto& x) { return x.status; }),
        arg("sent_ns") = column<I64>(o, [](const auto& x) { return x.sent.ns; }),
        arg("arrived_ns") = column<I64>(o, [](const auto& x) { return x.arrived.ns; }),
        arg("finished_ns") = column<I64>(o, [](const auto& x) { return x.finished.ns; }),
        arg("ahead_at_entry") = column<I64>(o, [](const auto& x) { return x.ahead_at_entry; }),
        arg("ahead_at_end") = column<I64>(o, [](const auto& x) { return x.ahead_at_end; }),
        arg("hidden_qty") = column<I64>(o, [](const auto& x) { return x.hidden_qty; }));
    const auto& f = r.fills;
    const py::dict fills(
        arg("time_ns") = column<I64>(f, [](const auto& x) { return x.time.ns; }),
        arg("order") = column<I64>(f, [](const auto& x) { return x.order; }),
        arg("side") = column<std::int8_t>(f, [](const auto& x) { return x.side; }),
        arg("price") = column<I64>(f, [](const auto& x) { return x.price.raw; }),
        arg("qty") = column<I64>(f, [](const auto& x) { return x.qty; }),
        arg("liquidity") = column<std::int8_t>(f, [](const auto& x) { return x.liquidity; }),
        arg("reason") = column<std::int8_t>(f, [](const auto& x) { return x.reason; }),
        arg("ahead_at_entry") = column<I64>(f, [](const auto& x) { return x.ahead_at_entry; }));
    const py::dict acks(
        arg("time_ns") = column<I64>(r.acks, [](const auto& x) { return x.time.ns; }),
        arg("order") = column<I64>(r.acks, [](const auto& x) { return x.id; }),
        arg("type") = column<std::int8_t>(r.acks, [](const auto& x) { return x.type; }));
    const py::dict pnl(
        arg("time_ns") = column<I64>(r.pnl, [](const auto& x) { return x.time.ns; }),
        arg("position") = column<I64>(r.pnl, [](const auto& x) { return x.position; }),
        arg("profit") = column<I64>(r.pnl, [](const auto& x) { return x.profit.raw; }));
    return py::dict(arg("orders") = orders, arg("fills") = fills, arg("acks") = acks,
                    arg("pnl") = pnl, arg("position") = r.account.position,
                    arg("cash") = r.account.cash.raw, arg("fees") = r.account.fees.raw,
                    arg("twice_mid") = r.twice_mid.raw, arg("profit") = r.profit().raw);
}

py::dict feature_table(const Day& day, std::uint64_t start, std::uint64_t end, I64 interval) {
    std::vector<signal::FeatureRow> rows;
    {
        const py::gil_scoped_release no_gil;
        rows = signal::extract_features(day.events, Timestamp{start}, Timestamp{end},
                                        nanoseconds{interval});
    }
    using py::arg;
    using Row = signal::FeatureRow;
    return py::dict(
        arg("time_ns") = column<I64>(rows, [](const Row& r) { return r.time.ns; }),
        arg("valid") = column<bool>(rows, [](const Row& r) { return r.valid; }),
        arg("twice_mid") = column<I64>(rows, [](const Row& r) { return r.twice_mid.raw; }),
        arg("imbalance_1") = column<double>(rows, [](const Row& r) { return r.imbalance_1; }),
        arg("imbalance_3") = column<double>(rows, [](const Row& r) { return r.imbalance_3; }),
        arg("imbalance_5") = column<double>(rows, [](const Row& r) { return r.imbalance_5; }),
        arg("ofi_100ms") = column<I64>(rows, [](const Row& r) { return r.ofi_100ms; }),
        arg("ofi_500ms") = column<I64>(rows, [](const Row& r) { return r.ofi_500ms; }),
        arg("ofi_1s") = column<I64>(rows, [](const Row& r) { return r.ofi_1s; }),
        arg("spread_ticks") = column<double>(rows, [](const Row& r) { return r.spread_ticks; }),
        arg("return_1s") = column<double>(rows, [](const Row& r) { return r.return_1s; }),
        arg("return_10s") = column<double>(rows, [](const Row& r) { return r.return_10s; }),
        arg("signed_volume_1s") =
            column<I64>(rows, [](const Row& r) { return r.signed_volume_1s; }),
        arg("volatility_10s") =
            column<double>(rows, [](const Row& r) { return r.volatility_10s; }));
}

py::dict run(const Day& day, Strategy& strategy, const Config& config) {
    const ActiveRun active{strategy};
    RunResult result;
    {
        const py::gil_scoped_release no_gil;
        result = run_backtest(config, day.events, strategy);
    }
    return tables(result);
}

void bind_enums(const py::module_& m) {
    py::native_enum<Side>(m, "Side", "enum.IntEnum")
        .value("BUY", Side::Buy)
        .value("SELL", Side::Sell)
        .finalize();
    py::native_enum<FillModel>(m, "FillModel", "enum.IntEnum")
        .value("NAIVE", FillModel::Naive)
        .value("QUEUE_AWARE", FillModel::QueueAware)
        .finalize();
    py::native_enum<CancelRule>(m, "CancelRule", "enum.IntEnum")
        .value("EXACT", CancelRule::Exact)
        .value("ALL_AHEAD", CancelRule::AllAhead)
        .value("PROPORTIONAL", CancelRule::Proportional)
        .value("NONE_AHEAD", CancelRule::NoneAhead)
        .finalize();
    py::native_enum<OrderStatus>(m, "OrderStatus", "enum.IntEnum")
        .value("IN_FLIGHT", OrderStatus::InFlight)
        .value("WORKING", OrderStatus::Working)
        .value("FILLED", OrderStatus::Filled)
        .value("CANCELLED", OrderStatus::Cancelled)
        .value("REJECTED", OrderStatus::Rejected)
        .finalize();
    py::native_enum<AckType>(m, "AckType", "enum.IntEnum")
        .value("ACCEPTED", AckType::Accepted)
        .value("REJECTED", AckType::Rejected)
        .value("CANCELLED", AckType::Cancelled)
        .value("CANCEL_REJECTED", AckType::CancelRejected)
        .finalize();
    py::native_enum<Liquidity>(m, "Liquidity", "enum.IntEnum")
        .value("MAKER", Liquidity::Maker)
        .value("TAKER", Liquidity::Taker)
        .finalize();
    py::native_enum<FillReason>(m, "FillReason", "enum.IntEnum")
        .value("TOOK", FillReason::Took)
        .value("QUEUE", FillReason::Queue)
        .value("THROUGH", FillReason::Through)
        .value("INCOMING", FillReason::Incoming)
        .value("TOUCH", FillReason::Touch)
        .finalize();
}

void bind_records(const py::module_& m) {
    py::class_<Fill>(m, "Fill")
        .def_readonly("order", &Fill::order)
        .def_property_readonly("time", [](const Fill& f) { return f.time.ns; })
        .def_readonly("side", &Fill::side)
        .def_property_readonly("price", [](const Fill& f) { return f.price.raw; })
        .def_readonly("qty", &Fill::qty)
        .def_readonly("liquidity", &Fill::liquidity)
        .def_readonly("reason", &Fill::reason);
    py::class_<Ack>(m, "Ack")
        .def_readonly("order", &Ack::id)
        .def_property_readonly("time", [](const Ack& a) { return a.time.ns; })
        .def_readonly("type", &Ack::type);
    py::class_<MarketTrade>(m, "MarketTrade")
        .def_property_readonly("time", [](const MarketTrade& t) { return t.time.ns; })
        .def_readonly("resting_side", &MarketTrade::resting_side)
        .def_property_readonly("price", [](const MarketTrade& t) { return t.price.raw; })
        .def_readonly("qty", &MarketTrade::qty)
        .def_readonly("hidden", &MarketTrade::hidden);
    py::class_<OpenOrder>(m, "OpenOrder", "One of your orders, as far as you have been told.")
        .def_readonly("side", &OpenOrder::side)
        .def_property_readonly("limit", [](const OpenOrder& o) { return raw(o.limit); })
        .def_readonly("qty", &OpenOrder::qty)
        .def_readonly("filled", &OpenOrder::filled)
        .def_readonly("shares_ahead", &OpenOrder::shares_ahead,
                      "Shares before you in the queue, or None if not known yet.");
}

// The times and the moves, as two arrays.
using PySignal = std::pair<py::array_t<I64>, py::array_t<double>>;

std::shared_ptr<const Signal> make_signal(const std::optional<PySignal>& predictions,
                                          I64 delay_ns) {
    if (!predictions) {
        return nullptr;
    }
    const auto& [times, moves] = *predictions;
    auto signal = std::make_shared<Signal>();
    signal->delay = nanoseconds{delay_ns};
    for (const I64 time : times.cast<std::vector<I64>>()) {
        signal->times.push_back(Timestamp{static_cast<std::uint64_t>(time)});
    }
    signal->moves = moves.cast<std::vector<double>>();
    return signal;
}

void bind_engine(py::module_& m) {
    py::class_<PyBook>(m, "BookView", "The order book, as far as you have been told.")
        .def_property_readonly("best_bid", [](const PyBook& b) { return raw(b.get().best_bid()); })
        .def_property_readonly("best_ask", [](const PyBook& b) { return raw(b.get().best_ask()); })
        .def(
            "qty_at",
            [](const PyBook& b, Side side, I64 price) {
                return b.get().qty_at(side, Price{price});
            },
            py::arg("side"), py::arg("price"))
        .def_property_readonly(
            "bid_prices",
            [](const py::object& b) { return PyBook::view(b, Side::Buy, &PyBook::Levels::prices); },
            "Up to 10 levels, best first. A view that will change: copy() what you keep.")
        .def_property_readonly(
            "bid_qtys",
            [](const py::object& b) { return PyBook::view(b, Side::Buy, &PyBook::Levels::qtys); })
        .def_property_readonly("ask_prices",
                               [](const py::object& b) {
                                   return PyBook::view(b, Side::Sell, &PyBook::Levels::prices);
                               })
        .def_property_readonly("ask_qtys", [](const py::object& b) {
            return PyBook::view(b, Side::Sell, &PyBook::Levels::qtys);
        });

    py::class_<PyGateway>(m, "OrderGateway", "Sends your orders to the exchange.")
        .def(
            "send_limit",
            [](const PyGateway& g, Side side, I64 price, Qty qty) {
                return g.get().send_limit(side, Price{price}, qty);
            },
            py::arg("side"), py::arg("price"), py::arg("qty"), "Returns the order's id.")
        .def(
            "send_market",
            [](const PyGateway& g, Side side, Qty qty) { return g.get().send_market(side, qty); },
            py::arg("side"), py::arg("qty"), "Returns the order's id.")
        .def(
            "cancel", [](const PyGateway& g, OurOrderId id) { g.get().cancel(id); },
            py::arg("order"))
        .def(
            "set_timer",
            [](const PyGateway& g, std::uint64_t when) { g.get().set_timer(Timestamp{when}); },
            py::arg("when"), "Asks for one on_timer call at this time.")
        .def_property_readonly("now", [](const PyGateway& g) { return g.get().now().ns; })
        .def_property_readonly(
            "open_orders", [](const PyGateway& g) { return g.get().open_orders(); },
            "Your unfinished orders by id, oldest first. A copy.");

    // The empty methods document what can be overridden, and make super() calls work.
    py::class_<Strategy, PyStrategy, py::smart_holder>(
        m, "Strategy", "Derive from this and define the methods you need.")
        .def(py::init<>())
        .def(
            "on_start", [](Strategy&, const PyGateway&, const PyBook&) {}, py::arg("gateway"),
            py::arg("book"), "Before the first event. Keep both arguments.")
        .def(
            "on_book_update", [](Strategy&, const PyBook&, std::uint64_t) {}, py::arg("book"),
            py::arg("now"))
        .def(
            "on_trade", [](Strategy&, const MarketTrade&) {}, py::arg("trade"),
            "Someone else traded.")
        .def(
            "on_fill", [](Strategy&, const Fill&) {}, py::arg("fill"))
        .def(
            "on_order_ack", [](Strategy&, const Ack&) {}, py::arg("ack"))
        .def("on_timer", [](Strategy&, std::uint64_t) {}, py::arg("now"));

    // The same strategies as in python/strategies, for comparing the two languages.
    py::class_<JoinBestBid, Strategy, py::smart_holder>(m, "CppJoinBestBid")
        .def(py::init([](std::uint64_t start, std::uint64_t end, I64 every, I64 hold, Qty qty) {
                 return std::make_unique<JoinBestBid>(
                     Schedule{Timestamp{start}, Timestamp{end}, nanoseconds{every}},
                     nanoseconds{hold}, qty);
             }),
             py::arg("start"), py::arg("end"), py::arg("every"), py::arg("hold"), py::arg("qty"));
    py::class_<FollowBid, Strategy, py::smart_holder>(m, "CppFollowBid")
        .def(py::init([](std::uint64_t start, std::uint64_t end, Qty qty) {
                 return std::make_unique<FollowBid>(Timestamp{start}, Timestamp{end}, qty);
             }),
             py::arg("start"), py::arg("end"), py::arg("qty"));

    const auto settings = [](std::uint64_t start, std::uint64_t end, Qty qty, I64 max_position,
                             I64 requote_ticks) {
        return MakerSettings{.start = Timestamp{start},
                             .end = Timestamp{end},
                             .qty = qty,
                             .max_position = max_position,
                             .requote_ticks = requote_ticks};
    };
    constexpr MakerSettings kDefaults{};
    py::class_<QuoteBest, Strategy, py::smart_holder>(m, "CppQuoteBest")
        .def(py::init([settings](std::uint64_t start, std::uint64_t end, Qty qty, I64 max_position,
                                 I64 requote_ticks) {
                 return std::make_unique<QuoteBest>(
                     settings(start, end, qty, max_position, requote_ticks));
             }),
             py::arg("start"), py::arg("end"), py::arg("qty") = kDefaults.qty,
             py::arg("max_position") = kDefaults.max_position,
             py::arg("requote_ticks") = kDefaults.requote_ticks);
    py::class_<AvellanedaStoikov, Strategy, py::smart_holder>(m, "CppAvellanedaStoikov")
        .def(py::init([settings](std::uint64_t start, std::uint64_t end, double gamma, I64 window,
                                 Qty qty, I64 max_position, I64 requote_ticks,
                                 const std::optional<PySignal>& predictions, I64 signal_delay_ns) {
                 return std::make_unique<AvellanedaStoikov>(
                     settings(start, end, qty, max_position, requote_ticks), gamma,
                     std::chrono::seconds{window}, make_signal(predictions, signal_delay_ns));
             }),
             py::arg("start"), py::arg("end"), py::arg("gamma"), py::arg("window") = 300,
             py::arg("qty") = kDefaults.qty, py::arg("max_position") = kDefaults.max_position,
             py::arg("requote_ticks") = kDefaults.requote_ticks, py::arg("signal") = py::none(),
             py::arg("signal_delay_ns") = 0);

    py::class_<Config>(m, "Config")
        .def(py::init([](FillModel fill_model, CancelRule cancel_rule, I64 data_latency_ns,
                         I64 order_latency_ns, I64 response_latency_ns, I64 maker_rebate,
                         I64 taker_fee, I64 book_update_interval_ns, I64 pnl_interval_ns) {
                 return Config{
                     .fill_model = fill_model,
                     .cancel_rule = cancel_rule,
                     .data_latency = nanoseconds{data_latency_ns},
                     .order_latency = nanoseconds{order_latency_ns},
                     .response_latency = nanoseconds{response_latency_ns},
                     .fees = {.maker_rebate = Price{maker_rebate}, .taker_fee = Price{taker_fee}},
                     .book_update_interval = nanoseconds{book_update_interval_ns},
                     .pnl_interval = nanoseconds{pnl_interval_ns}};
             }),
             py::kw_only(), py::arg("fill_model") = FillModel::QueueAware,
             py::arg("cancel_rule") = CancelRule::Exact, py::arg("data_latency_ns") = 0,
             py::arg("order_latency_ns") = 0, py::arg("response_latency_ns") = 0,
             py::arg("maker_rebate") = Fees{}.maker_rebate.raw,
             py::arg("taker_fee") = Fees{}.taker_fee.raw, py::arg("book_update_interval_ns") = 0,
             py::arg("pnl_interval_ns") = nanoseconds{Config{}.pnl_interval}.count());

    py::class_<Day>(m, "Day", "One stock's whole day, in memory. Load once, run many times.")
        .def(py::init([](const std::filesystem::path& path, const std::string& symbol) {
                 const py::gil_scoped_release no_gil;
                 const itch::MappedFile file{path};
                 return Day{.symbol = symbol, .events = load_day(file.bytes(), symbol)};
             }),
             py::arg("path"), py::arg("symbol"))
        .def_readonly("symbol", &Day::symbol)
        .def("__len__", [](const Day& d) { return d.events.size(); })
        .def("_features", &feature_table, py::arg("start"), py::arg("end"), py::arg("interval"))
        .def("_mids", [](const Day& d) {
            std::vector<MidPoint> mids;
            {
                const py::gil_scoped_release no_gil;
                mids = mid_prices(d.events);
            }
            return std::pair{column<I64>(mids, [](const auto& x) { return x.time.ns; }),
                             column<I64>(mids, [](const auto& x) { return x.twice_mid.raw; })};
        });

    m.def("run", &run, py::arg("day"), py::arg("strategy"), py::arg("config"));
}

}  // namespace
}  // namespace lobsim::backtest

PYBIND11_MODULE(_core, m) {
    lobsim::backtest::bind_enums(m);
    lobsim::backtest::bind_records(m);
    lobsim::backtest::bind_engine(m);
}
