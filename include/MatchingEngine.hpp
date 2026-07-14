#pragma once

#include <optional>
#include <vector>

#include "Order.hpp"
#include "OrderBook.hpp"
#include "Trade.hpp"

namespace lob {

// Matches incoming limit/market orders against a resting OrderBook using
// strict price-time priority: an incoming order always executes against the
// best-priced resting order first, and against the earliest-arrived order
// at a given price level (FIFO) second. Neither the engine nor the book
// assigns order ids or timestamps -- the caller supplies a fully formed
// Order so that id allocation stays centralized in the simulation driver.
class MatchingEngine {
public:
    explicit MatchingEngine(OrderBook& book) : book_(book) {}

    // Submits a new limit order. It first executes against any crossing
    // resting orders on the opposite side (price-time priority), appending
    // one Trade per fill to `trades_out`. Any unfilled remainder is rested
    // in the book. Returns the queue position of the rested remainder, or
    // std::nullopt if the order fully executed (nothing left to rest).
    std::optional<uint64_t> submit_limit_order(const Order& order, std::vector<Trade>& trades_out);

    // Submits a market order. It executes against the opposite side until
    // filled or the book on that side is exhausted; any unfilled quantity
    // is dropped (market orders never rest).
    void submit_market_order(const Order& order, std::vector<Trade>& trades_out);

    bool cancel_order(uint64_t order_id) { return book_.cancel_order(order_id); }

    OrderBook& book() { return book_; }
    const OrderBook& book() const { return book_; }

private:
    OrderBook& book_;
    uint64_t next_trade_id_ = 1;

    // Matches `remaining_qty` of an incoming order with side `incoming_side`
    // against the opposite side of the book. `limit_price` bounds how far
    // the order is willing to cross (ignored, i.e. unbounded, for market
    // orders). Mutates remaining_qty in place and appends resulting trades.
    void match_against(Side incoming_side, uint64_t incoming_id, bool is_market, double limit_price,
                        uint64_t& remaining_qty, uint64_t timestamp, std::vector<Trade>& trades_out);
};

}  // namespace lob
