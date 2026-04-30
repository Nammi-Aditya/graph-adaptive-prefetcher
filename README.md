# Graph-Adaptive Prefetching in ChampSim

This repository contains a custom ChampSim prefetcher called **graph_adaptive**.

The project is inspired by the research paper **“Graph Prefetching Using Data Structure Knowledge”**. The original paper proposes a hardware prefetcher for graph workloads such as BFS on CSR graphs. However, the exact paper implementation requires actual graph data-structure values such as `workList`, `vertexList`, `edgeList`, and `visited`.

Standard ChampSim traces do not expose these loaded data values. They mainly provide memory addresses, instruction pointers, and cache metadata. Therefore, this project implements a **ChampSim-compatible adaptation** inspired by the paper, rather than an exact reproduction.

---

## Problem Statement

Modern processors are much faster than main memory. When data is not available in cache, the CPU stalls waiting for memory. This is especially problematic for graph-like and irregular workloads because memory accesses are not always sequential.

Traditional prefetchers may either:

- miss irregular patterns,
- issue too many useless prefetches,
- increase cache pollution,
- increase memory traffic.

The goal of this project is to improve performance by reducing cache misses while keeping prefetch traffic and cache pollution controlled.

---

## Existing Solution

The reference paper proposes a graph-aware hardware prefetcher using CSR data-structure knowledge.

CSR graph traversal commonly uses:

- `workList`
- `vertexList`
- `edgeList`
- `visited`

The original paper prefetcher follows dependent graph accesses such as:

```text
visited[edgeList[vertexList[workList[n + offset]]]]
```

This is powerful because the prefetcher knows the graph data structures and can use returned data values to generate future prefetches.

---

## Limitation in ChampSim

The exact paper implementation is difficult in standard ChampSim traces because ChampSim traces do not expose the actual loaded values from memory.

For example, the paper needs values such as:

```text
workList[n]
vertexList[v]
edgeList[e]
visited[v]
```

But standard ChampSim traces mainly expose:

```text
instruction pointer
memory address
cache hit/miss information
cache fill information
```

Because of this, this project implements a trace-compatible prefetcher based on observed address behavior.

---

## Proposed Method: graph_adaptive

The proposed `graph_adaptive` prefetcher combines:

1. **PC-based stream detection**
2. **Page-level signature/delta prediction**
3. **Pollution-aware throttling**
4. **L2C-level prefetching with L1D prefetching disabled**

The design tries to be more selective than a simple next-line prefetcher.

---

## How graph_adaptive Works

On every cache access, the prefetcher:

1. Gets the current instruction pointer and memory line.
2. Tracks per-PC access history.
3. Detects stable stream or stride patterns.
4. Updates page-level signature history.
5. Predicts future cache lines using learned deltas.
6. Checks duplicate and distance filters.
7. Issues a prefetch only when confidence is sufficient.
8. Tracks useful and unused prefetches.
9. Reduces prefetching aggressiveness when pollution is high.

Simplified pseudocode:

```text
On cache access:
    get PC and cache line

    update PC-local stride history

    if repeated stride is detected:
        prefetch future stream lines

    update page-level signature

    if signature has confident delta:
        predict next line

    if prefetch accuracy is low or pollution is high:
        reduce prefetch degree

    issue prefetch only if:
        not duplicate
        not too far
        confidence is enough
```

---

## Repository Structure

```text
graph-adaptive-prefetcher/
│
├── README.md
├── .gitignore
│
├── prefetcher/
│   └── graph_adaptive/
│       ├── graph_adaptive.cc
│       └── graph_adaptive.h
│
├── configs/
│   ├── champsim_config_no_pf.json
│   ├── champsim_config_next_line.json
│   ├── champsim_config_sppdev.json
│   └── champsim_config_graph_adaptive.json
│
├── results/
│   ├── results_omnetpp874_no_pf.txt
│   ├── results_omnetpp874_next_line.txt
│   ├── results_omnetpp874_sppdev.txt
│   └── results_omnetpp874_graph_adaptive.txt
│
├── scripts/
│
└── docs/
```

---

## Simulator

This project uses **ChampSim**, an open-source trace-based microarchitecture simulator.

Simulator link:

```text
https://github.com/ChampSim/ChampSim
```

---

## Benchmark Traces

The experiments use public ChampSim benchmark traces from the DPC3/SPEC CPU trace repository.

Trace directory:

```text
https://dpc3.compas.cs.stonybrook.edu/champsim-traces/speccpu/
```

Traces used/considered in this project:

- `620.omnetpp_s-874B.champsimtrace.xz`
- `620.omnetpp_s-141B.champsimtrace.xz`
- `445.gobmk-2B.champsimtrace.xz`
- `401.bzip2-7B.champsimtrace.xz`

The detailed result table in this repository focuses on:

```text
620.omnetpp_s-874B.champsimtrace.xz
```

---

## Experimental Setup

Simulator:

```text
ChampSim
```

Trace used for detailed comparison:

```text
620.omnetpp_s-874B.champsimtrace.xz
```

Warmup instructions:

```text
1,000,000
```

Simulation instructions:

```text
5,000,000
```

Compared configurations:

1. No prefetcher
2. next_line
3. SPPDev
4. graph_adaptive

Metrics measured:

- IPC
- Speedup vs no prefetcher
- L2C load misses
- LLC load misses
- L2C prefetches issued
- Useful prefetches
- Useless prefetches
- Cache miss latency

---

## Results on 620.omnetpp_s-874B

| Prefetcher | IPC | Speedup vs No PF | L2C Load Misses | LLC Load Misses | L2C Prefetches Issued |
|---|---:|---:|---:|---:|---:|
| No prefetcher | 0.2800 | 1.0000x | 56,639 | 43,843 | 0 |
| next_line | 0.2853 | 1.0189x | 49,177 | 34,809 | 85,157 |
| SPPDev | 0.2822 | 1.0079x | 56,478 | 39,250 | 81,710 |
| graph_adaptive | 0.2854 | 1.0193x | 51,920 | 35,908 | 39,991 |

---

## Key Observations

### 1. IPC Improvement

`graph_adaptive` achieved the highest IPC among the tested configurations:

```text
No prefetcher  : 0.2800
next_line      : 0.2853
SPPDev         : 0.2822
graph_adaptive : 0.2854
```

Compared with no prefetching, graph_adaptive gives:

```text
Speedup = 0.2854 / 0.2800 = 1.0193x
```

So the speedup is approximately:

```text
1.93%
```

---

### 2. Comparison with next_line

`next_line` gives better raw miss reduction:

```text
next_line L2C load misses      = 49,177
graph_adaptive L2C load misses = 51,920

next_line LLC load misses      = 34,809
graph_adaptive LLC load misses = 35,908
```

However, `graph_adaptive` issues much fewer prefetches:

```text
next_line L2C prefetches      = 85,157
graph_adaptive L2C prefetches = 39,991
```

Prefetch traffic reduction compared with next_line:

```text
(85,157 - 39,991) / 85,157 × 100 ≈ 53%
```

So graph_adaptive achieves similar or slightly better IPC with about 53% fewer prefetches.

---

### 3. Comparison with SPPDev

`graph_adaptive` outperforms SPPDev in IPC:

```text
SPPDev IPC         = 0.2822
graph_adaptive IPC = 0.2854
```

It also has fewer L2C load misses and fewer LLC load misses than SPPDev:

```text
SPPDev L2C load misses         = 56,478
graph_adaptive L2C load misses = 51,920

SPPDev LLC load misses         = 39,250
graph_adaptive LLC load misses = 35,908
```

---

## Main Conclusion

The proposed `graph_adaptive` prefetcher does not outperform the original graph prefetcher reported in the paper. The paper’s design achieves much higher speedups because it uses explicit CSR graph data-structure knowledge and can generate dependent prefetches using returned data values.

However, compared with ChampSim baseline prefetchers, `graph_adaptive` is competitive.

On `620.omnetpp_s-874B`, it achieves:

- highest IPC among tested configurations,
- better IPC than SPPDev,
- slightly better IPC than next_line,
- about 53% fewer L2C prefetches than next_line.

The main contribution is a better performance-to-prefetch-traffic trade-off.

---

## How to Use

Clone ChampSim:

```bash
git clone https://github.com/ChampSim/ChampSim.git
cd ChampSim
```

Copy the custom prefetcher into ChampSim:

```bash
cp -r /path/to/graph-adaptive-prefetcher/prefetcher/graph_adaptive ./prefetcher/
```

Copy the required config file:

```bash
cp /path/to/graph-adaptive-prefetcher/configs/champsim_config_graph_adaptive.json .
```

Build ChampSim:

```bash
./config.sh champsim_config_graph_adaptive.json
make -j$(nproc)
```

Download the benchmark trace from:

```text
https://dpc3.compas.cs.stonybrook.edu/champsim-traces/speccpu/
```

Run the simulation:

```bash
./bin/champsim \
--warmup-instructions 1000000 \
--simulation-instructions 5000000 \
620.omnetpp_s-874B.champsimtrace.xz
```

---

## Running All Compared Configurations

No prefetcher:

```bash
./config.sh champsim_config_no_pf.json
make -j$(nproc)
./bin/champsim \
--warmup-instructions 1000000 \
--simulation-instructions 5000000 \
620.omnetpp_s-874B.champsimtrace.xz
```

next_line:

```bash
./config.sh champsim_config_next_line.json
make -j$(nproc)
./bin/champsim \
--warmup-instructions 1000000 \
--simulation-instructions 5000000 \
620.omnetpp_s-874B.champsimtrace.xz
```

SPPDev:

```bash
./config.sh champsim_config_sppdev.json
make -j$(nproc)
./bin/champsim \
--warmup-instructions 1000000 \
--simulation-instructions 5000000 \
620.omnetpp_s-874B.champsimtrace.xz
```

graph_adaptive:

```bash
./config.sh champsim_config_graph_adaptive.json
make -j$(nproc)
./bin/champsim \
--warmup-instructions 1000000 \
--simulation-instructions 5000000 \
620.omnetpp_s-874B.champsimtrace.xz
```

---

## Files Written for This Project

The main files written/modified for this project are:

```text
prefetcher/graph_adaptive/graph_adaptive.cc
prefetcher/graph_adaptive/graph_adaptive.h
configs/champsim_config_graph_adaptive.json
configs/champsim_config_no_pf.json
configs/champsim_config_next_line.json
configs/champsim_config_sppdev.json
```

---

## Notes

Large benchmark traces are not included in this repository. They should be downloaded separately from the DPC3 trace repository.

This repository includes result logs for verification where available.

---

## References

- Graph Prefetching Using Data Structure Knowledge, Sam Ainsworth and Timothy M. Jones
- ChampSim Simulator: https://github.com/ChampSim/ChampSim
- DPC3/SPEC CPU ChampSim Traces: https://dpc3.compas.cs.stonybrook.edu/champsim-traces/speccpu/
