# Performance budgets

Targets from the Milestone 1 plan. The `Benchmark gate` CI job enforces the
benchmark rows: it builds the PR and its base branch in Release on the same
runner, runs `dc_benchmarks` (5 repetitions, medians), and fails when a
benchmark is over its `budget_ns` or slower than the base by more than its
`max_regression` (15% by default, 50% for the noisier multi-threaded job
benchmarks). Budgets live in `benchmarks/budgets.json`; the checker is
`tools/bench_gate.py`. New benchmarks are gated against the base as soon as the
base has them; add a budget entry when the hot path has a target. A benchmark whose base is still a WS0 stub sets `regression_from_ns`, so
the PR that replaces the stub is held to its budget only (the comparison
resumes once the base is real).

Run it locally:

    cmake --preset system-deps-release && cmake --build --preset system-deps-release
    build/system-deps-release/bin/dc_benchmarks --benchmark_repetitions=5 \
        --benchmark_report_aggregates_only=true --benchmark_out=cur.json --benchmark_out_format=json
    python3 tools/bench_gate.py --budgets benchmarks/budgets.json --current cur.json

| What | Budget | Measured by |
| --- | --- | --- |
| Frame, 1 view, 16 chunks view distance, 1080p, mid-range GPU | GPU < 5 ms (144+ fps) | demo scene + Tracy |
| Frame, 2-4 split-screen views, 8-12 chunks each | 60 fps | demo scene |
| Steam Deck, 800p, 1 view, 8 chunks | 60 fps | demo scene |
| Mesh one typical surface chunk (greedy + AO), 1 thread | < 100 us (busy hillside, caves, lit: < 150 us) | `BM_MeshTerrain*`; gated in CI by `perf.meshing_budget` (release builds; MSVC at 3x, see benchmarks/CMakeLists.txt) |
| Generate one chunk, 1 thread | < 150 us | `BM_GenerateChunk` |
| Sim tick, 4 players, 1 server | < 5 ms (of 33 ms) | server stats |
| Block edit visible after click (local) | next frame | integration test |
| Chunk upload to GPU per frame | <= 64 chunks, no stall | renderer stats |
| Heap allocations per frame in steady state | 0 on hot paths | allocation counter (WS6, next) |
| Job round trip (submit + wait, 3 workers) | < 200 us, measured ~15 us | `BM_JobSubmitWait` |
| 32k-item `parallelFor`, 3 workers | < 500 us, measured ~10 us | `BM_JobParallelFor32k` |
| Creature tick, 200 creatures (AI, paths, movement) | < 1 ms, measured ~165 us | `BM_CreatureTick200` |
| One A* path, open field / maze (768-node cap) | < 100 us / < 2 ms, measured ~13 / ~470 us | `BM_PathfindOpenField`, `BM_PathfindMaze` |
| Pose 200 creature models into boxes (client) | < 300 us, measured ~46 us | `BM_PoseCreatures200` |
