#pragma once

#include <rex/cvar.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <array>
#include <atomic>
#include <cstdint>

REXCVAR_DECLARE(bool, gtav_nr_race);

namespace gtav {

class Race {
 public:
  enum Side : uint8_t { kNobody, kOld, kNew, kEmpty };
  enum Clock : uint8_t { kWall, kThread };
  using Native = bool (*)(PPCContext&, uint8_t*);

  Race(const char* name, const char* old_name, Clock clock);

  bool Run(PPCContext& ctx, uint8_t* base, PPCFunc* hook, Native native);

  static Side Turn(uint32_t bit = 0);
  static uint64_t Now(Clock clock);
  void Keep(Side side, uint64_t took, uint32_t calls);

 private:
  static constexpr uint32_t kRaces = 8;
  static constexpr uint32_t kTurns = 1024;

  struct State {
    Side inside = kNobody, side = kOld;
    bool gave_up = false;
    uint32_t left = 1, random = 1;
  };
  struct Totals {
    std::atomic<uint32_t> calls;
    std::atomic<uint64_t> took;
  };
  struct Group {
    std::array<Totals, kTurns> turns;
    std::atomic<uint64_t> all_calls, empty_calls, empty_took, dropped, given_up;
  };

  void Report(uint64_t now);

  const char* const name_;
  const char* const old_name_;
  const Clock clock_;
  const uint32_t index_;
  std::atomic<uint64_t> first_turn_{0}, started_{0}, reported_{0};
  std::array<Group, 2> groups_{};
  static thread_local std::array<State, kRaces> t_states;
};

}  // namespace gtav
