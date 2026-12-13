# Performance budgets

Targets from the Milestone 1 plan. WS6 turns these into a CI gate that runs
the benchmarks on release builds and fails on regressions.

| What | Budget | Measured by |
| --- | --- | --- |
| Frame, 1 view, 16 chunks view distance, 1080p, mid-range GPU | GPU < 5 ms (144+ fps) | demo scene + Tracy |
| Frame, 2-4 split-screen views, 8-12 chunks each | 60 fps | demo scene |
| Steam Deck, 800p, 1 view, 8 chunks | 60 fps | demo scene |
| Mesh one typical surface chunk (greedy + AO), 1 thread | < 100 us (busy hillside, caves: < 150 us) | `BM_MeshTerrain*`; gated in CI by `perf.meshing_budget` (release builds; MSVC at 3x, see benchmarks/CMakeLists.txt) |
| Generate one chunk, 1 thread | < 150 us | `BM_GenerateChunk` |
| Sim tick, 4 players, 1 server | < 5 ms (of 33 ms) | server stats |
| Block edit visible after click (local) | next frame | integration test |
| Chunk upload to GPU per frame | <= 64 chunks, no stall | renderer stats |
| Heap allocations per frame in steady state | 0 on hot paths | allocation counter (WS6) |
