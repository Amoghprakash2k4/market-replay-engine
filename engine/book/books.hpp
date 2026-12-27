#pragma once

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

#include "book/fast_order_book.hpp"
#include "book/order_book.hpp"
#include "itch/messages.hpp"

namespace lobsim::book {

// One book per stock, created on first use. Indexed by stock locate, which is
// small and dense, so no hashing is needed.
template <typename Book>
class BookTable {
public:
    // `arguments` are for the book's constructor, if it has to be created.
    template <typename... Arguments>
    Book& at(itch::StockLocate locate, Arguments&&... arguments) {
        if (locate >= books_.size()) {
            books_.resize(std::size_t{locate} + 1);
        }
        if (!books_[locate]) {
            books_[locate] = std::make_unique<Book>(std::forward<Arguments>(arguments)...);
        }
        return *books_[locate];
    }
    // Null if the book was never created.
    [[nodiscard]] const Book* find(itch::StockLocate locate) const {
        return locate < books_.size() ? books_[locate].get() : nullptr;
    }

private:
    // Pointers, because a book can't be moved when the vector grows.
    std::vector<std::unique_ptr<Book>> books_;
};

// The simple books: the referee that the fast ones are checked against.
class MapBooks {
public:
    using Book = OrderBook;

    // Takes a capacity only to match FastBooks: these books allocate as they go.
    explicit MapBooks(Capacity /*capacity*/ = {}) {}

    Book& at(itch::StockLocate locate) { return books_.at(locate); }
    [[nodiscard]] const Book* find(itch::StockLocate locate) const { return books_.find(locate); }

private:
    BookTable<Book> books_;
};

// The fast books, which share one block of memory.
class FastBooks {
public:
    using Book = FastOrderBook;

    // The default starts empty and grows, which suits tests.
    explicit FastBooks(Capacity capacity = {}) : storage_(capacity) {}

    Book& at(itch::StockLocate locate) { return books_.at(locate, storage_, locate); }
    [[nodiscard]] const Book* find(itch::StockLocate locate) const { return books_.find(locate); }

private:
    BookStorage storage_;  // Declared first, so it outlives the books.
    BookTable<Book> books_;
};

}  // namespace lobsim::book
