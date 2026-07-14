// Empirically measures how OrderBook insert/cancel cost scales with resting
// book size, to sanity-check the O(log n) design claim. Not run as part of
// the test suite (timing is inherently noisy on a shared machine) -- run
// manually via `./build/lob_bench` and inspect the printed table (see
// for_me_readme.md for a worked interpretation, including why real wall-clock
// timings show cache-hierarchy step jumps rather than a smooth log curve).
//
// Methodology: at each book-size checkpoint, run several repeated
// (insert-batch, cancel-batch) trials that keep the book size approximately
// constant, and report the median per-op time across trials -- this is far
// less noise-sensitive than a single timed pass, which is easily thrown off
// by scheduler jitter, page faults, or a GC-unrelated OS hiccup.
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <random>
#include <unordered_map>
#include <vector>

#include "MatchingEngine.hpp"
#include "OrderBook.hpp"
#include "Util.hpp"

using namespace lob;
using Clock = std::chrono::steady_clock;

namespace {

struct LiveOrderSet {
    std::vector<uint64_t> ids;
    std::unordered_map<uint64_t, size_t> index;

    void add(uint64_t id) {
        index[id] = ids.size();
        ids.push_back(id);
    }
    uint64_t take_random(std::mt19937_64& rng) {
        std::uniform_int_distribution<size_t> pick(0, ids.size() - 1);
        size_t idx = pick(rng);
        uint64_t id = ids[idx];
        size_t last = ids.size() - 1;
        ids[idx] = ids[last];
        index[ids[idx]] = idx;
        ids.pop_back();
        index.erase(id);
        return id;
    }
    size_t size() const { return ids.size(); }
};

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

}  // namespace

int main() {
    std::mt19937_64 rng(42);
    std::uniform_real_distribution<double> price_dist(90.0, 110.0);
    std::uniform_int_distribution<uint64_t> qty_dist(1, 10);

    OrderBook book;
    MatchingEngine engine(book);
    LiveOrderSet live;
    uint64_t next_id = 1;

    auto insert_random_order = [&]() {
        const uint64_t id = next_id++;
        const Side side = (id % 2 == 0) ? Side::Buy : Side::Sell;
        const double price = round_to_tick(price_dist(rng), 0.01);
        Order o(id, side, OrderType::Limit, price, qty_dist(rng), 0);
        book.add_limit_order(o);
        live.add(id);
    };

    const std::vector<size_t> checkpoints = {1000, 5000, 25000, 125000, 625000, 3125000};
    const int trials_per_checkpoint = 7;
    size_t current = 0;

    std::cout << std::left << std::setw(12) << "book_size" << std::setw(20) << "median_insert_ns"
               << std::setw(20) << "median_cancel_ns" << std::setw(22) << "median_mktorder_ns" << "\n";

    for (size_t target : checkpoints) {
        // Grow to the checkpoint size first (untimed batch growth is fine;
        // only the steady-state per-op cost at this size is measured below).
        while (current < target) {
            insert_random_order();
            ++current;
        }

        const size_t batch = std::max<size_t>(1000, std::min<size_t>(20000, current / 20));
        std::vector<double> insert_ns_samples, cancel_ns_samples, market_ns_samples;

        for (int trial = 0; trial < trials_per_checkpoint; ++trial) {
            const auto t0 = Clock::now();
            for (size_t i = 0; i < batch; ++i) insert_random_order();
            const auto t1 = Clock::now();
            insert_ns_samples.push_back(
                std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(batch));

            const auto t2 = Clock::now();
            for (size_t i = 0; i < batch; ++i) {
                uint64_t id = live.take_random(rng);
                book.cancel_order(id);
            }
            const auto t3 = Clock::now();
            cancel_ns_samples.push_back(
                std::chrono::duration<double, std::nano>(t3 - t2).count() / static_cast<double>(batch));
            // Net book size is unchanged each trial (batch inserted, batch cancelled).

            // Single-unit market orders each consume (at most) one resting
            // order's quantity at the best price -- the single-level-match
            // case of the O(log n) matching claim (a market order that
            // sweeps k levels costs O(k log n); see for_me_readme.md).
            const auto t4 = Clock::now();
            for (size_t i = 0; i < batch; ++i) {
                Order mo(next_id++, Side::Buy, OrderType::Market, 0.0, 1, 0);
                std::vector<Trade> trades;
                engine.submit_market_order(mo, trades);
            }
            const auto t5 = Clock::now();
            market_ns_samples.push_back(
                std::chrono::duration<double, std::nano>(t5 - t4).count() / static_cast<double>(batch));
        }

        std::cout << std::left << std::setw(12) << target << std::setw(20) << std::fixed
                   << std::setprecision(1) << median(insert_ns_samples) << std::setw(20)
                   << median(cancel_ns_samples) << std::setw(22) << median(market_ns_samples) << "\n";
    }

    return 0;
}
