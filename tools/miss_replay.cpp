// renut-ultimate (2026-12-13, game-code idea 206): a trace of a game's memory accesses (a PC census build, logs/miss_trace.go;
// app/src/cpu/miss_census.h) run through the timing model of the Switch's caches again, with any set of prefetch rules: how
// many cycles each thread would take. A second a set and a core, so tools/prefetch_tune.py can try thousands.
//
//   clang++ -std=c++23 -O3 -Iapp/src tools/miss_replay.cpp -o miss_replay.exe
//   miss_replay TRACE.bin [TRACE.bin ...] --sets SETS [--ways 6] [--memory 160] [--l2 21] [--window 16] [--snoop 40] [--fills 10] [--far 8] [--jobs 16] [--loads SITE,SITE,...] [--drop THREAD,...]
//       a line a set: name, all cycles, the lines from the memory, and each thread's: cycles, those it waited for loads, for prefetches, its prefetches
//   miss_replay TRACE.bin [TRACE.bin ...] --sets SETS --census SITES OUT           the first set's waits, as the live census writes them
//   miss_replay TRACE.bin [TRACE.bin ...] --serve        the traces stay loaded: sets on the standard input, then a line "go" (their
//       lines, then "done") or "census|SITES|OUT" (the first set's), again and again (tools/prefetch_tune.py)
//
// SETS: "set NAME" and then its rules, a line each, as app/src/cpu/hot/prefetch_ahead.txt has them but with the site's number of
// the trace for the address: "<site> lines 64 128f", "<site> ahead 128", "<site> list <link> ...", "<site> array <step> ...", "<site> via <step> <field> ...", "<site> path2 <step> <f1> <f2> ...", path3,
// "<site> log <visits> <bits> ..." (what came that many visits later the last time), "<site> logat ..." (the same of the addresses themselves).
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "cpu/miss_model.h"

using namespace renut::miss;

struct Access {
  uint32_t ea, value, what;  // what: the site (20 bits), 1 << 20 a store, 2 << 20 the game's own prefetch, the thread << 24
};
struct Rule {
  enum Kind { kLines, kAhead, kList, kLog, kLogAt, kArray, kVia } kind;  // kVia: path2 and path3 too, with more fields
  int step = 0;
  std::vector<int> fields;
  int bits = 0;       // kLog, kLogAt: of its 2^bits words (step: how many visits ahead)
  int place = 0;      // in its set
  std::vector<std::pair<int, bool>> off;  // the offset, into the L2 only
};
// Where a look-ahead follows a guess (tools/prefetch_ahead.py, rex_pf_object_).
static bool Object(uint32_t p) { return p - 0xA0000000u < 0x5FD00000u && (p & 3) == 0; }
struct Set {
  std::string name;
  std::vector<std::pair<uint32_t, Rule>> rules;
};

// What a 32-bit word held at a moment of the trace, from the loads of it (the next one, or else the last one before).
struct Values {
  struct At {
    uint32_t ea, when, value;
    bool operator<(const At& o) const { return ea != o.ea ? ea < o.ea : when < o.when; }
  };
  std::vector<At> at;
  void Build(const std::vector<Access>& t) {
    at.reserve(t.size() / 3);
    for (size_t i = 0; i < t.size(); ++i)
      if (t[i].value) at.push_back({t[i].ea, uint32_t(i), t[i].value});
    std::sort(at.begin(), at.end());
  }
  uint32_t Get(uint32_t ea, uint32_t when) const {
    auto i = std::lower_bound(at.begin(), at.end(), At{ea, when, 0});
    if (i != at.end() && i->ea == ea) return i->value;
    if (i != at.begin() && (i - 1)->ea == ea) return (i - 1)->value;
    return 0;
  }
};

// The census's counts of one site (only with --census).
struct Line {
  uint16_t off = 0xFFFF;
  uint32_t by = 0;
  uint64_t misses = 0, lead = 0;
};
struct Site {
  uint64_t n = 0, l1 = 0, l2 = 0, stall = 0, regular = 0, gap = 0, gaps = 0, value_regular = 0, chained = 0, behind = 0;
  uint32_t last_ea = 0, last_when = 0, last_value = 0, link = 0, value_old = 0;
  int32_t step = 0, usual = 0, value_step = 0;  // usual: the distance between two visits that most had
  uint32_t usual_votes = 0;
  uint32_t parent = 0, parent_off = 0, parent_votes = 0, parent_tries = 0, parent_hits = 0;
  Line lines[32];
};
struct Tag {
  uint32_t site = 0;
  Pointers<uint32_t>::Source from{};
};
struct GuestThread {
  Thread<Tag> time;
  Pointers<uint32_t> pointers;
};

static void Count(Site& s, const Pointers<uint32_t>::Source& from, uint32_t by) {
  Line* low = &s.lines[0];
  for (Line& q : s.lines) {
    if (q.off == from.off && q.by == by) {
      ++q.misses;
      q.lead += from.lead;
      return;
    }
    if (q.misses < low->misses) low = &q;
  }
  *low = {uint16_t(from.off), by, low->misses + 1, from.lead * (low->misses + 1)};
}

// Lines another thread wrote last: the line is in that core's L1 and has to come from there (--snoop: what that takes more
// than an L2 hit). By line, the latest of those that share a place.
static uint64_t g_snoop = 40;
struct Writers {
  struct At {
    uint32_t line = 0xFFFFFFFFu;
    uint8_t thread = 0;
  };
  std::vector<At> at = std::vector<At>(1 << 18);
  At& Of(uint32_t line) { return at[(line * 0x9E3779B1u) >> 14]; }
};

struct Result {
  uint64_t fetched = 0, accesses[256]{}, cycles[256]{}, waited[256]{}, prefetch_waited[256]{}, prefetches[256]{};
};

static bool g_drop[256];               // threads left out (--drop): those that never wait, for a faster search
static std::vector<uint8_t> g_loads;  // by site: a store that is a load now (--loads: tools/silent_stores.py's)

static void Run(const std::vector<Access>& trace, const Values& values, uint32_t sites, const Set& set, int ways, Result& out, std::vector<Site>* census) {
  std::vector<std::vector<const Rule*>> at(sites + 1);
  for (const auto& r : set.rules)
    if (r.first <= sites) at[r.first].push_back(&r.second);
  auto l2 = std::make_unique<L2>();
  l2->ways = ways;
  std::vector<Stride> stride(sites + 1);
  std::unique_ptr<GuestThread> threads[256];
  Stride none;
  Writers writers;
  struct Log {  // a kLog rule's, as the game has it (rex_pf_log_), and where it lies (its lines take the caches' room too)
    std::vector<uint32_t> at, found;
    uint32_t ea = 0, w = 0, r = 0, missed = 0xFFFFFFF0u;
    Stride writes, reads;
  };
  std::vector<Log> logs(set.rules.size());
  uint32_t room = 0x10000000u;
  for (size_t k = 0; k < set.rules.size(); ++k)
    if (const Rule& r = set.rules[k].second; r.kind == Rule::kLog || r.kind == Rule::kLogAt) {
      logs[k].at.resize(size_t(1) << r.bits);
      logs[k].found.resize(size_t(1) << (r.bits - 3));
      logs[k].ea = room;
      room += (64u + (4u << r.bits) + (4u << (r.bits - 3)) + 63u) & ~63u;
    }
  for (size_t i = 0; i < trace.size(); ++i) {
    const Access& a = trace[i];
    const uint32_t site = a.what & 0xFFFFF, kind = (a.what >> 20 & 0xF) & ~uint32_t(site < g_loads.size() && g_loads[site]), th = a.what >> 24;
    if (!threads[th]) threads[th] = std::make_unique<GuestThread>();
    GuestThread& g = *threads[th];
    Thread<Tag>& t = g.time;
    if (kind & 2) {
      t.Prefetch(*l2, a.ea);
      t.Prefetch(*l2, a.ea + 64);
      continue;
    }
    ++out.accesses[th];
    t.Next([&](const Tag& l, uint64_t stood) {
      if (!census) return;
      (*census)[l.site].stall += stood;
      if (l.from.site) (*census)[l.from.site].behind += stood;
    });
    const auto Ask = [&](const Rule& r, uint32_t p, uint64_t when) {
      if (p < 0x10000u) return;
      for (const auto& [off, far] : r.off) far ? t.PrefetchFar(*l2, p + uint32_t(off), when) : t.Prefetch(*l2, p + uint32_t(off), when);
    };
    const auto Read = [&](uint32_t ea, uint64_t from) {  // the look-ahead's own load, its swap, its test
      t.cycles += 5;     // seven instructions: the tests, the swap, the sum
      const auto x = t.Access(*l2, none, ea, from);
      if (t.IsLate(x.ready)) t.Wait(x.ready, {});
      return x.ready;
    };
    for (const Rule* r : at[site])
      if (r->kind == Rule::kAhead) Ask(*r, a.ea, 0);
    for (const Rule* r : at[site])
      if (r->kind >= Rule::kArray && ((a.ea ^ (a.ea + uint32_t(r->step))) >> 12) == 0) {
        uint64_t when = Read(a.ea + uint32_t(r->step), 0);
        uint32_t p = values.Get(a.ea + uint32_t(r->step), uint32_t(i));
        bool there = true;
        for (const int f : r->fields) {
          if (!(there = Object(p))) break;
          when = Read(p + uint32_t(f), when);
          p = values.Get(p + uint32_t(f), uint32_t(i));
        }
        if (there) Ask(*r, p, when);
      }
    const auto Follow = [&](const Rule& rule, uint32_t p, uint64_t from) {
      Log& g = logs[size_t(rule.place)];
      const uint32_t m = uint32_t(g.at.size()) - 1, index = g.ea + 64 + 4 * (m + 1);
      t.cycles += 7;  // about eighteen instructions
      const auto state = t.Access(*l2, none, g.ea, 0);
      const auto was = t.Access(*l2, g.reads, g.ea + 64 + 4 * (g.r & m), state.ready);
      t.Access(*l2, g.writes, g.ea + 64 + 4 * (g.w & m), state.ready);
      if (t.IsLate(was.ready)) t.Wait(was.ready, {});
      const bool same = g.at[g.r & m] == p;
      if (same) ++g.r;
      if (!same || !(g.w & 7)) {
        t.cycles += 12;
        const uint32_t h = (p * 0x9E3779B1u) >> (35 - rule.bits);
        const auto f = t.Access(*l2, none, index + 4 * h, from);
        if (t.IsLate(f.ready)) t.Wait(f.ready, {});
        if (!same) {
          uint32_t d = 1;
          while (d < 8 && !(g.w - g.r > d && g.at[(g.r + d) & m] == p)) ++d;
          if (d < 8) {
            g.r += d + 1;
          } else {
            const uint32_t c = g.found[h];
            if (g.w - g.missed == 1 && g.w - c - 1 < m - 8 && g.at[c & m] == p) g.r = c + 1;
            g.missed = g.w;
          }
          if (g.w - g.r > m - 8) g.r = g.w - m / 2;
        }
        if (!(g.w & 7)) g.found[h] = g.w;
      }
      g.at[g.w++ & m] = p;
      Ask(rule, g.at[(g.r + uint32_t(rule.step) - 1) & m], was.ready);
    };
    for (const Rule* r : at[site])
      if (r->kind == Rule::kLogAt) Follow(*r, a.ea, 0);
    auto x = t.Access(*l2, stride[site], a.ea);
    const bool store = kind & 1;
    if (g_snoop) {
      Writers::At& w = writers.Of(a.ea >> 6);
      if (w.line == a.ea >> 6 && w.thread != th) {
        if (x.l1_miss && !x.l2_miss) x.ready += g_snoop;
        w.line = 0xFFFFFFFFu;     // now shared, or this thread's
      }
      if (store) {
        w = {a.ea >> 6, uint8_t(th)};
        for (int k = 0; k < 256 && (k < 16 || threads[k]); ++k)
          if (k != int(th) && threads[k]) threads[k]->time.Lose(a.ea >> 6);
      }
    }
    const bool late = !store && t.IsLate(x.ready);
    if (census) {
      Site& s = (*census)[site];
      ++s.n;
      s.l1 += x.l1_miss;
      s.l2 += x.l2_miss;
      Pointers<uint32_t>::Source from;
      if (late || x.l2_miss) from = g.pointers.Find(a.ea, t.now);
      if (from.site && !store && (x.l2_miss || x.ready > t.cycles + 2 * kL2Cycles)) Count((*census)[from.site], from, site);
      if (late) t.Wait(x.ready, {site, from});
    } else if (late) {
      t.Wait(x.ready, {site, {}});
    }
    if (!a.value) continue;
    if (late) t.Pointer(a.value);
    for (const Rule* r : at[site]) {
      if (r->kind == Rule::kLines) Ask(*r, a.value, x.ready);
      if (r->kind == Rule::kLog) Follow(*r, a.value, x.ready);
      if (r->kind == Rule::kList && Object(a.value)) Ask(*r, values.Get(a.value + uint32_t(r->step), uint32_t(i)), Read(a.value + uint32_t(r->step), x.ready));
    }
    if (!census) continue;
    Site& s = (*census)[site];
    const int32_t d = int32_t(a.ea - s.last_ea);
    if (d == s.step && d) ++s.regular;
    if (d == s.usual) ++s.usual_votes;
    else if (!s.usual_votes) s.usual = d, s.usual_votes = 1;
    else --s.usual_votes;
    s.step = d;
    s.last_ea = a.ea;
    if (const uint32_t link = a.ea - s.last_value; link < 4096) {
      if (link == s.link) ++s.chained;
      s.link = link;
    }
    if (const uint32_t gap = t.now - s.last_when; gap < 20000) s.gap += gap, ++s.gaps;
    s.last_when = t.now;
    if (const int32_t vd = int32_t(a.value - s.last_value); vd) {
      if (vd == s.value_step) ++s.value_regular, ++s.value_old;
      else if (!s.value_old) s.value_step = vd, s.value_old = 1, s.value_regular = 1;
      else --s.value_old;
    }
    s.last_value = a.value;
    if (a.value < 0x10000u || a.value >= 0xFFFF0000u) continue;
    ++s.parent_tries;
    if (const auto up = g.pointers.Find(a.ea, t.now); up.site) {
      if (up.site == s.parent && up.off == s.parent_off) ++s.parent_votes, ++s.parent_hits;
      else if (!s.parent_votes) s.parent = up.site, s.parent_off = up.off, s.parent_votes = s.parent_hits = 1;
      else --s.parent_votes;
    }
    g.pointers.Add(a.value, t.now, site);
  }
  for (int k = 0; k < 256; ++k)
    if (threads[k]) {
      const Thread<Tag>& t = threads[k]->time;
      out.cycles[k] += t.cycles;
      out.fetched += t.fetched;
      out.waited[k] += t.waited;
      out.prefetch_waited[k] += t.prefetch_waited;
      out.prefetches[k] += t.prefetches;
    }
}

// The sets up to the file's end, or to a line "go" or "census|SITES|OUT" (its parts in `order`; the paths may have spaces).
static std::vector<Set> ReadSets(std::FILE* f, std::vector<std::string>* order) {
  std::vector<Set> sets;
  static char line[1 << 16];
  while (std::fgets(line, sizeof line, f)) {
    if (order && !std::strncmp(line, "census|", 7)) {
      line[std::strcspn(line, "\r\n")] = 0;
      for (char* p = std::strtok(line, "|"); p; p = std::strtok(nullptr, "|")) order->push_back(p);
      break;
    }
    if (char* c = std::strchr(line, '#')) *c = 0;
    std::vector<char*> w;
    for (char* p = std::strtok(line, " \t\r\n"); p; p = std::strtok(nullptr, " \t\r\n")) w.push_back(p);
    if (w.empty()) continue;
    if (order && !std::strcmp(w[0], "go")) {
      order->push_back(w[0]);
      break;
    }
    if (!std::strcmp(w[0], "set")) {
      sets.push_back({w.size() > 1 ? w[1] : "", {}});
      continue;
    }
    if (sets.empty()) sets.push_back({"rules", {}});
    const std::string k = w.size() > 1 ? w[1] : "";
    Rule r{k == "lines" ? Rule::kLines : k == "ahead" ? Rule::kAhead : k == "list" ? Rule::kList : k == "array" ? Rule::kArray : k == "log" ? Rule::kLog : k == "logat" ? Rule::kLogAt : Rule::kVia};
    size_t x = 2;
    if (r.kind >= Rule::kList) r.step = std::atoi(w.at(x++));
    if (r.kind == Rule::kLog || r.kind == Rule::kLogAt) {
      r.step = std::clamp(r.step, 1, 16);
      r.bits = std::clamp(std::atoi(w.at(x++)), 6, 16);
    }
    if (r.kind == Rule::kVia)
      for (int n = k == "path3" ? 3 : k == "path2" ? 2 : 1; n--;) r.fields.push_back(std::atoi(w.at(x++)));
    for (; x < w.size(); ++x) r.off.push_back({std::atoi(w[x]), w[x][std::strlen(w[x]) - 1] == 'f'});
    r.place = int(sets.back().rules.size());
    sets.back().rules.push_back({uint32_t(std::atoi(w[0])), r});
  }
  return sets;
}

int main(int argc, char** argv) {
  std::vector<const char*> traces;
  const char *sets_path = nullptr, *names = nullptr, *census_path = nullptr;
  bool serve = false;
  int ways = 6, jobs = int(std::max(1u, std::thread::hardware_concurrency()));
  for (int k = 1; k < argc; ++k) {
    const std::string a = argv[k];
    if (a == "--sets") sets_path = argv[++k];
    else if (a == "--serve") serve = true;
    else if (a == "--drop") {
      for (const char* p = argv[++k]; *p; p += std::strcspn(p, ","), p += *p == ',') g_drop[std::atoi(p) & 255] = true;
    }
    else if (a == "--loads") {
      for (const char* p = argv[++k]; *p; p += std::strcspn(p, ","), p += *p == ',') {
        const uint32_t site = uint32_t(std::atoi(p));
        if (g_loads.size() <= site) g_loads.resize(site + 1);
        g_loads[site] = 1;
      }
    }
    else if (a == "--ways") ways = std::atoi(argv[++k]);
    else if (a == "--memory") kMemoryCycles = uint64_t(std::atoi(argv[++k]));
    else if (a == "--l2") kL2Cycles = uint64_t(std::atoi(argv[++k]));
    else if (a == "--fills") kFills = std::min(kMostFills, uint32_t(std::atoi(argv[++k])));
    else if (a == "--far") kFarFills = std::min(kMostFills, uint32_t(std::atoi(argv[++k])));
    else if (a == "--snoop") g_snoop = uint64_t(std::atoi(argv[++k]));
    else if (a == "--window") kWindow = uint32_t(std::atoi(argv[++k]));
    else if (a == "--jobs") jobs = std::atoi(argv[++k]);
    else if (a == "--census") names = argv[++k], census_path = argv[++k];
    else traces.push_back(argv[k]);
  }
  if (traces.empty() || (!sets_path && !serve)) return std::puts("miss_replay TRACE.bin ... --sets SETS [--ways N] [--jobs N] [--census SITES OUT]"), 1;
  std::vector<std::vector<Access>> in(traces.size());
  std::vector<Values> values(traces.size());
  uint32_t sites = 0;
  for (size_t k = 0; k < traces.size(); ++k) {
    std::FILE* f = std::fopen(traces[k], "rb");
    if (!f) return std::fprintf(stderr, "no %s\n", traces[k]), 1;
    std::fseek(f, 0, SEEK_END);
#if defined(_WIN32)
    const long long size = _ftelli64(f);
#else
    const long long size = ftell(f);
#endif
    std::rewind(f);
    in[k].resize(size_t(size) / sizeof(Access));
    in[k].resize(std::fread(in[k].data(), sizeof(Access), in[k].size(), f));
    std::fclose(f);
    for (const Access& a : in[k]) sites = std::max(sites, a.what & 0xFFFFFu);
    std::erase_if(in[k], [](const Access& a) { return g_drop[a.what >> 24]; });
    values[k].Build(in[k]);
  }
  std::vector<Set> sets;
  const auto Census = [&](const char* names, const char* census_path) {
    std::vector<Site> c(sites + 1);
    Result r;
    for (size_t k = 0; k < in.size(); ++k) Run(in[k], values[k], sites, sets.at(0), ways, r, &c);
    std::vector<std::string> where(sites + 1);
    if (std::FILE* f = std::fopen(names, "r")) {
      char line[1024];
      while (std::fgets(line, sizeof line, f)) {
        line[std::strcspn(line, "\r\n")] = 0;
        const uint32_t id = uint32_t(std::atoi(line));
        if (const char* q = std::strchr(line, ' '); q && id <= sites) where[id] = q + 1;
      }
      std::fclose(f);
    }
    std::FILE* f = std::fopen(census_path, "w");
    if (!f) return 1;
    for (int k = 0; k < 256; ++k)
      if (r.accesses[k]) std::fprintf(f, "# thread: %llu accesses, %llu cycles, %llu waiting for loads, %llu in %llu prefetches\n", (unsigned long long)r.accesses[k],
                                      (unsigned long long)r.cycles[k], (unsigned long long)r.waited[k], (unsigned long long)r.prefetch_waited[k], (unsigned long long)r.prefetches[k]);
    for (uint32_t i = 1; i <= sites; ++i) {
      const Site& s = c[i];
      if (!s.n || where[i].empty()) continue;
      std::fprintf(f, "%u %s %llu %llu %llu 0", i, where[i].c_str(), (unsigned long long)s.n, (unsigned long long)s.l1, (unsigned long long)(s.stall / kMemoryCycles));
      if (s.behind) {
        std::fprintf(f, " | %d %llu %llu %u %llu %d %llu %llu :", s.usual, (unsigned long long)s.regular, (unsigned long long)(s.behind / kMemoryCycles), s.link,
                     (unsigned long long)s.chained, s.value_step, (unsigned long long)s.value_regular, (unsigned long long)(s.gap / (s.gaps ? s.gaps : 1)));
        for (const Line& l : s.lines)
          if (l.misses) std::fprintf(f, " %d %llu %llu %u", int(l.off), (unsigned long long)l.misses, (unsigned long long)(l.lead / l.misses), l.by);
        std::fputs(" |", f);
        if (s.parent) std::fprintf(f, " ^ %u %u %u %u", s.parent, s.parent_off, s.parent_hits, s.parent_tries ? s.parent_tries : 1);
      }
      std::fputc('\n', f);
    }
    std::fclose(f);
    return 0;
  };
  const auto Score = [&] {
    std::vector<Result> out(sets.size());
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int j = 0; j < std::min<int>(jobs, int(sets.size())); ++j)
      pool.emplace_back([&] {
        for (size_t i; (i = next++) < sets.size();)
          for (size_t k = 0; k < in.size(); ++k) Run(in[k], values[k], sites, sets[i], ways, out[i], nullptr);
      });
    for (std::thread& t : pool) t.join();
    for (size_t i = 0; i < sets.size(); ++i) {
      uint64_t all = 0;
      for (uint64_t c : out[i].cycles) all += c;
      std::printf("%s %llu fetched:%llu", sets[i].name.c_str(), (unsigned long long)all, (unsigned long long)out[i].fetched);
      for (int k = 0; k < 256; ++k)
        if (out[i].cycles[k] * 100 > all)
          std::printf(" %d:%llu:%llu:%llu:%llu", k, (unsigned long long)out[i].cycles[k], (unsigned long long)out[i].waited[k], (unsigned long long)out[i].prefetch_waited[k],
                      (unsigned long long)out[i].prefetches[k]);
      std::putchar('\n');
    }
  };
  if (!serve) {
    std::FILE* f = std::fopen(sets_path, "r");
    if (!f) return std::fprintf(stderr, "no %s\n", sets_path), 1;
    sets = ReadSets(f, nullptr);
    std::fclose(f);
    if (census_path) return Census(names, census_path);
    Score();
    return 0;
  }
  for (;;) {
    std::vector<std::string> order;
    sets = ReadSets(stdin, &order);
    if (order.empty()) return 0;  // the input ended
    if (order[0] == "go") Score();
    else if (order.size() != 3 || sets.empty() || Census(order[1].c_str(), order[2].c_str())) std::puts("failed");
    std::puts("done");
    std::fflush(stdout);
  }
}
