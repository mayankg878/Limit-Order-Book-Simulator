#pragma once

#include <cstdint>
#include <vector>

#include "Metrics.hpp"
#include "Simulator.hpp"

namespace lob {

struct BatchResult {
    size_t num_runs = 0;
    size_t num_positive = 0;
    double positive_fraction = 0.0;
    double mean_pnl = 0.0;
    double stdev_pnl = 0.0;
    double median_pnl = 0.0;
    double min_pnl = 0.0;
    double max_pnl = 0.0;
    double mean_num_fills = 0.0;

    std::vector<double> all_pnls;
    std::vector<FillCostRecord> all_fill_costs;  // aggregated adverse-selection samples across all runs
};

// Runs `num_runs` independent simulations (each with its own RNG seed
// derived from `base_seed`), in parallel across `num_threads` worker
// threads, and aggregates the results. Each run is fully independent -
// there is no shared mutable state between runs other than each thread's
// pre-assigned output slice, so this requires no locking.
BatchResult run_batch(const SimulatorConfig& base_cfg, size_t num_runs, uint64_t base_seed,
                       unsigned num_threads);

}  // namespace lob
