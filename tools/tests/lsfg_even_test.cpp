#include "renut_engine/gpu/backend/lsfg_even.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace even = renut::gpu::lsfg_even;
namespace pace = renut::gpu::lsfg_pace;

static int bad = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL: " __VA_ARGS__); std::printf("\n"); ++bad; } } while (0)

constexpr double kMs = 1e6, kRefresh = pace::kRefreshNs, kWarm = 2;

struct Image { double flip, content; bool real; int frame; };
struct Show { std::vector<Image> images; std::vector<bool> awake; };

static Show Play(const std::vector<double> &work, double generator_ms, bool catches_up = true) {
  Show show;
  even::Pacer pacer;
  even::Backlog backlog;
  double done[2] = {-1e18, -1e18}, start = 0, submitted = -1, before = 0, waited = 0, cost = 0;
  int since_reset = 0, hold = 2;
  for (size_t f = 0; f < work.size(); ++f) {
    double end = std::max(start + work[f] + cost, submitted < 0 ? 0.0 : submitted + even::kSlotNs);
    const double blocked = std::max(0.0, done[f % 2] - end);
    end += blocked;
    even::Plan plan;
    if (submitted >= 0) plan = pacer.Next(end - submitted, waited, generator_ms * kMs, since_reset + 1 > kWarm);
    CHECK(plan.generated + plan.real > 0 && plan.generated <= even::kPictures, "frame %zu: %u pictures", f, plan.generated);
    CHECK(!plan.rest || (!plan.generated && plan.real), "frame %zu: a picture at rest", f);
    since_reset = plan.rest ? 0 : since_reset + 1;
    waited = blocked, cost = plan.rest ? 0 : generator_ms * kMs;
    show.awake.push_back(!plan.rest);
    double at = end, first = end;
    for (uint32_t i = 0; i < plan.generated + plan.real; ++i) {
      const bool real = i == plan.generated;
      if (i) at = std::max(at, first + i * plan.step_ns - 2 * kMs);
      if (show.images.size() >= 2) at = std::max(at, show.images[show.images.size() - 2].flip);
      const double flip = std::max(std::floor(at / kRefresh) + 1, show.images.empty() ? 0 : std::round(show.images.back().flip / kRefresh) + hold) * kRefresh;
      hold = backlog.Interval(at, plan.rest && catches_up);
      backlog.Show(at, hold);
      show.images.push_back({flip, real ? start : before + plan.time[i] * (start - before), real, int(f)});
      if (!i) first = at;
    }
    done[f % 2] = at, submitted = end, before = start, start = end;
  }
  return show;
}

struct Seen { double off = 0, real = 0, late = 0, uneven = 0, awake = 0; };
static Seen Look(const Show &s, int from, int to) {
  Seen seen;
  int n = 0, frames = 0;
  for (size_t i = 0; i + 1 < s.images.size(); ++i) {
    const Image &a = s.images[i], &b = s.images[i + 1];
    if (a.frame < from || a.frame >= to) continue;
    ++n;
    seen.off += std::abs(b.flip - a.flip - 2 * kRefresh) > kMs;
    seen.real += a.real;
    seen.late += (a.flip - a.content) / kMs;
    seen.uneven += std::pow((b.content - a.content - (b.flip - a.flip)) / kMs, 2);
  }
  for (int f = from; f < to; ++f) seen.awake += s.awake[size_t(f)], ++frames;
  return {100 * seen.off / n, 100 * seen.real / n, seen.late / n, std::sqrt(seen.uneven / n), 100 * seen.awake / frames};
}
static void Tell(const char *what, const Seen &s) {
  std::printf("%-34s off time %4.1f %%, real %5.1f %%, %5.1f ms to the screen, motion off by %.1f ms, generator on %5.1f %%\n", what, s.off, s.real, s.late, s.uneven, s.awake);
}

static void Plays() {
  std::mt19937 random(3);
  const auto around = [&](double ms, double spread) { return std::max(20.0, std::normal_distribution<double>(ms, spread)(random)) * kMs; };
  std::vector<double> work;
  const auto part = [&](int n, double ms, double spread, double spikes = 0) {
    const int from = int(work.size());
    for (int i = 0; i < n; ++i) work.push_back(around(ms, spread) + (std::uniform_real_distribution<double>(0, 1)(random) < spikes ? 25 * kMs : 0));
    return from;
  };
  const int steady = part(900, 28, 1.2), slow = part(400, 38.5, 2), again = part(600, 28, 1.2), brink = part(900, 31.5, 0.7), spiky = part(900, 29, 1.2, 0.03),
            slower = part(400, 45, 3), last = part(900, 29, 1), end = int(work.size());
  const Show s = Play(work, 2.5), never = Play(work, 2.5, false);
  Seen x = Look(s, steady + 60, slow);
  Tell("holds 30", x);
  CHECK(x.awake == 0 && x.real == 100 && x.off < 1, "at 30 every frame is a real one, evenly");
  x = Look(s, slow + 60, again);
  Tell("26 real", x);
  CHECK(x.off < 1 && x.uneven < 4 && x.awake == 100, "at 26 real every picture stays two refreshes");
  x = Look(s, again + 120, brink);
  Tell("30 again", x);
  CHECK(x.awake < 1 && x.late < 60, "back at 30 the generator rests and the delay is gone");
  CHECK(Look(never, again + 120, brink).late > 90, "without making up for it the delay would stay");
  x = Look(s, brink + 60, spiky);
  Tell("30 with 2 ms to spare", x);
  CHECK(x.awake == 0, "the generator's own cost keeps it awake");
  x = Look(s, spiky + 60, slower);
  Tell("one late frame a second", x);
  CHECK(x.awake < 15 && x.late < 60, "single late frames wake the generator");
  x = Look(s, slower + 60, last);
  Tell("22 real", x);
  CHECK(x.off < 1 && x.uneven < 4, "at 22 real every picture stays two refreshes");
  x = Look(s, last + 400, end);
  Tell("30 at the end", x);
  CHECK(x.awake == 0 && x.late < 60, "the generator does not find its rest");
}

static void Rates() {
  for (double fps = 8; fps <= 28; fps += 0.5) {
    even::Pacer p;
    double last = -1, worst = 0;
    int images = 0;
    for (int f = 0; f < 1000; ++f) {
      const even::Plan plan = p.Next(1e9 / fps, 0, 2.5 * kMs, true);
      if (f < 40) continue;
      CHECK(!plan.rest, "%.1f real: at rest", fps);
      for (uint32_t i = 0; i < plan.generated + plan.real; ++i) {
        const double t = (f + (i < plan.generated ? double(plan.time[i]) : 1.0)) * 1e9 / fps;
        if (last >= 0) worst = std::max(worst, std::abs(t - last - plan.step_ns));
        CHECK(last < 0 || t > last, "%.1f real: time runs back", fps);
        last = t, ++images;
      }
    }
    const double shown = images / 960.0 * fps;
    CHECK(std::abs(shown - (fps >= 13.5 ? 30.0 : fps > 10 ? fps * 2 : fps * 3)) < 1.6, "%.1f real: %.1f shown", fps, shown);
    CHECK(worst < 0.2 * even::kSlotNs, "%.1f real: a step off by %.1f ms", fps, worst / kMs);
  }
}

static void Odd() {
  even::Pacer p;
  for (int turn = 0; turn < 20; ++turn)
    for (const double ns : {0.0, -5.0, 1e18, 1e9 / 30, 1.0, 1e9 / 12})
      for (const double waited : {0.0, 1e18, -1.0})
        for (const double generator : {0.0, -1.0, 1e12})
          for (const bool ready : {false, true}) {
            const even::Plan plan = p.Next(ns, waited, generator, ready);
            CHECK(plan.generated <= even::kPictures && plan.generated + plan.real > 0 && (ready || !plan.generated) && plan.step_ns >= kMs && plan.step_ns <= 251 * kMs,
                  "an odd frame: %u pictures, a step of %.1f ms", plan.generated, plan.step_ns / kMs);
            for (uint32_t i = 0; i < plan.generated; ++i) CHECK(plan.time[i] > 0 && plan.time[i] < 1, "an odd frame: a picture at %.2f", plan.time[i]);
          }
}

static void Sixty() {
  CHECK(even::HeldBy(30, 30).refreshes == 2 && even::HeldBy(30, 30).most_fps == 30, "the game's own cap of 30 is not taken for the hold");
  CHECK(even::HeldBy(60, 30).refreshes == 2 && even::HeldBy(0, 30).most_fps == 30, "a higher cap, or none, is held to 30");
  CHECK(even::HeldBy(20, 30).refreshes == 0 && even::HeldBy(20, 30).most_fps == 20, "a lower cap stays");
  CHECK(even::HeldBy(60, 0).refreshes == 0 && even::HeldBy(60, 0).most_fps == 60, "no hold");
  for (const int cap : {30, 60, 0}) {
    pace::Pacer p;
    std::mt19937 random(7);
    const even::Held held = even::HeldBy(cap, 30);
    int doubled = 0;
    for (int f = 0; f < 3000; ++f) {
      const double ns = std::max(even::kSlotNs, std::normal_distribution<double>(31, 2.5)(random) * kMs);
      const pace::Plan plan = p.Next(ns, 0, 1e9 / held.most_fps, 2, held.refreshes);
      doubled += plan.generated == 1 && plan.real && std::abs(plan.time[0] - 0.5f) < 1e-3f && std::abs(plan.step_ns - kRefresh) < 1;
    }
    std::printf("up to 60 at a steady 30, cap %d: %d of 3000 real frames with one picture halfway\n", cap, doubled);
    CHECK(doubled == 3000, "up to 60 at a steady 30 is not the doubling of before");
  }
}

int main() {
  Plays();
  Rates();
  Odd();
  Sixty();
  std::printf(bad ? "%d failures\n" : "lsfg_even_test: OK\n", bad);
  return bad != 0;
}
