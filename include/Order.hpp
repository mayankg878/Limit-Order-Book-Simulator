#pragma once

#include <cstdint>

namespace lob {

enum class Side : uint8_t { Buy, Sell };
enum class OrderType : uint8_t { Limit, Market };

struct Order {
    uint64_t id = 0;
    Side side = Side::Buy;
    OrderType type = OrderType::Limit;
    double price = 0.0;      // ignored for Market orders
    uint64_t quantity = 0;   // remaining quantity
    uint64_t timestamp = 0;  // event-sequence number, used for logging/markout, not for FIFO order

    Order() = default;
    Order(uint64_t id_, Side side_, OrderType type_, double price_, uint64_t qty_, uint64_t ts_)
        : id(id_), side(side_), type(type_), price(price_), quantity(qty_), timestamp(ts_) {}
};

}  // namespace lob
