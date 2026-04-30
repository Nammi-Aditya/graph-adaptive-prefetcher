# Graph-Adaptive Prefetching in ChampSim

This project implements a custom ChampSim prefetcher called `graph_adaptive`.

The design is inspired by the paper **Graph Prefetching Using Data Structure Knowledge**, but it is not an exact reproduction of the paper. The original paper requires CSR graph data-structure values such as `workList`, `vertexList`, `edgeList`, and `visited`. Standard ChampSim traces do not expose these loaded values, so this project implements a trace-compatible adaptation.

## Proposed Method

`graph_adaptive` combines:

1. PC-based stream detection
2. Page-level signature/delta prediction
3. Pollution-aware throttling
4. L2C-level prefetching with L1D prefetching disabled

## Simulator

ChampSim simulator:

https://github.com/ChampSim/ChampSim

## Benchmark Traces

Public DPC3/SPEC CPU ChampSim traces:

https://dpc3.compas.cs.stonybrook.edu/champsim-traces/speccpu/

Benchmarks/traces used in this project:

- `620.omnetpp_s-874B.champsimtrace.xz`
- `620.omnetpp_s-141B.champsimtrace.xz`
- `445.gobmk-2B.champsimtrace.xz`
- `401.bzip2-7B.champsimtrace.xz`

These traces were used to evaluate different prefetcher configurations such as:

- No prefetcher
- next_line
- SPPDev
- graph_adaptive

Main trace used:

- `620.omnetpp_s-874B.champsimtrace.xz`

## Results on 620.omnetpp_s-874B

| Prefetcher | IPC | Speedup vs No PF | L2C Load Misses | LLC Load Misses | L2C Prefetches Issued |
|---|---:|---:|---:|---:|---:|
| No prefetcher | 0.2800 | 1.0000x | 56,639 | 43,843 | 0 |
| next_line | 0.2853 | 1.0189x | 49,177 | 34,809 | 85,157 |
| SPPDev | 0.2822 | 1.0079x | 56,478 | 39,250 | 81,710 |
| graph_adaptive | 0.2854 | 1.0193x | 51,920 | 35,908 | 39,991 |

## Key Observation

`graph_adaptive` achieved the highest IPC on the tested trace and issued about 53% fewer L2C prefetches than `next_line`.

Although `next_line` achieved better raw miss reduction, `graph_adaptive` gave a better performance-to-prefetch-traffic trade-off.

## How to Use

Copy the prefetcher folder into ChampSim:

```bash
cp -r prefetcher/graph_adaptive /path/to/ChampSim/prefetcher/
