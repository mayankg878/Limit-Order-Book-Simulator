#include <catch2/catch.hpp>

#include <cmath>

#include "NoiseTraderGenerator.hpp"

using namespace lob;

TEST_CASE("interarrival times average close to 1/base_rate when nothing is resting", "[poisson]") {
    NoiseTraderConfig cfg;
    cfg.limit_buy_rate = 2.0;
    cfg.limit_sell_rate = 2.0;
    cfg.market_buy_rate = 1.0;
    cfg.market_sell_rate = 1.0;
    cfg.cancel_rate_per_order = 0.5;
    cfg.regime_switch_prob = 0.0;  // isolate the base rate from regime-switching drift
    // With zero live orders the cancel component of the rate is zero, so
    // current_total_rate() == base_rate == 6.0 -> expected mean gap = 1/6.

    std::mt19937_64 rng(123);
    NoiseTraderGenerator gen(cfg, rng);
    REQUIRE(gen.current_total_rate() == Approx(6.0));

    const int n = 200000;
    double sum = 0.0;
    for (int i = 0; i < n; ++i) sum += gen.sample_interarrival_time();
    const double mean = sum / n;

    // Exponential(lambda) has mean 1/lambda and stdev 1/lambda too, so the
    // sample mean's own stdev is ~ (1/lambda)/sqrt(n); use a generous
    // multiple of that as tolerance to keep this test non-flaky.
    const double expected = 1.0 / 6.0;
    const double tolerance = 5.0 * expected / std::sqrt(static_cast<double>(n));
    REQUIRE(mean == Approx(expected).margin(tolerance));
}

TEST_CASE("the cancel component of the rate scales with the number of live orders", "[poisson]") {
    NoiseTraderConfig cfg;
    cfg.limit_buy_rate = 1.0;
    cfg.limit_sell_rate = 1.0;
    cfg.market_buy_rate = 0.0;
    cfg.market_sell_rate = 0.0;
    cfg.cancel_rate_per_order = 0.1;

    std::mt19937_64 rng(1);
    NoiseTraderGenerator gen(cfg, rng);
    REQUIRE(gen.current_total_rate() == Approx(2.0));  // no live orders yet

    for (uint64_t id = 1; id <= 10; ++id) gen.on_order_resting(id);
    REQUIRE(gen.current_total_rate() == Approx(2.0 + 0.1 * 10));  // 3.0
}

TEST_CASE("event-type mix over a large sample matches configured rate proportions", "[poisson]") {
    NoiseTraderConfig cfg;
    cfg.limit_buy_rate = 3.0;
    cfg.limit_sell_rate = 3.0;
    cfg.market_buy_rate = 2.0;
    cfg.market_sell_rate = 2.0;
    cfg.cancel_rate_per_order = 0.0;  // no live orders to cancel yet; keep this test about NewLimit/NewMarket mix
    cfg.regime_switch_prob = 0.0;     // isolate the base rate proportions from regime-switching drift

    std::mt19937_64 rng(42);
    NoiseTraderGenerator gen(cfg, rng);

    const int n = 100000;
    int limit_count = 0, market_count = 0;
    for (int i = 0; i < n; ++i) {
        auto intent = gen.sample_event(100.0);
        if (intent.kind == NoiseEventKind::NewLimit) limit_count++;
        if (intent.kind == NoiseEventKind::NewMarket) market_count++;
    }
    REQUIRE(limit_count + market_count == n);

    const double expected_limit_frac = 6.0 / 10.0;
    REQUIRE(static_cast<double>(limit_count) / n == Approx(expected_limit_frac).margin(0.02));
}

TEST_CASE("cancel events target a live order and remove it from tracking", "[poisson]") {
    NoiseTraderConfig cfg;
    cfg.limit_buy_rate = 0.0;
    cfg.limit_sell_rate = 0.0;
    cfg.market_buy_rate = 0.0;
    cfg.market_sell_rate = 0.0;
    cfg.cancel_rate_per_order = 1.0;

    std::mt19937_64 rng(7);
    NoiseTraderGenerator gen(cfg, rng);
    gen.on_order_resting(42);
    REQUIRE(gen.num_live_orders() == 1);

    // With every fixed-rate order type at zero and one live order, the only
    // possible event is a cancel targeting that order.
    auto intent = gen.sample_event(100.0);
    REQUIRE(intent.kind == NoiseEventKind::Cancel);
    REQUIRE(intent.cancel_target_id == 42);

    gen.on_order_removed(intent.cancel_target_id);
    REQUIRE(gen.num_live_orders() == 0);
}

TEST_CASE("a forced trend regime skews market order flow toward the trend direction", "[poisson][regime]") {
    NoiseTraderConfig cfg;
    cfg.limit_buy_rate = 0.0;
    cfg.limit_sell_rate = 0.0;
    cfg.market_buy_rate = 1.0;
    cfg.market_sell_rate = 1.0;
    cfg.cancel_rate_per_order = 0.0;
    cfg.regime_switch_prob = 1.0;  // deterministically enter a trend regime on the first event
    cfg.regime_revert_prob = 0.0;  // ...and never revert, so it's easy to sample the trending mix
    cfg.trend_multiplier = 6.0;

    std::mt19937_64 rng(11);
    NoiseTraderGenerator gen(cfg, rng);
    REQUIRE(gen.regime() == NoiseTraderGenerator::Regime::Calm);

    // First sample_event() call triggers the forced transition into a trend regime.
    gen.sample_event(100.0);
    REQUIRE(gen.regime() != NoiseTraderGenerator::Regime::Calm);

    const bool trending_up = (gen.regime() == NoiseTraderGenerator::Regime::TrendUp);

    const int n = 50000;
    int buy_count = 0, sell_count = 0;
    for (int i = 0; i < n; ++i) {
        auto intent = gen.sample_event(100.0);
        REQUIRE(intent.kind == NoiseEventKind::NewMarket);
        if (intent.side == Side::Buy) buy_count++;
        else sell_count++;
    }

    // In a trend regime, market rate in the trend direction is multiplied by
    // trend_multiplier and against it divided by the same factor: a 36:1
    // imbalance (6^2, since both legs move) -> expect a heavily skewed mix.
    const double buy_frac = static_cast<double>(buy_count) / n;
    if (trending_up) {
        REQUIRE(buy_frac > 0.9);
    } else {
        REQUIRE(buy_frac < 0.1);
    }
}

TEST_CASE("generated limit order prices land on the tick grid", "[poisson]") {
    NoiseTraderConfig cfg;
    cfg.tick_size = 0.05;
    cfg.cancel_rate_per_order = 0.0;
    cfg.market_buy_rate = 0.0;
    cfg.market_sell_rate = 0.0;

    std::mt19937_64 rng(99);
    NoiseTraderGenerator gen(cfg, rng);
    for (int i = 0; i < 500; ++i) {
        auto intent = gen.sample_event(100.0);
        REQUIRE(intent.kind == NoiseEventKind::NewLimit);
        double ticks = intent.price / cfg.tick_size;
        REQUIRE(ticks == Approx(std::round(ticks)));
    }
}
