#include <catch2/catch.hpp>

#include "MatchingEngine.hpp"
#include "OrderBook.hpp"

using namespace lob;

TEST_CASE("a non-crossing limit order simply rests", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;

    auto pos = engine.submit_limit_order(Order(1, Side::Buy, OrderType::Limit, 99.0, 10, 0), trades);

    REQUIRE(pos.has_value());
    REQUIRE(*pos == 0);
    REQUIRE(trades.empty());
    REQUIRE(book.best_bid().value() == Approx(99.0));
}

TEST_CASE("a crossing limit order trades at the resting order's price", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;

    engine.submit_limit_order(Order(1, Side::Sell, OrderType::Limit, 101.0, 10, 0), trades);
    trades.clear();

    // Buyer willing to pay up to 102, resting ask is 101 -> trade executes at 101.
    auto pos = engine.submit_limit_order(Order(2, Side::Buy, OrderType::Limit, 102.0, 10, 1), trades);

    REQUIRE_FALSE(pos.has_value());  // fully filled, nothing rests
    REQUIRE(trades.size() == 1);
    REQUIRE(trades[0].price == Approx(101.0));
    REQUIRE(trades[0].quantity == 10);
    REQUIRE(trades[0].aggressor_order_id == 2);
    REQUIRE(trades[0].aggressor_side == Side::Buy);
    REQUIRE(trades[0].resting_order_id == 1);
    REQUIRE(trades[0].resting_side == Side::Sell);
    REQUIRE(trades[0].resting_order_filled);
    REQUIRE(book.empty(Side::Sell));
    REQUIRE(book.empty(Side::Buy));
}

TEST_CASE("partial fill leaves the remainder resting on both sides as applicable", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;

    engine.submit_limit_order(Order(1, Side::Sell, OrderType::Limit, 100.0, 4, 0), trades);
    trades.clear();

    auto pos = engine.submit_limit_order(Order(2, Side::Buy, OrderType::Limit, 100.0, 10, 1), trades);

    REQUIRE(trades.size() == 1);
    REQUIRE(trades[0].quantity == 4);
    REQUIRE(trades[0].resting_order_filled);
    REQUIRE(pos.has_value());  // remaining 6 rests
    REQUIRE(book.best_bid().value() == Approx(100.0));
    REQUIRE(book.depth_at(Side::Buy, 100.0) == 6);
    REQUIRE(book.empty(Side::Sell));
}

TEST_CASE("resting order that only partially fills stays in the book", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;

    engine.submit_limit_order(Order(1, Side::Sell, OrderType::Limit, 100.0, 10, 0), trades);
    trades.clear();

    engine.submit_limit_order(Order(2, Side::Buy, OrderType::Limit, 100.0, 4, 1), trades);

    REQUIRE(trades.size() == 1);
    REQUIRE_FALSE(trades[0].resting_order_filled);
    REQUIRE(book.depth_at(Side::Sell, 100.0) == 6);
}

TEST_CASE("price-time priority: best price first, then FIFO within a level", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;

    // Two asks at 100 (first=id1, second=id2), one ask at 99 (id3, best price).
    engine.submit_limit_order(Order(1, Side::Sell, OrderType::Limit, 100.0, 5, 0), trades);
    engine.submit_limit_order(Order(2, Side::Sell, OrderType::Limit, 100.0, 5, 1), trades);
    engine.submit_limit_order(Order(3, Side::Sell, OrderType::Limit, 99.0, 5, 2), trades);
    trades.clear();

    // A market buy for 12 should hit: id3 (best price, 5) then id1 (earlier at 100, 5) then id2 (2).
    engine.submit_market_order(Order(4, Side::Buy, OrderType::Market, 0.0, 12, 3), trades);

    REQUIRE(trades.size() == 3);
    REQUIRE(trades[0].resting_order_id == 3);
    REQUIRE(trades[0].price == Approx(99.0));
    REQUIRE(trades[1].resting_order_id == 1);
    REQUIRE(trades[1].price == Approx(100.0));
    REQUIRE(trades[2].resting_order_id == 2);
    REQUIRE(trades[2].quantity == 2);
    REQUIRE_FALSE(trades[2].resting_order_filled);
}

TEST_CASE("market order sweeping the whole book drops any unfilled remainder", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;

    engine.submit_limit_order(Order(1, Side::Sell, OrderType::Limit, 100.0, 5, 0), trades);
    trades.clear();

    engine.submit_market_order(Order(2, Side::Buy, OrderType::Market, 0.0, 50, 1), trades);

    REQUIRE(trades.size() == 1);
    REQUIRE(trades[0].quantity == 5);
    REQUIRE(book.empty(Side::Sell));
    // The remaining 45 units of demand are simply dropped: nothing rests for a market order.
    REQUIRE(book.empty(Side::Buy));
}

TEST_CASE("market order against an empty book produces no trades and does not crash", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;

    engine.submit_market_order(Order(1, Side::Buy, OrderType::Market, 0.0, 10, 0), trades);
    REQUIRE(trades.empty());
}

TEST_CASE("engine.cancel_order delegates to the book", "[matching]") {
    OrderBook book;
    MatchingEngine engine(book);
    std::vector<Trade> trades;
    engine.submit_limit_order(Order(1, Side::Buy, OrderType::Limit, 100.0, 5, 0), trades);

    REQUIRE(engine.cancel_order(1));
    REQUIRE(book.empty(Side::Buy));
    REQUIRE_FALSE(engine.cancel_order(1));
}
