#include "NoiseTraderGenerator.hpp"

#include <algorithm>

#include "Util.hpp"

namespace lob {

NoiseTraderGenerator::NoiseTraderGenerator(NoiseTraderConfig cfg, std::mt19937_64& rng)
    : cfg_(cfg),
      rng_(rng),
      price_offset_dist_(cfg.price_offset_geometric_p),
      qty_dist_(cfg.min_qty, cfg.max_qty) {}

double NoiseTraderGenerator::effective_market_buy_rate() const {
    if (regime_ == Regime::TrendUp) return cfg_.market_buy_rate * cfg_.trend_multiplier;
    if (regime_ == Regime::TrendDown) return cfg_.market_buy_rate / cfg_.trend_multiplier;
    return cfg_.market_buy_rate;
}

double NoiseTraderGenerator::effective_market_sell_rate() const {
    if (regime_ == Regime::TrendDown) return cfg_.market_sell_rate * cfg_.trend_multiplier;
    if (regime_ == Regime::TrendUp) return cfg_.market_sell_rate / cfg_.trend_multiplier;
    return cfg_.market_sell_rate;
}

void NoiseTraderGenerator::maybe_transition_regime() {
    if (regime_ == Regime::Calm) {
        if (uniform01_(rng_) < cfg_.regime_switch_prob) {
            regime_ = (uniform01_(rng_) < 0.5) ? Regime::TrendUp : Regime::TrendDown;
        }
    } else {
        if (uniform01_(rng_) < cfg_.regime_revert_prob) {
            regime_ = Regime::Calm;
        }
    }
}

double NoiseTraderGenerator::current_total_rate() const {
    return cfg_.limit_buy_rate + cfg_.limit_sell_rate + effective_market_buy_rate() +
           effective_market_sell_rate() + cfg_.cancel_rate_per_order * static_cast<double>(live_ids_.size());
}

double NoiseTraderGenerator::sample_interarrival_time() {
    std::exponential_distribution<double> dist(current_total_rate());
    return dist(rng_);
}

void NoiseTraderGenerator::on_order_resting(uint64_t id) {
    if (id_index_.count(id)) return;
    id_index_[id] = live_ids_.size();
    live_ids_.push_back(id);
}

void NoiseTraderGenerator::on_order_removed(uint64_t id) {
    auto it = id_index_.find(id);
    if (it == id_index_.end()) return;
    size_t idx = it->second;
    size_t last = live_ids_.size() - 1;
    if (idx != last) {
        live_ids_[idx] = live_ids_[last];
        id_index_[live_ids_[idx]] = idx;
    }
    live_ids_.pop_back();
    id_index_.erase(it);
}

NoiseEventIntent NoiseTraderGenerator::sample_new_limit(double reference_mid_price, Side side) {
    NoiseEventIntent intent;
    intent.kind = NoiseEventKind::NewLimit;
    intent.side = side;
    const int offset_ticks = price_offset_dist_(rng_) + 1;  // >= 1 tick away from mid
    const double raw_price = (side == Side::Buy) ? reference_mid_price - offset_ticks * cfg_.tick_size
                                                  : reference_mid_price + offset_ticks * cfg_.tick_size;
    intent.price = round_to_tick(std::max(raw_price, cfg_.tick_size), cfg_.tick_size);
    intent.quantity = qty_dist_(rng_);
    return intent;
}

NoiseEventIntent NoiseTraderGenerator::sample_event(double reference_mid_price) {
    maybe_transition_regime();

    const double eff_market_buy = effective_market_buy_rate();
    const double eff_market_sell = effective_market_sell_rate();
    const double cancel_component = cfg_.cancel_rate_per_order * static_cast<double>(live_ids_.size());
    const double total =
        cfg_.limit_buy_rate + cfg_.limit_sell_rate + eff_market_buy + eff_market_sell + cancel_component;

    std::uniform_real_distribution<double> u(0.0, total);
    double r = u(rng_);

    if (r < cfg_.limit_buy_rate) return sample_new_limit(reference_mid_price, Side::Buy);
    r -= cfg_.limit_buy_rate;

    if (r < cfg_.limit_sell_rate) return sample_new_limit(reference_mid_price, Side::Sell);
    r -= cfg_.limit_sell_rate;

    if (r < eff_market_buy) {
        NoiseEventIntent intent;
        intent.kind = NoiseEventKind::NewMarket;
        intent.side = Side::Buy;
        intent.quantity = qty_dist_(rng_);
        return intent;
    }
    r -= eff_market_buy;

    if (r < eff_market_sell) {
        NoiseEventIntent intent;
        intent.kind = NoiseEventKind::NewMarket;
        intent.side = Side::Sell;
        intent.quantity = qty_dist_(rng_);
        return intent;
    }
    // Remaining probability mass is the cancel component; live_ids_ is
    // guaranteed non-empty here since cancel_component > 0 implies it.
    std::uniform_int_distribution<size_t> pick(0, live_ids_.size() - 1);
    NoiseEventIntent intent;
    intent.kind = NoiseEventKind::Cancel;
    intent.cancel_target_id = live_ids_[pick(rng_)];
    return intent;
}

}  // namespace lob
