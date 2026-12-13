#!/usr/bin/env python3
"""Benchmark CI gate (WS6).

Compares a Google Benchmark JSON run against
  * absolute budgets from benchmarks/budgets.json (docs/performance-budgets.md), and
  * optionally a baseline run of the base branch built on the same machine.

Fails (exit 1) when a benchmark is over its budget, or slower than the baseline
by more than its allowed regression. Run the benchmarks with repetitions so the
median is used:

    dc_benchmarks --benchmark_repetitions=5 --benchmark_report_aggregates_only=true \
                  --benchmark_out=current.json --benchmark_out_format=json
    bench_gate.py --budgets benchmarks/budgets.json --current cur.json [--current cur2.json] [--baseline base.json ...]

Writes a Markdown table to --summary (e.g. $GITHUB_STEP_SUMMARY) when given.
"""

from __future__ import annotations

import argparse
import json
import sys
from dataclasses import dataclass

_TO_NS = {"ns": 1.0, "us": 1e3, "ms": 1e6, "s": 1e9}


def load_medians(path: str) -> dict[str, float]:
    """Benchmark name -> median real time in ns (falls back to the mean, then to single runs)."""
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    picked: dict[str, tuple[int, float]] = {}  # name -> (priority, ns)
    priority = {"median": 0, "mean": 1, None: 2}
    for b in data.get("benchmarks", []):
        if b.get("error_occurred"):
            continue
        agg = b.get("aggregate_name") if b.get("run_type") == "aggregate" else None
        if agg not in priority:
            continue
        name = b.get("run_name") or b["name"]
        ns = float(b["real_time"]) * _TO_NS[b.get("time_unit", "ns")]
        p = priority[agg]
        if agg is None and name in picked and picked[name][0] == p:
            ns = min(ns, picked[name][1])  # several plain runs: keep the fastest
        if name not in picked or p <= picked[name][0]:
            picked[name] = (p, ns)
    return {k: v[1] for k, v in picked.items()}


@dataclass
class Row:
    name: str
    current_ns: float
    baseline_ns: float | None
    budget_ns: float | None
    max_regression: float
    problems: list[str]


def fmt_ns(ns: float | None) -> str:
    if ns is None:
        return "-"
    for unit, scale in (("s", 1e9), ("ms", 1e6), ("us", 1e3)):
        if ns >= scale:
            return f"{ns / scale:.2f} {unit}"
    return f"{ns:.0f} ns"


def evaluate(budgets: dict, current: dict[str, float], baseline: dict[str, float] | None) -> list[Row]:
    default_regression = float(budgets.get("default_max_regression", 0.10))
    noise_floor_ns = float(budgets.get("noise_floor_ns", 0.0))
    entries: dict = budgets.get("benchmarks", {})
    rows: list[Row] = []

    for name in sorted(entries.keys() | current.keys()):
        cfg = entries.get(name, {})
        budget_ns = cfg.get("budget_ns")
        max_reg = float(cfg.get("max_regression", default_regression))
        cur = current.get(name)
        base = baseline.get(name) if baseline else None
        problems: list[str] = []

        if cur is None:
            if cfg.get("required", False):
                rows.append(Row(name, float("nan"), base, budget_ns, max_reg, ["missing from this run"]))
            continue
        if budget_ns is not None and cur > float(budget_ns):
            problems.append(f"over budget ({fmt_ns(cur)} > {fmt_ns(float(budget_ns))})")
        # regression_from_ns: compare against the base only once the base is a
        # real implementation. A WS0 stub (e.g. an empty mesher, ~2 ns) is not
        # a baseline, so the PR that replaces it is held to its budget alone.
        if base is not None and base > 0 and base >= float(cfg.get("regression_from_ns", 0.0)):
            change = cur / base - 1.0
            if change > max_reg and (cur - base) > noise_floor_ns:
                problems.append(f"{change:+.1%} vs base (allowed {max_reg:+.0%})")
        rows.append(Row(name, cur, base, budget_ns, max_reg, problems))
    return rows


def render_markdown(rows: list[Row], has_baseline: bool) -> str:
    lines = ["### Benchmark gate", ""]
    head = "| Benchmark | Median | Base | Change | Budget | Result |"
    lines += [head, "|---|---:|---:|---:|---:|---|"]
    for r in rows:
        change = "-"
        if r.baseline_ns and r.current_ns == r.current_ns:  # not NaN
            change = f"{r.current_ns / r.baseline_ns - 1.0:+.1%}"
        result = "FAIL: " + "; ".join(r.problems) if r.problems else "ok"
        lines.append(
            f"| `{r.name}` | {fmt_ns(r.current_ns)} | {fmt_ns(r.baseline_ns)} | {change} | "
            f"{fmt_ns(r.budget_ns)} | {result} |"
        )
    if not has_baseline:
        lines += ["", "_No baseline run: only absolute budgets were checked._"]
    return "\n".join(lines) + "\n"


def fastest(paths: list[str]) -> dict[str, float] | None:
    """Per benchmark, the fastest median across several runs (None when no paths)."""
    merged: dict[str, float] | None = None
    for path in paths:
        run = load_medians(path)
        if merged is None:
            merged = dict(run)
        else:
            for name, ns in run.items():
                merged[name] = min(ns, merged.get(name, ns))
    return merged


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--budgets", required=True)
    ap.add_argument("--current", action="append", required=True,
                    help="this change's run; repeat to take the fastest median of several runs")
    ap.add_argument("--baseline", action="append", default=[],
                    help="base branch run; repeat to take the fastest median of several runs")
    ap.add_argument("--summary", help="append the Markdown table to this file")
    args = ap.parse_args(argv)

    with open(args.budgets, encoding="utf-8") as f:
        budgets = json.load(f)
    # Same treatment for both sides: the fastest median over the given runs.
    current = fastest(args.current) or {}
    baseline = fastest(args.baseline)
    if not current:
        print("bench_gate: no benchmark results in", args.current, file=sys.stderr)
        return 1

    rows = evaluate(budgets, current, baseline)
    table = render_markdown(rows, baseline is not None)
    print(table)
    if args.summary:
        with open(args.summary, "a", encoding="utf-8") as f:
            f.write(table)

    failed = [r for r in rows if r.problems]
    if failed:
        print(f"bench_gate: {len(failed)} benchmark(s) failed", file=sys.stderr)
        return 1
    print(f"bench_gate: {len(rows)} benchmark(s) ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
