#pragma once

#include <cstdint>
#include <random>
#include <vector>

#include "MarketMaker.hpp"
#include "Metrics.hpp"
#include "NoiseTraderGenerator.hpp"

namespace lob {

struct SimulatorConfig {
    uint64_t num_events = 20000;    // number of background (noise-trader) events to simulate
    double initial_mid_price = 100.0;
    double tick_size = 0.01;
    uint64_t requote_interval = 8;  // MM cancels & replaces its quotes every N events
    uint64_t markout_horizon = 50;   // events after a fill used to measure adverse-selection markout
    uint64_t warmup_orders = 40;     // resting orders seeded on each side before the event loop starts

    NoiseTraderConfig noise;
    MarketMakerConfig mm;

    uint64_t seed = 1;
};

struct SimResult {
    double final_pnl = 0.0;
    double final_cash = 0.0;
    int64_t final_inventory = 0;
    uint64_t num_trades = 0;
    uint64_t num_mm_fills = 0;
    double elapsed_simulated_time = 0.0;
    std::vector<FillSample> mm_fill_samples;
    std::vector<double> mid_history;  // mid_history[i] = mid price recorded after event i
};

// Drives one full simulation run: seeds a resting book, then replays
// `num_events` Poisson-arrival background events (limit/market/cancel)
// interleaved with periodic market-maker requotes, recording everything
// needed to later compute P&L and adverse-selection statistics.
class Simulator {
public:
    explicit Simulator(SimulatorConfig cfg) : cfg_(cfg) {}

    SimResult run();

private:
    SimulatorConfig cfg_;
};

}  // namespace lob
