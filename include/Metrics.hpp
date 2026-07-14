#pragma once

#include <cstdint>
#include <vector>

#include "Order.hpp"

namespace lob {

// One fill of a market-maker resting quote, captured at the moment it
// happens. `queue_position` and `quoted_spread` describe the quote as it
// was placed (not at fill time), since that is what the market maker
// actually controlled.
struct FillSample {
    uint64_t event_index = 0;
    Side mm_side = Side::Buy;  // direction the MM transacted: Buy = MM bought, Sell = MM sold
    double fill_price = 0.0;
    double mid_at_fill = 0.0;
    uint64_t queue_position = 0;
    double quoted_spread = 0.0;
};

// A fill sample enriched with its realized adverse-selection cost, computed
// once the post-fill mid-price path is known.
struct FillCostRecord {
    uint64_t queue_position = 0;
    double quoted_spread = 0.0;
    double cost = 0.0;  // positive = adverse selection cost to the market maker
};

// Computes the markout-based adverse selection cost for one fill:
//   cost = +/- (mid_at_fill - mid_future)
// where the sign is +1 for a MM buy fill and -1 for a MM sell fill. A
// positive cost means the mid price moved against the direction the MM just
// traded (it bought before the price fell, or sold before the price rose) --
// the standard "markout" definition of information / adverse-selection cost
// in market microstructure. `mid_future` is the mid price `horizon` events
// after the fill.
inline double adverse_selection_cost(const FillSample& fill, double mid_future) {
    const double signed_move = fill.mid_at_fill - mid_future;
    return fill.mm_side == Side::Buy ? signed_move : -signed_move;
}

// Converts raw fill samples into cost records using a per-event mid-price
// history (mid_history[i] = mid price recorded after event i). Fills for
// which event_index + horizon exceeds the available history are dropped
// (there is no future to look ahead into, and truncating avoids biasing the
// sample toward whatever partial data would otherwise be available).
inline std::vector<FillCostRecord> compute_fill_costs(const std::vector<FillSample>& fills,
                                                        const std::vector<double>& mid_history,
                                                        uint64_t horizon) {
    std::vector<FillCostRecord> out;
    out.reserve(fills.size());
    for (const auto& f : fills) {
        const uint64_t future_index = f.event_index + horizon;
        if (future_index >= mid_history.size()) continue;
        FillCostRecord rec;
        rec.queue_position = f.queue_position;
        rec.quoted_spread = f.quoted_spread;
        rec.cost = adverse_selection_cost(f, mid_history[future_index]);
        out.push_back(rec);
    }
    return out;
}

}  // namespace lob
