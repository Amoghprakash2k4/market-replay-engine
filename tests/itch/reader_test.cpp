#include "itch/reader.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <random>
#include <string>
#include <vector>

#include "encoder.hpp"
#include "itch/symbols.hpp"

namespace lobsim::itch {
namespace {

// Every byte differs, so a wrong offset, width or byte order changes the value.
constexpr std::uint64_t kId = 0x0102030405060708;
constexpr std::uint64_t kId2 = 0x1112131415161718;
constexpr std::uint64_t kMatch = 0x2122232425262728;
constexpr std::uint32_t kQty = 0x31323334;
constexpr std::uint32_t kPrice = 0xF1424344;  // Top bit set: must not go negative.
constexpr std::uint16_t kLocate = 0x5152;
constexpr std::uint16_t kTracking = 0x6162;
constexpr std::uint64_t kTime = 0x717273747576;

struct Recorder : NullHandler {
    std::vector<SystemEvent> events;
    std::vector<StockDirectory> directory;
    std::vector<TradingAction> statuses;
    std::vector<AddOrder> adds;
    std::vector<ExecuteOrder> executes;
    std::vector<ExecuteOrderWithPrice> priced_executes;
    std::vector<CancelOrder> cancels;
    std::vector<DeleteOrder> deletes;
    std::vector<ReplaceOrder> replaces;
    std::vector<NonCrossTrade> trades;
    std::string types;
    MessageHeader last_header;

    void on_system_event(const SystemEvent& m) { events.push_back(m); }
    void on_stock_directory(const StockDirectory& m) { directory.push_back(m); }
    void on_trading_action(const TradingAction& m) { statuses.push_back(m); }
    void on_add(const AddOrder& m) { adds.push_back(m); }
    void on_execute(const ExecuteOrder& m) { executes.push_back(m); }
    void on_execute_with_price(const ExecuteOrderWithPrice& m) { priced_executes.push_back(m); }
    void on_cancel(const CancelOrder& m) { cancels.push_back(m); }
    void on_delete(const DeleteOrder& m) { deletes.push_back(m); }
    void on_replace(const ReplaceOrder& m) { replaces.push_back(m); }
    void on_trade(const NonCrossTrade& m) { trades.push_back(m); }
    void on_message(char type, const MessageHeader& header) {
        types += type;
        last_header = header;
    }
};

void expect_header(const MessageHeader& header) {
    EXPECT_EQ(header.locate, kLocate);
    EXPECT_EQ(header.tracking, kTracking);
    EXPECT_EQ(header.time, Timestamp{kTime});
}

Encoder& begin(Encoder& e, char type) {
    return e.begin(type, kLocate, kTracking, kTime);
}

void encode_system(Encoder& e) {
    begin(e, 'S').chr('Q');
}
void encode_directory(Encoder& e, std::string_view symbol = "AAPL",
                      std::uint16_t locate = kLocate) {
    e.begin('R', locate, kTracking, kTime).text(symbol, 8).chr('Q').chr('N').u32(100).chr('N');
    e.chr('C').text("Z", 2).chr('P').chr('N').chr('N').chr('1').chr('N').u32(0).chr('N');
}
void encode_status(Encoder& e) {
    begin(e, 'H').text("AAPL", 8).chr('P').chr(' ').text("LUDP", 4);
}
void encode_add(Encoder& e, std::uint16_t locate = kLocate, char side = 'S') {
    e.begin('A', locate, kTracking, kTime).u64(kId).chr(side).u32(kQty).text("MSFT", 8).u32(kPrice);
}
void encode_add_participant(Encoder& e) {
    begin(e, 'F').u64(kId).chr('B').u32(kQty).text("GOOGLABC", 8).u32(kPrice).text("GSCO", 4);
}
void encode_execute(Encoder& e) {
    begin(e, 'E').u64(kId).u32(kQty).u64(kMatch);
}
void encode_priced_execute(Encoder& e, char printable = 'Y') {
    begin(e, 'C').u64(kId).u32(kQty).u64(kMatch).chr(printable).u32(kPrice);
}
void encode_cancel(Encoder& e) {
    begin(e, 'X').u64(kId).u32(kQty);
}
void encode_delete(Encoder& e, std::uint16_t locate = kLocate) {
    e.begin('D', locate, kTracking, kTime).u64(kId);
}
void encode_replace(Encoder& e) {
    begin(e, 'U').u64(kId).u64(kId2).u32(kQty).u32(kPrice);
}
void encode_trade(Encoder& e) {
    begin(e, 'P').u64(kId).chr('B').u32(kQty).text("AAPL", 8).u32(kPrice).u64(kMatch);
}

// One of each type, plus a type the parser has no struct for.
std::vector<std::byte> one_of_each() {
    Encoder e;
    encode_system(e);
    encode_directory(e);
    encode_add(e);
    encode_add_participant(e);
    encode_execute(e);
    encode_priced_execute(e);
    encode_cancel(e);
    encode_delete(e);
    encode_replace(e);
    encode_trade(e);
    encode_status(e);
    begin(e, 'B').u64(kMatch);
    return e.take();
}

Recorder parse_all(const std::vector<std::byte>& bytes) {
    Recorder recorder;
    const ParseResult result = Parser{bytes}.run(recorder);
    EXPECT_EQ(result.status, ParseStatus::Complete);
    EXPECT_EQ(result.offset, bytes.size());
    EXPECT_EQ(result.messages, recorder.types.size());
    return recorder;
}

TEST(ItchDecode, SystemEvent) {
    Encoder e;
    encode_system(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.events.size(), 1U);
    expect_header(r.events[0].header);
    EXPECT_EQ(r.events[0].code, 'Q');
}

TEST(ItchDecode, StockDirectory) {
    Encoder e;
    encode_directory(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.directory.size(), 1U);
    expect_header(r.directory[0].header);
    EXPECT_EQ(r.directory[0].symbol.view(), "AAPL");
    EXPECT_EQ(r.directory[0].market_category, 'Q');
    EXPECT_EQ(r.directory[0].round_lot_size, 100U);
}

TEST(ItchDecode, TradingAction) {
    Encoder e;
    encode_status(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.statuses.size(), 1U);
    expect_header(r.statuses[0].header);
    EXPECT_EQ(r.statuses[0].symbol.view(), "AAPL");
    EXPECT_EQ(r.statuses[0].state, 'P');
}

TEST(ItchDecode, AddOrder) {
    Encoder e;
    encode_add(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.adds.size(), 1U);
    expect_header(r.adds[0].header);
    EXPECT_EQ(r.adds[0].id, kId);
    EXPECT_EQ(r.adds[0].side, Side::Sell);
    EXPECT_EQ(r.adds[0].qty, kQty);
    EXPECT_EQ(r.adds[0].symbol.view(), "MSFT");
    EXPECT_EQ(r.adds[0].price, Price{kPrice});
    EXPECT_EQ(r.adds[0].participant.view(), "");
}

TEST(ItchDecode, AddOrderWithParticipant) {
    Encoder e;
    encode_add_participant(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.adds.size(), 1U);
    expect_header(r.adds[0].header);
    EXPECT_EQ(r.adds[0].id, kId);
    EXPECT_EQ(r.adds[0].side, Side::Buy);
    EXPECT_EQ(r.adds[0].qty, kQty);
    EXPECT_EQ(r.adds[0].symbol.view(), "GOOGLABC");  // All 8 characters used.
    EXPECT_EQ(r.adds[0].price, Price{kPrice});
    EXPECT_EQ(r.adds[0].participant.view(), "GSCO");
}

TEST(ItchDecode, ExecuteOrder) {
    Encoder e;
    encode_execute(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.executes.size(), 1U);
    expect_header(r.executes[0].header);
    EXPECT_EQ(r.executes[0].id, kId);
    EXPECT_EQ(r.executes[0].qty, kQty);
    EXPECT_EQ(r.executes[0].match_number, kMatch);
}

TEST(ItchDecode, ExecuteOrderWithPrice) {
    Encoder e;
    encode_priced_execute(e, 'Y');
    encode_priced_execute(e, 'N');
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.priced_executes.size(), 2U);
    expect_header(r.priced_executes[0].header);
    EXPECT_EQ(r.priced_executes[0].id, kId);
    EXPECT_EQ(r.priced_executes[0].qty, kQty);
    EXPECT_EQ(r.priced_executes[0].match_number, kMatch);
    EXPECT_EQ(r.priced_executes[0].price, Price{kPrice});
    EXPECT_TRUE(r.priced_executes[0].printable);
    EXPECT_FALSE(r.priced_executes[1].printable);
}

TEST(ItchDecode, CancelOrder) {
    Encoder e;
    encode_cancel(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.cancels.size(), 1U);
    expect_header(r.cancels[0].header);
    EXPECT_EQ(r.cancels[0].id, kId);
    EXPECT_EQ(r.cancels[0].cancelled_qty, kQty);
}

TEST(ItchDecode, DeleteOrder) {
    Encoder e;
    encode_delete(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.deletes.size(), 1U);
    expect_header(r.deletes[0].header);
    EXPECT_EQ(r.deletes[0].id, kId);
}

TEST(ItchDecode, ReplaceOrder) {
    Encoder e;
    encode_replace(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.replaces.size(), 1U);
    expect_header(r.replaces[0].header);
    EXPECT_EQ(r.replaces[0].old_id, kId);
    EXPECT_EQ(r.replaces[0].new_id, kId2);
    EXPECT_EQ(r.replaces[0].qty, kQty);
    EXPECT_EQ(r.replaces[0].price, Price{kPrice});
}

TEST(ItchDecode, NonCrossTrade) {
    Encoder e;
    encode_trade(e);
    const Recorder r = parse_all(e.take());
    ASSERT_EQ(r.trades.size(), 1U);
    expect_header(r.trades[0].header);
    EXPECT_EQ(r.trades[0].id, kId);
    EXPECT_EQ(r.trades[0].side, Side::Buy);
    EXPECT_EQ(r.trades[0].qty, kQty);
    EXPECT_EQ(r.trades[0].symbol.view(), "AAPL");
    EXPECT_EQ(r.trades[0].price, Price{kPrice});
    EXPECT_EQ(r.trades[0].match_number, kMatch);
}

TEST(ItchParser, VisitsMessagesInFileOrderAndSkipsUnmodelledTypes) {
    const Recorder r = parse_all(one_of_each());
    EXPECT_EQ(r.types, "SRAFECXDUPHB");
    expect_header(r.last_header);
}

TEST(ItchParser, EmptyInputIsComplete) {
    EXPECT_EQ(parse_all({}).types, "");
}

// Cuts the data at every possible byte. Each prefix is copied to its own exactly
// sized heap block, so under ASan reading even one byte past the end aborts.
TEST(ItchParser, TruncationAtAnyByteIsReportedWithoutOverreading) {
    const std::vector<std::byte> full = one_of_each();
    std::vector<std::size_t> boundaries{0};
    while (boundaries.back() < full.size()) {
        boundaries.push_back(boundaries.back() + 2 + load_be16(full.data() + boundaries.back()));
    }

    std::size_t whole = 0;  // Complete messages that fit in the prefix.
    for (std::size_t size = 0; size <= full.size(); ++size) {
        if (whole + 1 < boundaries.size() && size == boundaries[whole + 1]) {
            ++whole;
        }
        const std::vector<std::byte> prefix(full.begin(),
                                            full.begin() + static_cast<std::ptrdiff_t>(size));
        Recorder recorder;
        const ParseResult result = Parser{prefix}.run(recorder);
        const bool at_boundary = size == boundaries[whole];
        EXPECT_EQ(result.status, at_boundary ? ParseStatus::Complete : ParseStatus::Truncated);
        EXPECT_EQ(result.messages, whole) << "size " << size;
        EXPECT_EQ(result.offset, boundaries[whole]) << "size " << size;
    }
}

// A message whose own length is wrong for its type, inside a valid frame.
TEST(ItchParser, WrongLengthForTypeIsMalformed) {
    for (const char type : std::string{"SRHAFECXDUP"}) {
        for (const std::size_t extra : {0U, 60U}) {  // Too short, then too long.
            Encoder e;
            encode_system(e);
            begin(e, type).text("", extra);
            const std::vector<std::byte> bytes = e.take();
            Recorder recorder;
            const ParseResult result = Parser{bytes}.run(recorder);
            EXPECT_EQ(result.status, ParseStatus::Malformed) << type << extra;
            EXPECT_EQ(result.messages, 1U);
            EXPECT_EQ(result.offset, 14U);  // Points at the bad message.
            EXPECT_EQ(recorder.types, "S");
        }
    }
}

TEST(ItchParser, ZeroLengthIsMalformedNotAnEndlessLoop) {
    const std::vector<std::byte> bytes(2, std::byte{0});
    Recorder recorder;
    EXPECT_EQ(Parser{bytes}.run(recorder).status, ParseStatus::Malformed);
}

TEST(ItchParser, UnknownSideIsMalformed) {
    Encoder e;
    encode_add(e, kLocate, 'X');
    const std::vector<std::byte> bytes = e.take();
    Recorder recorder;
    EXPECT_EQ(Parser{bytes}.run(recorder).status, ParseStatus::Malformed);
    EXPECT_TRUE(recorder.adds.empty());
}

// Corrupts valid data at random. Any result is fine, but it must terminate, stay
// in bounds (ASan checks) and report an offset inside the data.
TEST(ItchParser, SurvivesRandomCorruption) {
    const std::vector<std::byte> valid = one_of_each();
    std::mt19937 rng{7};
    std::uniform_int_distribution<std::size_t> position{0, valid.size() - 1};
    std::uniform_int_distribution<int> value{0, 255};
    for (int round = 0; round < 20'000; ++round) {
        std::vector<std::byte> bytes = valid;
        for (int i = 0; i < 3; ++i) {
            bytes[position(rng)] = static_cast<std::byte>(value(rng));
        }
        Recorder recorder;
        const ParseResult result = Parser{bytes}.run(recorder);
        ASSERT_LE(result.offset, bytes.size());
        ASSERT_EQ(result.messages, recorder.types.size());
    }
}

TEST(SymbolDirectory, MapsLocatesAndCountsEachOnce) {
    Encoder e;
    encode_directory(e, "AAPL", 13);
    encode_directory(e, "MSFT", 5);
    encode_directory(e, "AAPL", 13);
    SymbolDirectory symbols;
    for (const StockDirectory& m : parse_all(e.take()).directory) {
        symbols.add(m);
    }
    EXPECT_EQ(symbols.size(), 2U);
    EXPECT_EQ(symbols.symbol(13), "AAPL");
    EXPECT_EQ(symbols.symbol(5), "MSFT");
    EXPECT_EQ(symbols.symbol(6), "");
    EXPECT_EQ(symbols.symbol(60'000), "");
}

TEST(SymbolFilter, PassesOnlyTheChosenSymbolAndSystemEvents) {
    Encoder e;
    encode_directory(e, "AAPL", 13);
    encode_directory(e, "MSFT", 5);
    encode_add(e, 13);
    encode_add(e, 5);
    e.begin('S', 0, 0, kTime).chr('Q');
    encode_delete(e, 13);
    encode_delete(e, 5);
    const std::vector<std::byte> bytes = e.take();

    Recorder recorder;
    SymbolFilter filter{"MSFT", recorder};
    Parser{bytes}.run(filter);
    EXPECT_EQ(filter.locate(), StockLocate{5});
    EXPECT_EQ(recorder.types, "RASD");
    ASSERT_EQ(recorder.adds.size(), 1U);
    EXPECT_EQ(recorder.adds[0].header.locate, 5);
}

TEST(SymbolFilter, PassesEveryMessageTypeForItsSymbol) {
    const std::vector<std::byte> bytes = one_of_each();
    Recorder r;
    SymbolFilter filter{"AAPL", r};
    Parser{bytes}.run(filter);
    EXPECT_EQ(r.types, "SRAFECXDUPHB");
    EXPECT_EQ(r.adds.size(), 2U);
    for (const std::size_t count : {r.events.size(), r.directory.size(), r.executes.size(),
                                    r.priced_executes.size(), r.cancels.size(), r.deletes.size(),
                                    r.replaces.size(), r.trades.size(), r.statuses.size()}) {
        EXPECT_EQ(count, 1U);
    }
}

TEST(SymbolFilter, ReportsAMissingSymbol) {
    const std::vector<std::byte> bytes = one_of_each();
    Recorder recorder;
    SymbolFilter filter{"NOPE", recorder};
    Parser{bytes}.run(filter);
    EXPECT_EQ(filter.locate(), std::nullopt);
    EXPECT_EQ(recorder.types, "S");
}

}  // namespace
}  // namespace lobsim::itch
