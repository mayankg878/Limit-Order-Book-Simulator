#!/usr/bin/env python3
"""Generates the P&L distribution and adverse-selection plots used in
README.md from the CSVs produced by `lob_sim --mode=batch`.

Usage:
    ./build/lob_sim --mode=batch --runs=10000 --events=20000 \
        --out=results/batch_pnls.csv --fillcosts=results/fill_costs.csv
    python3 scripts/plot_results.py
"""
import csv
import pathlib

import matplotlib.pyplot as plt
import numpy as np

ROOT = pathlib.Path(__file__).resolve().parent.parent
RESULTS = ROOT / "results"


def load_pnls():
    with open(RESULTS / "batch_pnls.csv") as f:
        reader = csv.DictReader(f)
        return np.array([float(row["pnl"]) for row in reader])


def load_fill_costs():
    queue_pos, spread, cost = [], [], []
    with open(RESULTS / "fill_costs.csv") as f:
        reader = csv.DictReader(f)
        for row in reader:
            queue_pos.append(int(row["queue_position"]))
            spread.append(float(row["quoted_spread"]))
            cost.append(float(row["cost"]))
    return np.array(queue_pos), np.array(spread), np.array(cost)


def plot_pnl_histogram(pnls):
    fig, ax = plt.subplots(figsize=(7, 4.5))
    ax.hist(pnls, bins=60, color="#3b82f6", edgecolor="white", linewidth=0.3)
    ax.axvline(0, color="#dc2626", linewidth=1.5, linestyle="--", label="break-even")
    pct_positive = 100.0 * np.mean(pnls > 0)
    ax.set_title(f"Market-maker P&L across {len(pnls):,} simulated runs\n"
                 f"positive in {pct_positive:.1f}% of runs (mean={pnls.mean():.2f}, "
                 f"median={np.median(pnls):.2f})")
    ax.set_xlabel("Final P&L per run")
    ax.set_ylabel("Number of runs")
    ax.legend()
    fig.tight_layout()
    fig.savefig(RESULTS / "pnl_histogram.png", dpi=150)
    print(f"wrote {RESULTS / 'pnl_histogram.png'}")


def plot_adverse_selection_by_queue(queue_pos, cost):
    buckets = [0, 1, 2, 3]
    labels = ["0", "1", "2", "3+"]
    means, sems = [], []
    for b in buckets:
        mask = (queue_pos == b) if b < 3 else (queue_pos >= 3)
        vals = cost[mask]
        means.append(vals.mean())
        sems.append(vals.std(ddof=1) / np.sqrt(len(vals)))

    fig, ax = plt.subplots(figsize=(6, 4.5))
    ax.bar(labels, means, yerr=sems, color="#f59e0b", capsize=4)
    ax.set_title("Adverse-selection cost by queue position at quote placement")
    ax.set_xlabel("Queue position (0 = front of book)")
    ax.set_ylabel("Mean markout cost per fill")
    fig.tight_layout()
    fig.savefig(RESULTS / "adverse_selection_by_queue.png", dpi=150)
    print(f"wrote {RESULTS / 'adverse_selection_by_queue.png'}")


def plot_adverse_selection_by_spread(spread, cost):
    order = np.argsort(spread)
    ranks = np.empty_like(order)
    ranks[order] = np.arange(len(order))
    quartile = np.minimum(ranks * 4 // len(order), 3)

    labels = ["Q1 (narrowest)", "Q2", "Q3", "Q4 (widest)"]
    means, sems = [], []
    for q in range(4):
        vals = cost[quartile == q]
        means.append(vals.mean())
        sems.append(vals.std(ddof=1) / np.sqrt(len(vals)))

    fig, ax = plt.subplots(figsize=(6, 4.5))
    ax.bar(labels, means, yerr=sems, color="#10b981", capsize=4)
    ax.set_title("Adverse-selection cost by quoted-spread quartile")
    ax.set_ylabel("Mean markout cost per fill")
    fig.tight_layout()
    fig.savefig(RESULTS / "adverse_selection_by_spread.png", dpi=150)
    print(f"wrote {RESULTS / 'adverse_selection_by_spread.png'}")


def main():
    pnls = load_pnls()
    plot_pnl_histogram(pnls)

    queue_pos, spread, cost = load_fill_costs()
    plot_adverse_selection_by_queue(queue_pos, cost)
    plot_adverse_selection_by_spread(spread, cost)


if __name__ == "__main__":
    main()
