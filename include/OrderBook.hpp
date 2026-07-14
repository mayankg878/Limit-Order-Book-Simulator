#pragma once

#include <cstdint>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>

#include "Order.hpp"

namespace lob {

// A price-time priority limit order book.
//
// Bids are kept in a std::map ordered descending by price (best bid at
// begin()); asks are kept ascending (best ask at begin()). Each price level
// is a std::list<Order>, giving FIFO time priority within a level and O(1)
// erase-by-iterator, which is what makes cancellation O(log n) rather than
// O(n): the unordered_map index gives O(1) lookup of the order's price
// level and list iterator, the map gives O(log n) lookup/removal of the
// price level itself, and the list erase is O(1).
class OrderBook {
public:
    using Level = std::list<Order>;

    // Inserts a resting limit order into the book. Returns the order's
    // 0-indexed queue position within its price level at the moment of
    // insertion (0 = front of queue).
    uint64_t add_limit_order(const Order& order);

    // Removes a resting order by id. Returns false if the id is not found
    // (e.g. it already fully traded or was already cancelled).
    bool cancel_order(uint64_t order_id);

    // Pointer to the order at the front of the best price level on `side`
    // (Side::Buy => best bid, Side::Sell => best ask), or nullptr if that
    // side of the book is empty. The pointer is valid until the next
    // mutating call on the book.
    Order* best_order(Side side);

    std::optional<double> best_price(Side side) const;
    std::optional<double> best_bid() const { return best_price(Side::Buy); }
    std::optional<double> best_ask() const { return best_price(Side::Sell); }
    std::optional<double> mid_price() const;
    std::optional<double> spread() const;

    // Reduces the order at the front of the best level on `side` by `qty`.
    // If that exhausts the order's quantity, it is removed from the book
    // (and the price level erased if it becomes empty). Precondition:
    // best_order(side) != nullptr and qty <= that order's quantity.
    void fill_best(Side side, uint64_t qty);

    uint64_t depth_at(Side side, double price) const;
    size_t num_price_levels(Side side) const;
    size_t num_orders() const { return index_.size(); }
    bool empty(Side side) const;

private:
    struct Handle {
        Side side;
        double price;
        Level::iterator it;
    };

    std::map<double, Level, std::greater<double>> bids_;
    std::map<double, Level> asks_;
    std::unordered_map<uint64_t, Handle> index_;

    void erase_iterator(Side side, double price, Level::iterator it);
};

}  // namespace lob
