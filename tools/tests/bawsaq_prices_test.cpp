#include "gtav/bawsaq/gtav_bawsaq_prices.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using namespace gtav::bawsaq;

namespace {

constexpr int64_t kHour = 60, kDay = 24 * kHour;
const int64_t kStart = GameMinutes(2013, 9, 17, 8, 0);
int failures = 0;

void Check(bool ok, const char* what) {
  if (ok) return;
  std::printf("FAIL: %s\n", what);
  ++failures;
}

struct Rule {
  const char* name;
  uint32_t company;
  double change, days, rise, fall;
};
constexpr Rule kRules[] = {
    {"Betta", 32, 0.50, 6, 0.125, 0.125}, {"Fruit", 12, 0.25, 1, 0.25, 0.25},
    {"Facade", 11, -0.25, 2, 0.0, 0.0},   {"Vapid", 26, -0.50, 2, 0.0, 0.0},
};

double Multiplier(const Rule& rule, int64_t since) {
  const double part = double(since) / (rule.days * double(kDay));
  if (since < 0 || part >= 1.0) return 1.0;
  double size = 1.0;
  if (part < rule.rise) size = part / rule.rise;
  if (part > 1.0 - rule.fall) size = 1.0 - (part - (1.0 - rule.fall)) / rule.fall;
  return 1.0 + rule.change * size;
}

double Spread(int64_t apart, auto&& price) {
  double sum = 0.0;
  size_t count = 0;
  for (uint32_t company = 0; company < kCompanies; ++company)
    for (int64_t at = kStart; at < kStart + 300 * kDay; at += 7 * kHour + 13, ++count)
      sum += std::pow(price(company, at + apart) - price(company, at), 2);
  return std::sqrt(sum / double(count));
}

}  // namespace

int main() {
  double low = 1e9, high = 0.0, furthest = 0.0, jump = 0.0;
  for (uint32_t company = 0; company < kCompanies; ++company) {
    const double start = StartingPrice(company);
    Check(start >= kCheapest && start <= kDearest, "a starting price is in the range of the other exchange");
    double before = PriceAt(company, kStart);
    for (int64_t at = kStart; at < kStart + 20 * 365 * kDay; at += kHour) {
      const double price = PriceAt(company, at);
      low = std::min(low, price), high = std::max(high, price);
      furthest = std::max(furthest, std::abs(price - start)), jump = std::max(jump, std::abs(price - before));
      before = price;
    }
  }
  std::printf("20 game years: %.2f to %.2f, at most %.2f from the start, at most %.2f an hour\n", low, high, furthest, jump);
  Check(low >= kFloor && high <= 330.0, "20 game years: no price near zero, none runs away");
  Check(jump < 1.0, "no jumps without a mission");

  Check(PriceAt(3, kStart) == PriceAt(3, GameMinutes(2013, 9, 17, 8, 0)), "the same save, the same price");
  Check(GameMinutes(2014, 1, 1, 0, 0) - GameMinutes(2013, 12, 31, 23, 59) == 1, "the year turns");

  std::mt19937 random(1);
  std::uniform_real_distribution<double> step(-0.1, 0.1);
  std::vector<std::vector<double>> other(kCompanies);
  for (auto& prices : other) {
    double price = 150.0;
    for (int64_t at = 0; at < 340 * kDay; at += 15) prices.push_back(price += step(random));
  }
  for (const int64_t apart : {kHour, 6 * kHour, kDay, 5 * kDay, 20 * kDay}) {
    const double ours = Spread(apart, PriceAt);
    const double theirs = Spread(apart, [&](uint32_t company, int64_t at) { return other[company][size_t((at - kStart) / 15)]; });
    std::printf("moves in %4lld h: BAWSAQ %.3f, LCN %.3f\n", static_cast<long long>(apart / kHour), ours, theirs);
    Check(ours > theirs * 0.8 && ours < theirs * 1.25, "it moves as much as the other exchange");
  }

  for (const Rule& rule : kRules) {
    double worst = 1e9, best = -1e9, back = 0.0;
    for (int64_t mission = kStart; mission < kStart + 1000 * kDay; mission += 11 * kDay + 5 * kHour) {
      const auto seen = [&](int64_t since) { return PriceAt(rule.company, mission + since) * Multiplier(rule, since); };
      const int64_t length = int64_t(rule.days * double(kDay));
      const double gain = rule.change > 0 ? seen(length / 2) / seen(-1) - 1.0 : seen(length + 1) / seen(length - 1) - 1.0;
      worst = std::min(worst, gain), best = std::max(best, gain);
      back = std::max(back, std::abs(seen(length + 1) / seen(-1) - 1.0));
    }
    const double told = rule.change > 0 ? rule.change : 1.0 / (1.0 + rule.change) - 1.0;
    std::printf("%s from %.2f: told %+.0f%%, made %+.1f%% to %+.1f%%, back within %.1f%%\n", rule.name, StartingPrice(rule.company),
                told * 100, worst * 100, best * 100, back * 100);
    Check(worst > told - 0.08 && best < told + 0.08, "a mission pays what the script says");
    Check(back < 0.08, "the price comes back after it");
  }

  std::printf("bawsaq_prices_test: %s\n", failures ? "FAILED" : "PASS");
  return failures != 0;
}
