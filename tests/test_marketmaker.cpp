#include <catch2/catch.hpp>

#include "MarketMaker.hpp"

using namespace lob;

TEST_CASE("plan_requote quotes symmetrically around mid with zero inventory and zero vol", "[marketmaker]") {
    MarketMakerConfig cfg;
    cfg.base_half_spread = 0.10;
    cfg.inventory_skew_coeff = 0.0;
    cfg.volatility_spread_coeff = 0.0;
    cfg.tick_size = 0.01;

    MarketMaker mm(cfg);
    auto req = mm.plan_requote(100.0);

    REQUIRE(req.place_bid);
    REQUIRE(req.place_ask);
    REQUIRE(req.bid_price == Approx(99.90));
    REQUIRE(req.ask_price == Approx(100.10));
    REQUIRE(req.cancel_ids.empty());  // nothing live yet
}

TEST_CASE("inventory skews the reservation price to lean against the current position", "[marketmaker]") {
    MarketMakerConfig cfg;
    cfg.base_half_spread = 0.10;
    cfg.inventory_skew_coeff = 0.02;
    cfg.volatility_spread_coeff = 0.0;
    cfg.quote_size = 5;

    MarketMaker mm(cfg);
    // Directly register+fill a synthetic buy quote to give the MM a long inventory,
    // bypassing the book (this test is about the skew formula, not matching).
    mm.register_new_quote(Side::Buy, /*id=*/1, /*price=*/99.9, /*queue_position=*/0, /*spread=*/0.2, 5);
    Trade t;
    t.aggressor_order_id = 2;
    t.aggressor_side = Side::Sell;
    t.resting_order_id = 1;
    t.resting_side = Side::Buy;
    t.price = 99.9;
    t.quantity = 5;
    t.resting_order_filled = true;
    mm.process_trade(t, /*event_index=*/0, /*mid_at_fill=*/100.0);

    REQUIRE(mm.inventory() == 5);

    auto req = mm.plan_requote(100.0);
    // Long inventory -> reservation price shifts down -> both quotes shift down
    // relative to the flat-inventory case (99.90 / 100.10).
    REQUIRE(req.bid_price < 99.90);
    REQUIRE(req.ask_price < 100.10);
}

TEST_CASE("cash and inventory reconcile exactly across a scripted sequence of fills", "[marketmaker]") {
    MarketMakerConfig cfg;
    MarketMaker mm(cfg);

    // MM buys 5 @ 99.90 (its bid gets hit).
    mm.register_new_quote(Side::Buy, 1, 99.90, 0, 0.2, 5);
    Trade buy_fill;
    buy_fill.aggressor_order_id = 100;
    buy_fill.aggressor_side = Side::Sell;
    buy_fill.resting_order_id = 1;
    buy_fill.resting_side = Side::Buy;
    buy_fill.price = 99.90;
    buy_fill.quantity = 5;
    buy_fill.resting_order_filled = true;
    mm.process_trade(buy_fill, 0, 100.0);

    REQUIRE(mm.inventory() == 5);
    REQUIRE(mm.cash() == Approx(-5 * 99.90));

    // MM sells 5 @ 100.10 (its ask gets hit), flattening inventory.
    mm.register_new_quote(Side::Sell, 2, 100.10, 0, 0.2, 5);
    Trade sell_fill;
    sell_fill.aggressor_order_id = 101;
    sell_fill.aggressor_side = Side::Buy;
    sell_fill.resting_order_id = 2;
    sell_fill.resting_side = Side::Sell;
    sell_fill.price = 100.10;
    sell_fill.quantity = 5;
    sell_fill.resting_order_filled = true;
    mm.process_trade(sell_fill, 1, 100.0);

    REQUIRE(mm.inventory() == 0);
    // Round-trip captured the spread: -5*99.90 + 5*100.10 = 5*0.20 = 1.00
    REQUIRE(mm.cash() == Approx(1.00));
    REQUIRE(mm.pnl(100.0) == Approx(1.00));  // flat inventory -> pnl == cash
}

TEST_CASE("partial fills reduce tracked remaining quantity without closing the quote", "[marketmaker]") {
    MarketMakerConfig cfg;
    MarketMaker mm(cfg);
    mm.register_new_quote(Side::Buy, 1, 100.0, 0, 0.2, 10);
    REQUIRE(mm.owns_order(1));

    Trade partial;
    partial.aggressor_order_id = 50;
    partial.aggressor_side = Side::Sell;
    partial.resting_order_id = 1;
    partial.resting_side = Side::Buy;
    partial.price = 100.0;
    partial.quantity = 4;
    partial.resting_order_filled = false;  // 6 units still resting
    mm.process_trade(partial, 0, 100.0);

    REQUIRE(mm.owns_order(1));  // still tracked, order not exhausted
    REQUIRE(mm.inventory() == 4);
    REQUIRE(mm.fill_samples().size() == 1);
}

TEST_CASE("on_quote_cancelled stops tracking an order and frees the live-quote slot", "[marketmaker]") {
    MarketMakerConfig cfg;
    MarketMaker mm(cfg);
    mm.register_new_quote(Side::Buy, 1, 100.0, 0, 0.2, 10);
    REQUIRE(mm.owns_order(1));

    mm.on_quote_cancelled(1);
    REQUIRE_FALSE(mm.owns_order(1));

    // A trade referencing the now-cancelled id should be a no-op.
    Trade t;
    t.aggressor_order_id = 2;
    t.aggressor_side = Side::Sell;
    t.resting_order_id = 1;
    t.resting_side = Side::Buy;
    t.price = 100.0;
    t.quantity = 5;
    t.resting_order_filled = true;
    mm.process_trade(t, 0, 100.0);
    REQUIRE(mm.inventory() == 0);
    REQUIRE(mm.cash() == Approx(0.0));
}

TEST_CASE("market maker never quotes beyond its inventory limit", "[marketmaker]") {
    MarketMakerConfig cfg;
    cfg.quote_size = 5;
    cfg.max_inventory = 5;
    MarketMaker mm(cfg);

    // Force inventory to the limit via a synthetic fill.
    mm.register_new_quote(Side::Buy, 1, 100.0, 0, 0.2, 5);
    Trade t;
    t.aggressor_order_id = 2;
    t.aggressor_side = Side::Sell;
    t.resting_order_id = 1;
    t.resting_side = Side::Buy;
    t.price = 100.0;
    t.quantity = 5;
    t.resting_order_filled = true;
    mm.process_trade(t, 0, 100.0);
    REQUIRE(mm.inventory() == 5);

    auto req = mm.plan_requote(100.0);
    REQUIRE_FALSE(req.place_bid);  // would push inventory past +max_inventory
    REQUIRE(req.place_ask);
}
