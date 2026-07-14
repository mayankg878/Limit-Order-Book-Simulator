#include "BatchRunner.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <thread>

namespace lob {

BatchResult run_batch(const SimulatorConfig& base_cfg, size_t num_runs, uint64_t base_seed,
                       unsigned num_threads) {
    num_threads = std::max(1u, num_threads);
    num_threads = static_cast<unsigned>(std::min<size_t>(num_threads, std::max<size_t>(1, num_runs)));

    // Per-run mid-price histories (num_events doubles each) are only needed
    // transiently to compute markout costs for that run's fills; keeping
    // all of them alive at once for 10k+ runs would be gigabytes. Each
    // worker instead reduces its run down to a PNL scalar and a (small)
    // fill-cost vector before moving to the next run.
    std::vector<double> pnls(num_runs);
    std::vector<uint64_t> fill_counts(num_runs);
    std::vector<std::vector<FillCostRecord>> per_run_costs(num_runs);

    auto worker = [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            SimulatorConfig cfg = base_cfg;
            cfg.seed = base_seed + i;
            Simulator sim(cfg);
            SimResult r = sim.run();
            pnls[i] = r.final_pnl;
            fill_counts[i] = r.num_mm_fills;
            per_run_costs[i] = compute_fill_costs(r.mm_fill_samples, r.mid_history, base_cfg.markout_horizon);
        }
    };

    std::vector<std::thread> workers;
    const size_t chunk = (num_runs + num_threads - 1) / num_threads;
    for (unsigned t = 0; t < num_threads; ++t) {
        const size_t begin = t * chunk;
        const size_t end = std::min(num_runs, begin + chunk);
        if (begin >= end) break;
        workers.emplace_back(worker, begin, end);
    }
    for (auto& th : workers) th.join();

    BatchResult out;
    out.num_runs = num_runs;
    out.all_pnls = pnls;

    for (double p : pnls) {
        if (p > 0.0) out.num_positive++;
    }
    out.positive_fraction = num_runs > 0 ? static_cast<double>(out.num_positive) / num_runs : 0.0;

    const double sum = std::accumulate(pnls.begin(), pnls.end(), 0.0);
    out.mean_pnl = num_runs > 0 ? sum / num_runs : 0.0;

    double sq_sum = 0.0;
    for (double p : pnls) sq_sum += (p - out.mean_pnl) * (p - out.mean_pnl);
    out.stdev_pnl = num_runs > 1 ? std::sqrt(sq_sum / (num_runs - 1)) : 0.0;

    std::vector<double> sorted_pnls = pnls;
    std::sort(sorted_pnls.begin(), sorted_pnls.end());
    if (!sorted_pnls.empty()) {
        out.min_pnl = sorted_pnls.front();
        out.max_pnl = sorted_pnls.back();
        const size_t mid = sorted_pnls.size() / 2;
        out.median_pnl = (sorted_pnls.size() % 2 == 0) ? (sorted_pnls[mid - 1] + sorted_pnls[mid]) / 2.0
                                                         : sorted_pnls[mid];
    }

    uint64_t total_fills = std::accumulate(fill_counts.begin(), fill_counts.end(), uint64_t{0});
    out.mean_num_fills = num_runs > 0 ? static_cast<double>(total_fills) / num_runs : 0.0;

    for (auto& costs : per_run_costs) {
        out.all_fill_costs.insert(out.all_fill_costs.end(), costs.begin(), costs.end());
    }

    return out;
}

}  // namespace lob
