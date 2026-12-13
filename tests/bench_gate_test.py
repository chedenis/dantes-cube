#!/usr/bin/env python3
"""Self-test for tools/bench_gate.py (run by ctest as bench_gate.selftest)."""

import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import bench_gate  # noqa: E402


def run_json(entries):
    """entries: list of (name, median_ns) -> Google Benchmark JSON with aggregates."""
    benchmarks = []
    for name, ns in entries:
        for agg, t in (("mean", ns * 1.05), ("median", ns), ("stddev", 1.0)):
            benchmarks.append({"name": f"{name}_{agg}", "run_name": name, "run_type": "aggregate",
                               "aggregate_name": agg, "real_time": t / 1000.0, "time_unit": "us"})
    return {"context": {}, "benchmarks": benchmarks}


class BenchGateTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.budgets = {"default_max_regression": 0.10, "noise_floor_ns": 5,
                        "benchmarks": {"BM_A": {"budget_ns": 1000}, "BM_B": {"max_regression": 0.5},
                                       "BM_Req": {"required": True}}}

    def tearDown(self):
        self.dir.cleanup()

    def write(self, name, obj):
        path = os.path.join(self.dir.name, name)
        with open(path, "w", encoding="utf-8") as f:
            json.dump(obj, f)
        return path

    def gate(self, current, baseline=None):
        args = ["--budgets", self.write("budgets.json", self.budgets),
                "--current", self.write("cur.json", run_json(current))]
        if baseline is not None:
            args += ["--baseline", self.write("base.json", run_json(baseline))]
        return bench_gate.main(args)

    def test_uses_median_and_passes(self):
        self.assertEqual(self.gate([("BM_A", 900), ("BM_B", 100), ("BM_Req", 10)]), 0)
        medians = bench_gate.load_medians(self.write("x.json", run_json([("BM_A", 900)])))
        self.assertAlmostEqual(medians["BM_A"], 900.0)

    def test_over_budget_fails(self):
        self.assertEqual(self.gate([("BM_A", 1001), ("BM_Req", 10)]), 1)

    def test_regression_vs_baseline(self):
        base = [("BM_A", 500), ("BM_B", 100), ("BM_Req", 10)]
        self.assertEqual(self.gate([("BM_A", 540), ("BM_B", 100), ("BM_Req", 10)], base), 0)  # +8%
        self.assertEqual(self.gate([("BM_A", 600), ("BM_B", 100), ("BM_Req", 10)], base), 1)  # +20%
        self.assertEqual(self.gate([("BM_A", 500), ("BM_B", 140), ("BM_Req", 10)], base), 0)  # +40% < 50%
        self.assertEqual(self.gate([("BM_A", 500), ("BM_B", 160), ("BM_Req", 10)], base), 1)

    def test_several_baselines_use_the_fastest(self):
        args = ["--budgets", self.write("budgets.json", self.budgets),
                "--current", self.write("cur.json", run_json([("BM_A", 560), ("BM_Req", 10)])),
                "--baseline", self.write("b1.json", run_json([("BM_A", 600), ("BM_Req", 10)])),
                "--baseline", self.write("b2.json", run_json([("BM_A", 500), ("BM_Req", 10)]))]
        self.assertEqual(bench_gate.main(args), 1)  # +12% vs the faster base run
        args += ["--current", self.write("cur2.json", run_json([("BM_A", 520), ("BM_Req", 10)]))]
        self.assertEqual(bench_gate.main(args), 0)  # fastest current run is +4%

    def test_noise_floor_ignores_tiny_absolute_changes(self):
        base = [("BM_Tiny", 2), ("BM_Req", 10)]
        self.assertEqual(self.gate([("BM_Tiny", 4), ("BM_Req", 10)], base), 0)

    def test_regression_from_skips_a_stub_baseline(self):
        self.budgets["benchmarks"]["BM_Stub"] = {"budget_ns": 100000, "regression_from_ns": 1000}
        stub_base = [("BM_Stub", 2), ("BM_Req", 10)]
        self.assertEqual(self.gate([("BM_Stub", 18000), ("BM_Req", 10)], stub_base), 0)  # replaces the stub
        self.assertEqual(self.gate([("BM_Stub", 200000), ("BM_Req", 10)], stub_base), 1)  # budget still holds
        real_base = [("BM_Stub", 18000), ("BM_Req", 10)]
        self.assertEqual(self.gate([("BM_Stub", 25000), ("BM_Req", 10)], real_base), 1)  # +39% vs a real base

    def test_missing_required_benchmark_fails(self):
        self.assertEqual(self.gate([("BM_A", 10)]), 1)

    def test_new_benchmark_without_baseline_passes(self):
        self.assertEqual(self.gate([("BM_New", 10), ("BM_Req", 10)], [("BM_Req", 10)]), 0)


if __name__ == "__main__":
    unittest.main()
