#pragma once

#include <cstdint>

#include "Order.hpp"

namespace lob {

// A single execution produced by the matching engine. `resting_side` is the
// side of the book the resting order sat on (Buy = it was resting in the
// bids); `aggressor_side` is the side of the order that arrived and crossed
// the book. The two are always opposite.
struct Trade {
    uint64_t trade_id = 0;
    uint64_t timestamp = 0;
    double price = 0.0;
    uint64_t quantity = 0;

    uint64_t aggressor_order_id = 0;
    Side aggressor_side = Side::Buy;

    uint64_t resting_order_id = 0;
    Side resting_side = Side::Sell;

    // True if this fill exhausted the resting order's full remaining
    // quantity (it left the book); false if the resting order still has
    // quantity left resting after this trade.
    bool resting_order_filled = false;
};

}  // namespace lob
