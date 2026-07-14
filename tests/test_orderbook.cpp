#include <catch2/catch.hpp>

#include "OrderBook.hpp"

using namespace lob;

TEST_CASE("empty book has no best price and no mid/spread", "[orderbook]") {
    OrderBook book;
    REQUIRE_FALSE(book.best_bid().has_value());
    REQUIRE_FALSE(book.best_ask().has_value());
    REQUIRE_FALSE(book.mid_price().has_value());
    REQUIRE_FALSE(book.spread().has_value());
    REQUIRE(book.empty(Side::Buy));
    REQUIRE(book.empty(Side::Sell));
}

TEST_CASE("single limit order becomes best price and gets queue position 0", "[orderbook]") {
    OrderBook book;
    Order o(1, Side::Buy, OrderType::Limit, 100.0, 10, 0);
    uint64_t pos = book.add_limit_order(o);
    REQUIRE(pos == 0);
    REQUIRE(book.best_bid().value() == Approx(100.0));
    REQUIRE(book.num_orders() == 1);
}

TEST_CASE("best bid is the highest buy price, best ask is the lowest sell price", "[orderbook]") {
    OrderBook book;
    book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 99.0, 5, 0));
    book.add_limit_order(Order(2, Side::Buy, OrderType::Limit, 101.0, 5, 1));
    book.add_limit_order(Order(3, Side::Buy, OrderType::Limit, 100.0, 5, 2));

    book.add_limit_order(Order(4, Side::Sell, OrderType::Limit, 105.0, 5, 3));
    book.add_limit_order(Order(5, Side::Sell, OrderType::Limit, 103.0, 5, 4));
    book.add_limit_order(Order(6, Side::Sell, OrderType::Limit, 104.0, 5, 5));

    REQUIRE(book.best_bid().value() == Approx(101.0));
    REQUIRE(book.best_ask().value() == Approx(103.0));
    REQUIRE(book.mid_price().value() == Approx(102.0));
    REQUIRE(book.spread().value() == Approx(2.0));
}

TEST_CASE("orders at the same price level queue FIFO by arrival", "[orderbook]") {
    OrderBook book;
    uint64_t pos0 = book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 5, 0));
    uint64_t pos1 = book.add_limit_order(Order(2, Side::Buy, OrderType::Limit, 100.0, 5, 1));
    uint64_t pos2 = book.add_limit_order(Order(3, Side::Buy, OrderType::Limit, 100.0, 5, 2));

    REQUIRE(pos0 == 0);
    REQUIRE(pos1 == 1);
    REQUIRE(pos2 == 2);

    // Front of the level should be the first order inserted (id 1).
    Order* front = book.best_order(Side::Buy);
    REQUIRE(front != nullptr);
    REQUIRE(front->id == 1);
}

TEST_CASE("cancel removes an order and reports success", "[orderbook]") {
    OrderBook book;
    book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 5, 0));
    book.add_limit_order(Order(2, Side::Buy, OrderType::Limit, 100.0, 5, 1));

    REQUIRE(book.cancel_order(1));
    REQUIRE(book.num_orders() == 1);
    Order* front = book.best_order(Side::Buy);
    REQUIRE(front->id == 2);
}

TEST_CASE("cancelling an unknown id returns false and changes nothing", "[orderbook]") {
    OrderBook book;
    book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 5, 0));
    REQUIRE_FALSE(book.cancel_order(999));
    REQUIRE(book.num_orders() == 1);
}

TEST_CASE("cancelling the only order at a price level prunes the level", "[orderbook]") {
    OrderBook book;
    book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 5, 0));
    REQUIRE(book.num_price_levels(Side::Buy) == 1);
    REQUIRE(book.cancel_order(1));
    REQUIRE(book.num_price_levels(Side::Buy) == 0);
    REQUIRE_FALSE(book.best_bid().has_value());
}

TEST_CASE("depth_at sums quantity across all orders at a level", "[orderbook]") {
    OrderBook book;
    book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 5, 0));
    book.add_limit_order(Order(2, Side::Buy, OrderType::Limit, 100.0, 7, 1));
    REQUIRE(book.depth_at(Side::Buy, 100.0) == 12);
    REQUIRE(book.depth_at(Side::Buy, 99.0) == 0);
}

TEST_CASE("fill_best reduces quantity and removes the order once exhausted", "[orderbook]") {
    OrderBook book;
    book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 10, 0));

    book.fill_best(Side::Buy, 4);
    Order* front = book.best_order(Side::Buy);
    REQUIRE(front != nullptr);
    REQUIRE(front->quantity == 6);
    REQUIRE(book.num_orders() == 1);

    book.fill_best(Side::Buy, 6);
    REQUIRE(book.best_order(Side::Buy) == nullptr);
    REQUIRE(book.num_orders() == 0);
}

TEST_CASE("fill_best on the front order exposes the next order in the level", "[orderbook]") {
    OrderBook book;
    book.add_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 5, 0));
    book.add_limit_order(Order(2, Side::Buy, OrderType::Limit, 100.0, 5, 1));

    book.fill_best(Side::Buy, 5);  // fully consumes order 1
    Order* front = book.best_order(Side::Buy);
    REQUIRE(front != nullptr);
    REQUIRE(front->id == 2);
}
