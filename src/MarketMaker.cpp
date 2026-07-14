#include "MarketMaker.hpp"

#include <cmath>
#include <numeric>

#include "Util.hpp"

namespace lob {

void MarketMaker::observe_mid_price(double mid) {
    mid_window_.push_back(mid);
    if (mid_window_.size() > cfg_.vol_window + 1) {
        mid_window_.pop_front();
    }
}

double MarketMaker::realized_vol() const {
    if (mid_window_.size() < 2) return 0.0;
    std::vector<double> returns;
    returns.reserve(mid_window_.size() - 1);
    for (size_t i = 1; i < mid_window_.size(); ++i) {
        returns.push_back(mid_window_[i] - mid_window_[i - 1]);
    }
    const double mean = std::accumulate(returns.begin(), returns.end(), 0.0) / returns.size();
    double sq_sum = 0.0;
    for (double r : returns) sq_sum += (r - mean) * (r - mean);
    return std::sqrt(sq_sum / returns.size());
}

MarketMaker::QuoteRequest MarketMaker::plan_requote(double mid_price) const {
    QuoteRequest req;
    if (live_bid_id_) req.cancel_ids.push_back(*live_bid_id_);
    if (live_ask_id_) req.cancel_ids.push_back(*live_ask_id_);

    const double sigma = realized_vol();
    const double reservation = mid_price - cfg_.inventory_skew_coeff * static_cast<double>(inventory_);
    const double half_spread = cfg_.base_half_spread + cfg_.volatility_spread_coeff * sigma;

    double bid = round_to_tick(reservation - half_spread, cfg_.tick_size);
    double ask = round_to_tick(reservation + half_spread, cfg_.tick_size);
    if (ask <= bid) ask = bid + cfg_.tick_size;
    bid = std::max(bid, cfg_.tick_size);

    req.quoted_spread = ask - bid;

    if (inventory_ + static_cast<int64_t>(cfg_.quote_size) <= cfg_.max_inventory) {
        req.place_bid = true;
        req.bid_price = bid;
        req.bid_qty = cfg_.quote_size;
    }
    if (inventory_ - static_cast<int64_t>(cfg_.quote_size) >= -cfg_.max_inventory) {
        req.place_ask = true;
        req.ask_price = ask;
        req.ask_qty = cfg_.quote_size;
    }
    return req;
}

void MarketMaker::on_quote_cancelled(uint64_t id) {
    tracked_.erase(id);
    if (live_bid_id_ && *live_bid_id_ == id) live_bid_id_.reset();
    if (live_ask_id_ && *live_ask_id_ == id) live_ask_id_.reset();
}

void MarketMaker::register_new_quote(Side side, uint64_t id, double price, uint64_t queue_position,
                                      double spread, uint64_t qty) {
    (void)price;
    if (qty == 0) return;
    tracked_[id] = TrackedQuote{side, queue_position, spread, qty};
    if (side == Side::Buy) {
        live_bid_id_ = id;
    } else {
        live_ask_id_ = id;
    }
}

void MarketMaker::apply_fill(uint64_t order_id, TrackedQuote& q, Side owned_role, double price,
                              uint64_t qty, uint64_t event_index, double mid_at_fill) {
    if (owned_role == Side::Buy) {
        cash_ -= price * static_cast<double>(qty);
        inventory_ += static_cast<int64_t>(qty);
    } else {
        cash_ += price * static_cast<double>(qty);
        inventory_ -= static_cast<int64_t>(qty);
    }

    FillSample sample;
    sample.event_index = event_index;
    sample.mm_side = owned_role;
    sample.fill_price = price;
    sample.mid_at_fill = mid_at_fill;
    sample.queue_position = q.queue_position;
    sample.quoted_spread = q.quoted_spread;
    fill_samples_.push_back(sample);

    if (qty >= q.qty_remaining) {
        tracked_.erase(order_id);
        if (live_bid_id_ && *live_bid_id_ == order_id) live_bid_id_.reset();
        if (live_ask_id_ && *live_ask_id_ == order_id) live_ask_id_.reset();
    } else {
        q.qty_remaining -= qty;
    }
}

void MarketMaker::process_trade(const Trade& trade, uint64_t event_index, double mid_at_fill) {
    const uint64_t buyer_id =
        (trade.aggressor_side == Side::Buy) ? trade.aggressor_order_id : trade.resting_order_id;
    const uint64_t seller_id =
        (trade.aggressor_side == Side::Buy) ? trade.resting_order_id : trade.aggressor_order_id;

    if (auto it = tracked_.find(buyer_id); it != tracked_.end()) {
        apply_fill(buyer_id, it->second, Side::Buy, trade.price, trade.quantity, event_index, mid_at_fill);
    }
    if (auto it = tracked_.find(seller_id); it != tracked_.end()) {
        apply_fill(seller_id, it->second, Side::Sell, trade.price, trade.quantity, event_index,
                   mid_at_fill);
    }
}

}  // namespace lob
