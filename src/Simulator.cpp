#include "Simulator.hpp"

#include <algorithm>

#include "MatchingEngine.hpp"
#include "OrderBook.hpp"
#include "Util.hpp"

namespace lob {

namespace {

// Applies a trade's consequences to the market maker and to the noise
// trader's live-order bookkeeping. Shared by every code path that can
// produce trades (noise limit/market orders, MM quote placement).
void route_trades(const std::vector<Trade>& trades, MarketMaker& mm, NoiseTraderGenerator& noise_gen,
                   uint64_t event_index, double mid_now) {
    for (const auto& t : trades) {
        mm.process_trade(t, event_index, mid_now);
        if (t.resting_order_filled) {
            noise_gen.on_order_removed(t.resting_order_id);
        }
    }
}

}  // namespace

SimResult Simulator::run() {
    std::mt19937_64 rng(cfg_.seed);
    OrderBook book;
    MatchingEngine engine(book);
    NoiseTraderGenerator noise_gen(cfg_.noise, rng);
    MarketMaker mm(cfg_.mm);

    uint64_t next_id = 1;
    double last_known_mid = cfg_.initial_mid_price;

    // --- warm-up: seed resting liquidity symmetrically around the initial
    // mid price so the book is never empty when the event loop starts. ---
    {
        std::uniform_int_distribution<uint64_t> qty_dist(cfg_.noise.min_qty, cfg_.noise.max_qty);
        for (uint64_t i = 0; i < cfg_.warmup_orders; ++i) {
            const Side side = (i % 2 == 0) ? Side::Buy : Side::Sell;
            const uint64_t level = i / 2 + 1;
            const double raw = (side == Side::Buy) ? cfg_.initial_mid_price - level * cfg_.tick_size
                                                     : cfg_.initial_mid_price + level * cfg_.tick_size;
            const double price = round_to_tick(raw, cfg_.tick_size);
            const uint64_t id = next_id++;
            Order order(id, side, OrderType::Limit, price, qty_dist(rng), 0);
            std::vector<Trade> trades;  // symmetric seeding around mid never crosses
            auto pos = engine.submit_limit_order(order, trades);
            if (pos.has_value()) noise_gen.on_order_resting(id);
        }
    }

    SimResult result;
    result.mid_history.reserve(cfg_.num_events);

    for (uint64_t event_index = 0; event_index < cfg_.num_events; ++event_index) {
        // --- periodic market-maker requote ---
        if (event_index % cfg_.requote_interval == 0) {
            const double mid = book.mid_price().value_or(last_known_mid);
            auto req = mm.plan_requote(mid);

            for (uint64_t cid : req.cancel_ids) {
                engine.cancel_order(cid);
                mm.on_quote_cancelled(cid);
            }

            if (req.place_bid) {
                const uint64_t id = next_id++;
                Order order(id, Side::Buy, OrderType::Limit, req.bid_price, req.bid_qty, event_index);
                std::vector<Trade> trades;
                auto pos = engine.submit_limit_order(order, trades);
                mm.register_new_quote(Side::Buy, id, req.bid_price, pos.value_or(0), req.quoted_spread,
                                       req.bid_qty);
                const double mid_now = book.mid_price().value_or(last_known_mid);
                route_trades(trades, mm, noise_gen, event_index, mid_now);
                result.num_trades += trades.size();
            }
            if (req.place_ask) {
                const uint64_t id = next_id++;
                Order order(id, Side::Sell, OrderType::Limit, req.ask_price, req.ask_qty, event_index);
                std::vector<Trade> trades;
                auto pos = engine.submit_limit_order(order, trades);
                mm.register_new_quote(Side::Sell, id, req.ask_price, pos.value_or(0), req.quoted_spread,
                                       req.ask_qty);
                const double mid_now = book.mid_price().value_or(last_known_mid);
                route_trades(trades, mm, noise_gen, event_index, mid_now);
                result.num_trades += trades.size();
            }
        }

        // --- background Poisson order flow ---
        const double mid_for_noise = book.mid_price().value_or(last_known_mid);
        NoiseEventIntent intent = noise_gen.sample_event(mid_for_noise);

        switch (intent.kind) {
            case NoiseEventKind::NewLimit: {
                const uint64_t id = next_id++;
                Order order(id, intent.side, OrderType::Limit, intent.price, intent.quantity, event_index);
                std::vector<Trade> trades;
                auto pos = engine.submit_limit_order(order, trades);
                if (pos.has_value()) noise_gen.on_order_resting(id);
                const double mid_now = book.mid_price().value_or(last_known_mid);
                route_trades(trades, mm, noise_gen, event_index, mid_now);
                result.num_trades += trades.size();
                break;
            }
            case NoiseEventKind::NewMarket: {
                const uint64_t id = next_id++;
                Order order(id, intent.side, OrderType::Market, 0.0, intent.quantity, event_index);
                std::vector<Trade> trades;
                engine.submit_market_order(order, trades);
                const double mid_now = book.mid_price().value_or(last_known_mid);
                route_trades(trades, mm, noise_gen, event_index, mid_now);
                result.num_trades += trades.size();
                break;
            }
            case NoiseEventKind::Cancel: {
                if (engine.cancel_order(intent.cancel_target_id)) {
                    noise_gen.on_order_removed(intent.cancel_target_id);
                }
                break;
            }
            case NoiseEventKind::None:
                break;
        }

        result.elapsed_simulated_time += noise_gen.sample_interarrival_time();

        const double mid_final = book.mid_price().value_or(last_known_mid);
        last_known_mid = mid_final;
        result.mid_history.push_back(mid_final);
        mm.observe_mid_price(mid_final);
    }

    const double mark_mid = book.mid_price().value_or(last_known_mid);
    result.final_pnl = mm.pnl(mark_mid);
    result.final_cash = mm.cash();
    result.final_inventory = mm.inventory();
    result.num_mm_fills = mm.fill_samples().size();
    result.mm_fill_samples = mm.fill_samples();
    return result;
}

}  // namespace lob
