#pragma once

#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

#include "Order.hpp"

namespace lob {

// Calibration for the background order flow. New limit/market orders each
// arrive as their own independent Poisson process with a fixed rate.
// Cancellations follow the standard zero-intelligence-model convention
// (Cont, Stoikov & Talreja 2010): every resting order independently carries
// an exponential "patience" clock with hazard rate `cancel_rate_per_order`,
// so the *aggregate* cancellation rate at any instant is
// cancel_rate_per_order * (current number of live resting orders). This
// self-stabilizes book depth -- a fixed aggregate cancel rate cannot keep up
// with a fixed arrival rate as the book grows, which lets resting depth pile
// up without bound and pins the touch in place; scaling cancellation with
// book size gives a mean-reverting, roughly stationary depth instead.
//
// The superposition of independent Poisson processes is itself Poisson with
// the summed rate, and conditional on an arrival, the event type is a
// categorical draw weighted by the individual (possibly time-varying, in the
// cancel case) rates -- the standard way to simulate a marked Poisson
// process, implemented here without any discretization/thinning.
struct NoiseTraderConfig {
    double limit_buy_rate = 3.0;   // events per unit simulated time, "calm" regime baseline
    double limit_sell_rate = 3.0;
    double market_buy_rate = 0.6;
    double market_sell_rate = 0.6;
    double cancel_rate_per_order = 0.15;  // per-resting-order cancellation hazard

    double tick_size = 0.01;
    // Limit order price offsets from the reference mid price are drawn in
    // ticks from a Geometric(p) distribution (memoryless, matching the
    // Poisson-process spirit and concentrating mass near the touch).
    double price_offset_geometric_p = 0.35;

    uint64_t min_qty = 1;
    uint64_t max_qty = 10;

    // Regime-switching order-flow imbalance: a simple two-state (calm /
    // trending) hidden Markov overlay on top of the base Poisson rates,
    // representing bursts of informed or momentum-driven trading. This is
    // what gives the market maker's resting quotes genuine adverse-selection
    // risk -- with symmetric zero-intelligence flow alone, spread capture
    // dominates any picked-off risk almost deterministically. During a trend
    // regime, market order arrivals in the trend direction are scaled by
    // `trend_multiplier` and those against it are scaled down by the same
    // factor, producing short bursts of one-sided, price-moving flow.
    double regime_switch_prob = 0.004;  // P(calm -> trending) checked once per event
    double regime_revert_prob = 0.05;   // P(trending -> calm) checked once per event
    double trend_multiplier = 6.0;
};

enum class NoiseEventKind { NewLimit, NewMarket, Cancel, None };

struct NoiseEventIntent {
    NoiseEventKind kind = NoiseEventKind::None;
    Side side = Side::Buy;
    double price = 0.0;
    uint64_t quantity = 0;
    uint64_t cancel_target_id = 0;
};

// Generates the background (non-market-maker) order flow: a Poisson process
// over {new limit order, new market order, cancel} events, calibrated by
// per-type arrival rates. Tracks which of its own orders are currently
// resting so that "cancel" events target a real, live order and so the
// aggregate cancellation rate can scale with current book size.
class NoiseTraderGenerator {
public:
    NoiseTraderGenerator(NoiseTraderConfig cfg, std::mt19937_64& rng);

    // Current total event rate: the four fixed order-flow rates plus
    // cancel_rate_per_order * num_live_orders(). Changes as orders rest/
    // clear, so this is recomputed on every call rather than cached.
    double current_total_rate() const;

    // Draws the waiting time until the next background event, ~
    // Exp(current_total_rate()).
    double sample_interarrival_time();

    // Draws the next event given the current reference mid price. For a
    // Cancel event, picks uniformly among currently-tracked live order ids.
    NoiseEventIntent sample_event(double reference_mid_price);

    // Bookkeeping hooks the simulator calls back with the outcome of
    // submitting an intent, so the live-id set used for future cancels
    // (and the resulting aggregate cancel rate) stays accurate.
    void on_order_resting(uint64_t id);
    void on_order_removed(uint64_t id);

    size_t num_live_orders() const { return live_ids_.size(); }

    enum class Regime { Calm, TrendUp, TrendDown };
    Regime regime() const { return regime_; }

private:
    NoiseTraderConfig cfg_;
    std::mt19937_64& rng_;

    std::bernoulli_distribution side_dist_{0.5};
    std::geometric_distribution<int> price_offset_dist_;
    std::uniform_int_distribution<uint64_t> qty_dist_;
    std::uniform_real_distribution<double> uniform01_{0.0, 1.0};

    Regime regime_ = Regime::Calm;
    void maybe_transition_regime();
    double effective_market_buy_rate() const;
    double effective_market_sell_rate() const;

    NoiseEventIntent sample_new_limit(double reference_mid_price, Side side);

    // Swap-remove backed set: O(1) insert/erase/uniform-random-pick, unlike
    // an unordered_set (O(1) insert/erase but O(n) to pick a uniform random
    // element). live_ids_ holds the ids; id_index_ maps id -> its slot.
    std::vector<uint64_t> live_ids_;
    std::unordered_map<uint64_t, size_t> id_index_;
};

}  // namespace lob
