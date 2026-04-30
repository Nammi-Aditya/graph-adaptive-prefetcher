#include "graph_adaptive.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>

uint64_t graph_adaptive::line_id(champsim::address addr)
{
  return champsim::block_number{addr}.to<uint64_t>();
}

champsim::address graph_adaptive::make_addr(uint64_t line)
{
  return champsim::address{champsim::block_number{line}};
}

uint64_t graph_adaptive::pc_tag(champsim::address ip)
{
  return ip.to<uint64_t>();
}

uint32_t graph_adaptive::hash_sig(uint32_t sig, int delta)
{
  // Small signed delta hash. Good enough for ChampSim experiments and hardware-friendly.
  uint32_t d = static_cast<uint32_t>(delta & 0x7f);
  return ((sig << 3) ^ (sig >> 2) ^ d) & SIG_MASK;
}

void graph_adaptive::prefetcher_initialize()
{
  std::cout << "GRAPH_ADAPTIVE: PC-stream + page-signature + pollution throttle prefetcher\n";
}

graph_adaptive::PCEntry& graph_adaptive::get_pc(champsim::address ip)
{
  const uint64_t tag = pc_tag(ip);
  const std::size_t idx = (tag ^ (tag >> 9) ^ (tag >> 17)) % PC_TABLE_SIZE;
  auto& e = pc_table[idx];
  if (!e.valid || e.tag != tag) {
    e = PCEntry{};
    e.valid = true;
    e.tag = tag;
  }
  return e;
}

void graph_adaptive::update_pattern(uint32_t signature, int delta)
{
  if (delta == 0 || delta < -MAX_DELTA || delta > MAX_DELTA)
    return;

  auto& pe = pattern_table[signature];
  int free_idx = -1;
  int min_idx = 0;

  for (int i = 0; i < 4; ++i) {
    if (pe.cand[i].delta == delta) {
      pe.cand[i].conf = static_cast<uint8_t>(std::min<int>(255, pe.cand[i].conf + 8));
      // Age competitors slightly. This reduces pollution when phase changes.
      for (int j = 0; j < 4; ++j)
        if (j != i && pe.cand[j].conf > 0)
          pe.cand[j].conf--;
      return;
    }
    if (pe.cand[i].conf == 0 && free_idx < 0)
      free_idx = i;
    if (pe.cand[i].conf < pe.cand[min_idx].conf)
      min_idx = i;
  }

  int repl = (free_idx >= 0) ? free_idx : min_idx;
  pe.cand[repl].delta = delta;
  pe.cand[repl].conf = 8;
}

int graph_adaptive::best_delta(uint32_t signature) const
{
  const auto& pe = pattern_table[signature];
  int best = 0;
  uint8_t best_conf = 0;

  for (const auto& c : pe.cand) {
    if (c.delta != 0 && c.conf > best_conf) {
      best = c.delta;
      best_conf = c.conf;
    }
  }

  if (best_conf < MIN_CONF)
    return 0;
  return best;
}

unsigned graph_adaptive::dynamic_degree() const
{
  if (issued < 256)
    return 2; // warm-up cautiously

  const double acc = static_cast<double>(useful) / static_cast<double>(issued);
  const double poll = static_cast<double>(pollution_evictions) / static_cast<double>(issued + 1);

  // Pollution-first throttling. These thresholds are intentionally conservative.
  if (acc < 0.20 || poll > 0.35)
    return 1;
  if (acc < 0.45 || poll > 0.20)
    return 2;
  if (acc < 0.70)
    return 3;
  return 4;
}

bool graph_adaptive::should_issue(uint64_t current_line, uint64_t pf_line) const
{
  if (pf_line == current_line)
    return false;

  // Avoid very far speculative prefetches. They are usually bad on graph/random traces.
  const int64_t dist = static_cast<int64_t>(pf_line) - static_cast<int64_t>(current_line);
  if (dist > 512 || dist < -512)
    return false;

  if (recent_pf.find(pf_line) != recent_pf.end())
    return false;

  return true;
}

void graph_adaptive::remember_recent(uint64_t line)
{
  if (recent_pf.insert(line).second)
    recent_fifo.push_back(line);

  while (recent_fifo.size() > RECENT_MAX) {
    recent_pf.erase(recent_fifo.front());
    recent_fifo.pop_front();
  }
}

bool graph_adaptive::issue_prefetch(uint64_t current_line, uint64_t pf_line, uint32_t metadata_in, bool from_stream)
{
  if (!should_issue(current_line, pf_line)) {
    duplicate_suppressed++;
    return false;
  }

  bool ok = prefetch_line(make_addr(pf_line), true, metadata_in);
  if (ok) {
    issued++;
    if (from_stream)
      stream_issued++;
    else
      signature_issued++;
    remember_recent(pf_line);
  }
  return ok;
}

void graph_adaptive::trim_tracking()
{
  while (page_tracker.size() > PAGE_TRACKER_MAX && !page_fifo.empty()) {
    page_tracker.erase(page_fifo.front());
    page_fifo.pop_front();
  }

  while (pf_in_cache.size() > PF_CACHE_TRACK_MAX && !pf_cache_fifo.empty()) {
    pf_in_cache.erase(pf_cache_fifo.front());
    pf_cache_fifo.pop_front();
  }
}

uint32_t graph_adaptive::prefetcher_cache_operate(champsim::address addr,
                                                  champsim::address ip,
                                                  uint8_t cache_hit,
                                                  bool useful_prefetch,
                                                  access_type type,
                                                  uint32_t metadata_in)
{
  (void)cache_hit;
  (void)useful_prefetch;
  (void)type;

  accesses++;
  const uint64_t line = line_id(addr);

  // If a demand later touches a prefetched line before eviction, count it as useful.
  auto pf_it = pf_in_cache.find(line);
  if (pf_it != pf_in_cache.end() && !pf_it->second.used) {
    pf_it->second.used = true;
    useful++;
  }

  const unsigned degree = dynamic_degree();

  // 1) PC-local stride/stream detector.
  auto& pc = get_pc(ip);
  if (pc.last_line != 0) {
    const int64_t raw_delta64 = static_cast<int64_t>(line) - static_cast<int64_t>(pc.last_line);
    const int delta = (raw_delta64 > 4096) ? 4096 : (raw_delta64 < -4096 ? -4096 : static_cast<int>(raw_delta64));

    if (delta == pc.last_delta && delta != 0 && std::abs(delta) <= MAX_DELTA) {
      pc.stride_conf = static_cast<uint8_t>(std::min<int>(255, pc.stride_conf + 16));
    } else {
      if (pc.stride_conf > 4)
        pc.stride_conf -= 4;
      else
        pc.stride_conf = 0;
      pc.last_delta = delta;
    }

    // For CSR graph kernels, edge-list scans look like stable +1 or small positive strides.
    if (pc.stride_conf >= 24 && pc.last_delta != 0 && std::abs(pc.last_delta) <= MAX_DELTA) {
      const unsigned stream_degree = std::min<unsigned>(degree + 1, 5);
      for (unsigned d = 1; d <= stream_degree; ++d) {
        const uint64_t pf_line = static_cast<uint64_t>(static_cast<int64_t>(line) + static_cast<int64_t>(pc.last_delta) * static_cast<int64_t>(d));
        issue_prefetch(line, pf_line, metadata_in, true);
      }
    }
  }
  pc.last_line = line;

  // 2) Lightweight SPP-like page signature predictor.
  const uint64_t page = line / PAGE_BLOCKS;
  const uint64_t offset = line % PAGE_BLOCKS;

  auto it = page_tracker.find(page);
  if (it == page_tracker.end()) {
    page_tracker.emplace(page, PageEntry{offset, 0});
    page_fifo.push_back(page);
    trim_tracking();
    return metadata_in;
  }

  PageEntry& pg = it->second;
  int delta = static_cast<int>(offset) - static_cast<int>(pg.last_offset);

  if (delta != 0) {
    update_pattern(pg.signature, delta);
    uint32_t sig = hash_sig(pg.signature, delta);

    uint64_t pred_line = line;
    uint32_t pred_sig = sig;
    for (unsigned d = 0; d < degree; ++d) {
      int pd = best_delta(pred_sig);
      if (pd == 0)
        break;

      const int64_t next = static_cast<int64_t>(pred_line) + static_cast<int64_t>(pd);
      if (next < 0)
        break;

      pred_line = static_cast<uint64_t>(next);
      if (!issue_prefetch(line, pred_line, metadata_in, false))
        break;

      pred_sig = hash_sig(pred_sig, pd);
    }

    pg.signature = sig;
    pg.last_offset = offset;
  }

  return metadata_in;
}

uint32_t graph_adaptive::prefetcher_cache_fill(champsim::address addr,
                                               long set,
                                               long way,
                                               uint8_t prefetch,
                                               champsim::address evicted_addr,
                                               uint32_t metadata_in)
{
  (void)addr;
  (void)set;
  (void)way;

  const uint64_t ev_line = line_id(evicted_addr);
  auto ev = pf_in_cache.find(ev_line);
  if (ev != pf_in_cache.end()) {
    if (!ev->second.used)
      pollution_evictions++;
    pf_in_cache.erase(ev);
  }

  if (prefetch) {
    const uint64_t fill_line = line_id(addr);
    pf_in_cache[fill_line] = PFInfo{};
    pf_cache_fifo.push_back(fill_line);
  }

  trim_tracking();
  return metadata_in;
}

void graph_adaptive::prefetcher_final_stats()
{
  const double acc = issued ? static_cast<double>(useful) / static_cast<double>(issued) : 0.0;
  const double poll = issued ? static_cast<double>(pollution_evictions) / static_cast<double>(issued) : 0.0;

  std::cout << "GRAPH_ADAPTIVE stats\n";
  std::cout << "  accesses:              " << accesses << "\n";
  std::cout << "  prefetches issued:     " << issued << "\n";
  std::cout << "  useful demand touches: " << useful << "\n";
  std::cout << "  accuracy proxy:        " << acc << "\n";
  std::cout << "  pollution evictions:   " << pollution_evictions << "\n";
  std::cout << "  pollution proxy:       " << poll << "\n";
  std::cout << "  duplicate suppressed:  " << duplicate_suppressed << "\n";
  std::cout << "  stream issued:         " << stream_issued << "\n";
  std::cout << "  signature issued:      " << signature_issued << "\n";
}
