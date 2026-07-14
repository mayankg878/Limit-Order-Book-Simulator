#include <catch2/catch.hpp>

#include <cmath>

#include "BatchRunner.hpp"
#include "Simulator.hpp"

using namespace lob;

namespace {
SimulatorConfig small_config() {
    SimulatorConfig cfg;
    cfg.num_events = 2000;
    cfg.warmup_orders = 40;
    cfg.requote_interval = 20;
    cfg.markout_horizon = 50;
    cfg.seed = 7;
    return cfg;
}
}  // namespace

TEST_CASE("a short simulation runs to completion without producing NaN/inf results", "[simulator]") {
    Simulator sim(small_config());
    SimResult r = sim.run();

    REQUIRE(std::isfinite(r.final_pnl));
    REQUIRE(std::isfinite(r.final_cash));
    REQUIRE(r.mid_history.size() == small_config().num_events);
    for (double m : r.mid_history) {
        REQUIRE(std::isfinite(m));
        REQUIRE(m > 0.0);
    }
    REQUIRE(r.num_trades > 0);       // background flow should generate some crosses
    REQUIRE(r.num_mm_fills <= r.num_trades);
}

TEST_CASE("same seed and config produce bit-identical results (deterministic RNG usage)", "[simulator]") {
    SimulatorConfig cfg = small_config();

    Simulator sim1(cfg);
    Simulator sim2(cfg);
    SimResult r1 = sim1.run();
    SimResult r2 = sim2.run();

    REQUIRE(r1.final_pnl == r2.final_pnl);
    REQUIRE(r1.num_trades == r2.num_trades);
    REQUIRE(r1.num_mm_fills == r2.num_mm_fills);
    REQUIRE(r1.mid_history == r2.mid_history);
}

TEST_CASE("different seeds produce different trajectories", "[simulator]") {
    SimulatorConfig cfg_a = small_config();
    SimulatorConfig cfg_b = small_config();
    cfg_b.seed = 8;

    Simulator sim_a(cfg_a);
    Simulator sim_b(cfg_b);
    SimResult r_a = sim_a.run();
    SimResult r_b = sim_b.run();

    REQUIRE(r_a.mid_history != r_b.mid_history);
}

TEST_CASE("fill-cost records only include fills with enough runway for the markout horizon",
          "[simulator]") {
    SimulatorConfig cfg = small_config();
    Simulator sim(cfg);
    SimResult r = sim.run();

    auto costs = compute_fill_costs(r.mm_fill_samples, r.mid_history, cfg.markout_horizon);
    for (const auto& f : r.mm_fill_samples) {
        REQUIRE(f.event_index < cfg.num_events);
    }
    REQUIRE(costs.size() <= r.mm_fill_samples.size());
}

TEST_CASE("run_batch aggregates independent runs and reports a positive-P&L fraction in [0,1]",
          "[simulator][batch]") {
    SimulatorConfig cfg = small_config();
    cfg.num_events = 1000;  // keep the batch test fast

    BatchResult res = run_batch(cfg, /*num_runs=*/50, /*base_seed=*/1, /*num_threads=*/4);

    REQUIRE(res.num_runs == 50);
    REQUIRE(res.all_pnls.size() == 50);
    REQUIRE(res.positive_fraction >= 0.0);
    REQUIRE(res.positive_fraction <= 1.0);
    REQUIRE(res.num_positive <= res.num_runs);
    REQUIRE(std::isfinite(res.mean_pnl));
    REQUIRE(std::isfinite(res.stdev_pnl));
}

TEST_CASE("run_batch results do not depend on the number of worker threads", "[simulator][batch]") {
    SimulatorConfig cfg = small_config();
    cfg.num_events = 500;

    BatchResult res1 = run_batch(cfg, 20, 1, 1);
    BatchResult res2 = run_batch(cfg, 20, 1, 8);

    REQUIRE(res1.all_pnls == res2.all_pnls);
}
