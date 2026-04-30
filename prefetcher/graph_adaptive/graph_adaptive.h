#ifndef PREFETCHER_GRAPH_ADAPTIVE_H
#define PREFETCHER_GRAPH_ADAPTIVE_H

#include <array>
#include <cstdint>
#include <deque>
#include <unordered_map>
#include <unordered_set>

#include "address.h"
#include "modules.h"

// Graph-Adaptive Throttled Prefetcher for ChampSim's current module API.
// Recommended level: L2C first. It reduces miss latency while avoiding L1 pollution.
//
// Idea:
//   1) PC-local stride/stream detector: strong for CSR edge-list scans and normal streams.
//   2) Lightweight signature-pattern predictor: SPP-like page-local delta correlation.
//   3) Accuracy/pollution throttle: dynamically changes degree and suppresses risky prefetches.
//
// This is intentionally trace-compatible: ChampSim traces normally do not expose loaded data values,
// so a true CSR data-structure prefetcher cannot compute visited[edgeList[vertexList[workList[n]]]]
// without simulator/benchmark instrumentation.

class graph_adaptive : public champsim::modules::prefetcher {
public:
  using prefetcher::prefetcher;

  void prefetcher_initialize();

  uint32_t prefetcher_cache_operate(champsim::address addr,
                                    champsim::address ip,
                                    uint8_t cache_hit,
                                    bool useful_prefetch,
                                    access_type type,
                                    uint32_t metadata_in);

  uint32_t prefetcher_cache_fill(champsim::address addr,
                                 long set,
                                 long way,
                                 uint8_t prefetch,
                                 champsim::address evicted_addr,
                                 uint32_t metadata_in);

  void prefetcher_final_stats();

private:
  static constexpr std::size_t PC_TABLE_SIZE = 1024;
  static constexpr std::size_t PATTERN_TABLE_SIZE = 4096;
  static constexpr std::size_t PAGE_TRACKER_MAX = 4096;
  static constexpr std::size_t RECENT_MAX = 16384;
  static constexpr std::size_t PF_CACHE_TRACK_MAX = 16384;

  static constexpr uint64_t PAGE_BLOCKS = 64;        // 4 KiB page / 64 B line
  static constexpr uint32_t SIG_MASK = PATTERN_TABLE_SIZE - 1;
  static constexpr int MAX_DELTA = 63;               // page-local safety limit
  static constexpr int MIN_CONF = 5;

  struct PCEntry {
    bool valid = false;
    uint64_t tag = 0;
    uint64_t last_line = 0;
    int last_delta = 0;
    uint8_t stride_conf = 0;
    uint8_t stream_conf = 0;
  };

  struct PageEntry {
    uint64_t last_offset = 0;
    uint32_t signature = 0;
  };

  struct DeltaCand {
    int delta = 0;
    uint8_t conf = 0;
  };

  struct PatternEntry {
    std::array<DeltaCand, 4> cand{};
  };

  struct PFInfo {
    bool used = false;
  };

  std::array<PCEntry, PC_TABLE_SIZE> pc_table{};
  std::array<PatternEntry, PATTERN_TABLE_SIZE> pattern_table{};

  std::unordered_map<uint64_t, PageEntry> page_tracker;
  std::deque<uint64_t> page_fifo;

  std::unordered_map<uint64_t, PFInfo> pf_in_cache;
  std::deque<uint64_t> pf_cache_fifo;

  std::unordered_set<uint64_t> recent_pf;
  std::deque<uint64_t> recent_fifo;

  uint64_t accesses = 0;
  uint64_t issued = 0;
  uint64_t useful = 0;
  uint64_t duplicate_suppressed = 0;
  uint64_t pollution_evictions = 0;
  uint64_t stream_issued = 0;
  uint64_t signature_issued = 0;

  static uint64_t line_id(champsim::address addr);
  static champsim::address make_addr(uint64_t line);
  static uint64_t pc_tag(champsim::address ip);
  static uint32_t hash_sig(uint32_t sig, int delta);

  PCEntry& get_pc(champsim::address ip);
  void update_pattern(uint32_t signature, int delta);
  int best_delta(uint32_t signature) const;
  unsigned dynamic_degree() const;
  bool should_issue(uint64_t current_line, uint64_t pf_line) const;
  bool issue_prefetch(uint64_t current_line, uint64_t pf_line, uint32_t metadata_in, bool from_stream);
  void remember_recent(uint64_t line);
  void trim_tracking();
};

#endif
