#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <unordered_map>
#include <vector>

#include "Metrics.hpp"
#include "Order.hpp"
#include "Trade.hpp"

namespace lob {

struct MarketMakerConfig {
    double base_half_spread = 0.01;         // minimum half-spread quoted, in price units
    double inventory_skew_coeff = 0.0002;   // reservation-price shift per unit of inventory
    double volatility_spread_coeff = 1.5;   // extra half-spread per unit of realized volatility
    uint64_t quote_size = 5;
    int64_t max_inventory = 50;  // stop adding to a side once |inventory| would exceed this
    double tick_size = 0.01;
    size_t vol_window = 20;  // # of recent mid-price returns used for the realized-vol estimate
};

// A simplified Avellaneda-Stoikov-style market maker: it quotes symmetrically
// around a reservation price that is the mid price linearly skewed by
// current inventory (to mean-revert inventory toward zero), with a
// half-spread that widens with recent realized volatility. This is a linear
// heuristic approximation of the full closed-form A-S solution, not a
// reproduction of it.
class MarketMaker {
public:
    explicit MarketMaker(MarketMakerConfig cfg) : cfg_(cfg) {}

    // Feeds the rolling volatility estimator; call once per simulated event
    // regardless of whether the MM requotes that event.
    void observe_mid_price(double mid);

    struct QuoteRequest {
        std::vector<uint64_t> cancel_ids;
        bool place_bid = false;
        double bid_price = 0.0;
        uint64_t bid_qty = 0;
        bool place_ask = false;
        double ask_price = 0.0;
        uint64_t ask_qty = 0;
        double quoted_spread = 0.0;  // ask_price - bid_price, for logging/tracking
    };

    // Computes the next desired quote pair given the current mid price.
    // Pure w.r.t. external state: reads current inventory/volatility, does
    // not mutate anything. The caller is responsible for actually
    // cancelling/submitting orders and reporting the outcome back via
    // register_new_quote / on_quote_cancelled.
    QuoteRequest plan_requote(double mid_price) const;

    void on_quote_cancelled(uint64_t id);

    // Registers a newly submitted quote so subsequent fills against it can
    // be attributed back to this market maker. `queue_position` should be
    // the position returned by MatchingEngine::submit_limit_order (0 if it
    // executed immediately as an aggressor). `qty` is the full quantity
    // submitted (not just what ended up resting); process_trade() below
    // will shrink it down as fills for `id` arrive.
    void register_new_quote(Side side, uint64_t id, double price, uint64_t queue_position, double spread,
                             uint64_t qty);

    bool owns_order(uint64_t id) const { return tracked_.count(id) != 0; }

    // Inspects a trade and, if either side of it belongs to this market
    // maker, updates cash/inventory and records a FillSample. No-op if
    // neither side is one of this MM's tracked orders.
    void process_trade(const Trade& trade, uint64_t event_index, double mid_at_fill);

    double cash() const { return cash_; }
    int64_t inventory() const { return inventory_; }
    double pnl(double mark_mid) const { return cash_ + static_cast<double>(inventory_) * mark_mid; }
    const std::vector<FillSample>& fill_samples() const { return fill_samples_; }

private:
    struct TrackedQuote {
        Side side;
        uint64_t queue_position;
        double quoted_spread;
        uint64_t qty_remaining;
    };

    MarketMakerConfig cfg_;
    double cash_ = 0.0;
    int64_t inventory_ = 0;

    std::optional<uint64_t> live_bid_id_;
    std::optional<uint64_t> live_ask_id_;
    std::unordered_map<uint64_t, TrackedQuote> tracked_;

    std::deque<double> mid_window_;
    std::vector<FillSample> fill_samples_;

    double realized_vol() const;
    void apply_fill(uint64_t order_id, TrackedQuote& q, Side owned_role, double price, uint64_t qty,
                     uint64_t event_index, double mid_at_fill);
};

}  // namespace lob
