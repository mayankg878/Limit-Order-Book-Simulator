#include <algorithm>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <thread>

#include "BatchRunner.hpp"
#include "Simulator.hpp"

using namespace lob;

namespace {

std::map<std::string, std::string> parse_args(int argc, char** argv) {
    std::map<std::string, std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind("--", 0) != 0) continue;
        auto eq = arg.find('=');
        if (eq == std::string::npos) {
            args[arg.substr(2)] = "1";
        } else {
            args[arg.substr(2, eq - 2)] = arg.substr(eq + 1);
        }
    }
    return args;
}

template <typename T>
T get_or(const std::map<std::string, std::string>& args, const std::string& key, T def);

template <>
std::string get_or<std::string>(const std::map<std::string, std::string>& args, const std::string& key,
                                 std::string def) {
    auto it = args.find(key);
    return it == args.end() ? def : it->second;
}

template <>
uint64_t get_or<uint64_t>(const std::map<std::string, std::string>& args, const std::string& key,
                           uint64_t def) {
    auto it = args.find(key);
    return it == args.end() ? def : std::stoull(it->second);
}

void print_usage() {
    std::cout << "Usage: lob_sim --mode=single|batch [options]\n"
              << "  --mode=single         run one simulation and print a summary\n"
              << "  --mode=batch          run many independent simulations and aggregate P&L stats\n"
              << "  --seed=N              RNG seed (single mode) / base seed (batch mode)\n"
              << "  --runs=N              number of runs for batch mode (default 10000)\n"
              << "  --threads=N           worker threads for batch mode (default hardware_concurrency)\n"
              << "  --events=N            background events per run (default 20000)\n"
              << "  --out=path.csv        write per-run P&L (batch) or fill records (single) to CSV\n"
              << "  --fillcosts=path.csv  (batch mode) write aggregated adverse-selection fill-cost records\n";
}

void run_single(const std::map<std::string, std::string>& args) {
    SimulatorConfig cfg;
    cfg.seed = get_or<uint64_t>(args, "seed", 1);
    cfg.num_events = get_or<uint64_t>(args, "events", cfg.num_events);

    Simulator sim(cfg);
    SimResult r = sim.run();

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "=== single-run summary (seed=" << cfg.seed << ") ===\n";
    std::cout << "events simulated       : " << cfg.num_events << "\n";
    std::cout << "elapsed simulated time : " << r.elapsed_simulated_time << "\n";
    std::cout << "total trades           : " << r.num_trades << "\n";
    std::cout << "market-maker fills     : " << r.num_mm_fills << "\n";
    std::cout << "final inventory        : " << r.final_inventory << "\n";
    std::cout << "final cash             : " << r.final_cash << "\n";
    std::cout << "final P&L              : " << r.final_pnl << "\n";

    auto costs = compute_fill_costs(r.mm_fill_samples, r.mid_history, cfg.markout_horizon);
    if (!costs.empty()) {
        double mean_cost = 0.0;
        for (auto& c : costs) mean_cost += c.cost;
        mean_cost /= costs.size();
        std::cout << "mean adverse-selection cost per fill (horizon=" << cfg.markout_horizon
                  << " events): " << mean_cost << "  (n=" << costs.size() << ")\n";
    }

    std::string out = get_or<std::string>(args, "out", "");
    if (!out.empty()) {
        std::ofstream f(out);
        f << "queue_position,quoted_spread,cost\n";
        for (auto& c : costs) {
            f << c.queue_position << "," << c.quoted_spread << "," << c.cost << "\n";
        }
        std::cout << "wrote " << costs.size() << " fill-cost records to " << out << "\n";
    }
}

void print_bucketed_costs(const std::vector<FillCostRecord>& costs) {
    if (costs.empty()) {
        std::cout << "no fill-cost samples collected\n";
        return;
    }

    // Bucket by queue position at placement: 0, 1, 2, 3+.
    std::map<int, std::pair<double, size_t>> by_queue;  // bucket -> (sum, count)
    for (auto& c : costs) {
        int bucket = static_cast<int>(std::min<uint64_t>(c.queue_position, 3));
        by_queue[bucket].first += c.cost;
        by_queue[bucket].second += 1;
    }
    std::cout << "\nadverse-selection cost by queue position at placement:\n";
    for (auto& [bucket, agg] : by_queue) {
        std::string label = bucket == 3 ? "3+" : std::to_string(bucket);
        std::cout << "  position " << label << " : mean cost = " << std::fixed << std::setprecision(5)
                   << (agg.first / agg.second) << "  (n=" << agg.second << ")\n";
    }

    // Bucket by quoted spread quartile. Spread values are heavily tied (the
    // spread only takes a handful of distinct values driven by the discrete
    // volatility regime), so a value-threshold quartile split can leave a
    // bucket empty; assigning by sorted-rank position avoids that.
    std::vector<size_t> order(costs.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return costs[a].quoted_spread < costs[b].quoted_spread; });

    std::map<int, std::pair<double, size_t>> by_spread;
    for (size_t rank = 0; rank < order.size(); ++rank) {
        int bucket = static_cast<int>(rank * 4 / order.size());
        bucket = std::min(bucket, 3);
        const auto& c = costs[order[rank]];
        by_spread[bucket].first += c.cost;
        by_spread[bucket].second += 1;
    }
    std::cout << "\nadverse-selection cost by quoted-spread quartile (Q1..Q4, narrowest..widest):\n";
    for (auto& [bucket, agg] : by_spread) {
        std::cout << "  Q" << (bucket + 1) << " : mean cost = " << std::fixed << std::setprecision(5)
                   << (agg.first / agg.second) << "  (n=" << agg.second << ")\n";
    }
}

void run_batch(const std::map<std::string, std::string>& args) {
    SimulatorConfig cfg;
    cfg.num_events = get_or<uint64_t>(args, "events", cfg.num_events);

    size_t num_runs = static_cast<size_t>(get_or<uint64_t>(args, "runs", 10000));
    uint64_t base_seed = get_or<uint64_t>(args, "seed", 1);
    unsigned threads = static_cast<unsigned>(
        get_or<uint64_t>(args, "threads", std::max(1u, std::thread::hardware_concurrency())));

    std::cout << "running " << num_runs << " independent simulations (" << cfg.num_events
              << " events each) across " << threads << " threads...\n";

    BatchResult res = run_batch(cfg, num_runs, base_seed, threads);

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "\n=== batch summary (" << res.num_runs << " runs) ===\n";
    std::cout << "positive P&L runs : " << res.num_positive << " / " << res.num_runs << "  ("
              << (res.positive_fraction * 100.0) << "%)\n";
    std::cout << "mean P&L          : " << res.mean_pnl << "\n";
    std::cout << "median P&L        : " << res.median_pnl << "\n";
    std::cout << "stdev P&L         : " << res.stdev_pnl << "\n";
    std::cout << "min / max P&L     : " << res.min_pnl << " / " << res.max_pnl << "\n";
    std::cout << "mean fills / run  : " << res.mean_num_fills << "\n";

    print_bucketed_costs(res.all_fill_costs);

    std::string out = get_or<std::string>(args, "out", "");
    if (!out.empty()) {
        std::ofstream f(out);
        f << "pnl\n";
        for (double p : res.all_pnls) f << p << "\n";
        std::cout << "\nwrote " << res.all_pnls.size() << " per-run P&L values to " << out << "\n";
    }

    std::string fillcosts_out = get_or<std::string>(args, "fillcosts", "");
    if (!fillcosts_out.empty()) {
        std::ofstream f(fillcosts_out);
        f << "queue_position,quoted_spread,cost\n";
        for (const auto& c : res.all_fill_costs) {
            f << c.queue_position << "," << c.quoted_spread << "," << c.cost << "\n";
        }
        std::cout << "wrote " << res.all_fill_costs.size() << " fill-cost records to " << fillcosts_out
                   << "\n";
    }
}

}  // namespace

int main(int argc, char** argv) {
    auto args = parse_args(argc, argv);
    std::string mode = get_or<std::string>(args, "mode", "single");

    if (mode == "single") {
        run_single(args);
    } else if (mode == "batch") {
        run_batch(args);
    } else {
        print_usage();
        return 1;
    }
    return 0;
}
