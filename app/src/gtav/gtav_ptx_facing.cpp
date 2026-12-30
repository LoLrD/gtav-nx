#include "gtav_ptx_facing.h"
#include "gtav_guest.h"

#include "renut_pch.h"

#include <arm_neon.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>

namespace gtav::ptx {
namespace {
using namespace gtav::guest;

using Floats = float32x4_t;
using Halves = uint16x4_t;

constexpr uint32_t Code(uint32_t high, uint32_t low) { return (high << 16) + low; }

constexpr uint32_t kSort = Code(0x831A, 0x03D0);
constexpr uint32_t kSetStates = Code(0x8317, 0xB9C8);
constexpr uint32_t kResetWorld = Code(0x832B, 0xC9A0);
constexpr uint32_t kSetShaderValues = Code(0x8317, 0xE2F8);
constexpr uint32_t kClearShaderValues = Code(0x8317, 0xE260);
constexpr uint32_t kBeginPass = Code(0x8317, 0xE158);
constexpr uint32_t kFindVariable = Code(0x8317, 0xE3A8);
constexpr uint32_t kFrameTable = Code(0x8317, 0xD628);
constexpr uint32_t kBeginVertices = Code(0x8317, 0xA5F0);
constexpr uint32_t kEndQuads = Code(0x832B, 0x9CF0);
constexpr uint32_t kEndIndexed = Code(0x8381, 0x0208);
constexpr uint32_t kEndPass = Code(0x832A, 0xFF00);
constexpr uint32_t kEndEffect = Code(0x832A, 0xFF28);
constexpr uint32_t kSetIndices = Code(0x832A, 0xFDA0);

constexpr uint32_t kDrawBuffer = 0x83C81C3C;
constexpr uint32_t kDevice = 0x83D71C8C;
constexpr uint32_t kViewport = 0x83D72744;
constexpr uint32_t kVertices = 0x83CF31D0;
constexpr uint32_t kRandoms = 0x83CF3220;
constexpr uint32_t kFourCorners = 0x83CF3170;
constexpr uint32_t kNinePoints = 0x83CE96B0;
constexpr uint32_t kFramesVariable = Code(3572, 28744);

constexpr uint32_t kSteep = 0x820A9C40, kShortest = 0x82001480, kColourScale = 0x82003B70;
constexpr uint32_t kNothing = 0x82000E44, kRandomScale = 0x8200E700;
constexpr uint32_t kTurns = 0x820014B0, kSineConstants = 0x820014D0;

constexpr uint32_t kVertexBytes = 80, kMostBytes = 1572816;
constexpr uint32_t kOuterFrame = 160, kInnerFrame = 656, kFieldsAt = 304, kFieldCount = 16;
constexpr uint32_t kMostPoints = 9, kMostVariables = 32, kGroup = 4;

struct Vectors {
  Floats x, y, z, w;
};

Floats Load(const uint8_t* at) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(at))); }
void Store(uint8_t* at, Floats v) { vst1q_u8(at, vrev32q_u8(vreinterpretq_u8_f32(v))); }
float Number(const uint8_t* at) { return std::bit_cast<float>(Get(at)); }

Floats MulAdd(Floats a, Floats b, Floats c) { return vfmaq_f32(c, a, b); }
Floats MulSub(Floats a, Floats b, Floats c) { return vnegq_f32(vfmaq_f32(vnegq_f32(c), a, b)); }
Floats Select(uint32x4_t mask, Floats yes, Floats no) { return vbslq_f32(mask, yes, no); }
Floats Flip(Floats v) { return vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(v), vdupq_n_u32(0x80000000u))); }

Floats RootEstimate(Floats v) {
  return simde__m128_to_neon_f32(REX_VRSQRTEFP(simde__m128_from_neon_f32(v)));
}

Vectors Transpose(Floats a, Floats b, Floats c, Floats d) {
  const Floats ac = vzip1q_f32(a, c), bd = vzip1q_f32(b, d), ac2 = vzip2q_f32(a, c), bd2 = vzip2q_f32(b, d);
  return {vzip1q_f32(ac, bd), vzip2q_f32(ac, bd), vzip1q_f32(ac2, bd2), vzip2q_f32(ac2, bd2)};
}

template <class Each>
Vectors ForEach(Each each) {
  return {each(&Vectors::x), each(&Vectors::y), each(&Vectors::z), each(&Vectors::w)};
}

Floats Square(const Vectors& v) {
  return vaddq_f32(vaddq_f32(vmulq_f32(v.x, v.x), vmulq_f32(v.y, v.y)), vmulq_f32(v.z, v.z));
}

Floats Inverse(Floats square) {
  const Floats half = vdupq_n_f32(0.5f), root = RootEstimate(square);
  return MulAdd(root, MulSub(half, vmulq_f32(square, vmulq_f32(root, root)), half), root);
}

Vectors Scaled(const Vectors& v, Floats by) {
  return ForEach([&](auto part) { return vmulq_f32(v.*part, by); });
}

Vectors Cross(const Vectors& a, const Vectors& b) {
  return {MulSub(b.y, a.z, vmulq_f32(a.y, b.z)), MulSub(b.z, a.x, vmulq_f32(a.z, b.x)),
          MulSub(b.x, a.y, vmulq_f32(a.x, b.y)), MulSub(b.w, a.w, vmulq_f32(a.w, b.w))};
}

Halves Pack(Floats v) {
  const uint32x4_t bits = vreinterpretq_u32_f32(v), size = vandq_u32(bits, vdupq_n_u32(0x7FFFFFFFu));
  const uint32x4_t power = vshrq_n_u32(size, 23), shifted = vshrq_n_u32(size, 13);
  const uint32x4_t small = vshlq_u32(vorrq_u32(vandq_u32(shifted, vdupq_n_u32(0x3FFu)), vdupq_n_u32(0x400u)),
                                     vsubq_s32(vreinterpretq_s32_u32(power), vdupq_n_s32(0x71)));
  uint32x4_t half = vbslq_u32(vcgtq_u32(power, vdupq_n_u32(0x70u)), vsubq_u32(shifted, vdupq_n_u32(0x1C000u)), small);
  half = vbslq_u32(vcgtq_u32(size, vdupq_n_u32(0x477FE000u)), vdupq_n_u32(0x7FFFu), half);
  half = vorrq_u32(half, vandq_u32(vshrq_n_u32(bits, 16), vdupq_n_u32(0x8000u)));
  return vreinterpret_u16_u8(vrev16_u8(vreinterpret_u8_u16(vmovn_u32(half))));
}

struct Turn {
  Floats sine, cosine;
};

class Sines {
 public:
  explicit Sines(uint8_t* base) : turns_(Load(Host(base, kTurns))) {
    for (uint32_t i = 0; i < parts_.size(); ++i) parts_[i] = Load(Host(base, kSineConstants + i * 16));
  }

  Turn Of(Floats angle) const {
    const Floats half = vdupq_n_f32(0.5f), raw = vmulq_f32(angle, turns_);
    const Floats rounding = vbslq_f32(vdupq_n_u32(0x80000000u), raw, half);
    const int32x4_t quarter = vcvtq_s32_f32(vaddq_f32(raw, rounding));
    const Floats whole = vcvtq_f32_s32(quarter);
    const uint32x4_t place = vandq_u32(vreinterpretq_u32_s32(quarter), vdupq_n_u32(3)), next = vaddq_u32(place, vdupq_n_u32(1));
    const Floats rest = MulSub(parts_[1], whole, MulSub(parts_[0], whole, angle));
    const Floats square = vmulq_f32(rest, rest), cube = vmulq_f32(square, rest);
    Floats cosine = MulAdd(parts_[3], square, parts_[2]), sine = MulAdd(parts_[5], square, parts_[4]);
    cosine = MulAdd(cosine, square, parts_[6]);
    sine = MulAdd(sine, square, parts_[7]);
    cosine = MulAdd(square, cosine, vdupq_n_f32(1.0f));
    sine = MulAdd(sine, cube, rest);
    const Floats of_cosine = Select(Even(next, 1), sine, cosine), of_sine = Select(Even(place, 1), sine, cosine);
    return {Select(Even(place, 2), of_sine, Flip(of_sine)), Select(Even(next, 2), of_cosine, Flip(of_cosine))};
  }

 private:
  static uint32x4_t Even(uint32x4_t v, uint32_t bit) { return vceqzq_u32(vandq_u32(v, vdupq_n_u32(bit))); }

  Floats turns_;
  std::array<Floats, 8> parts_;
};

class Fields {
 public:
  Fields(uint8_t* base, uint32_t shader, uint32_t before) {
    for (uint32_t i = 0; i < kFieldCount; ++i) values_[i] = Number(Host(base, before + i * 4));
    const uint8_t* const list = Host(base, Get(Host(base, shader + 40)));
    const uint32_t count = Get16(Host(base, shader + 44));
    uint32_t at = 0;
    for (uint32_t i = 0; i < count; ++i) {
      const uint8_t* const variable = Host(base, Get(list + i * 4));
      if (!variable[20]) continue;
      const uint32_t about = Get(variable + 4), size = about ? Get(Host(base, about + 8)) - 1 : 0;
      if (size < 1 || size > 4) continue;
      const uint32_t keys = Get16(variable + 36);
      const uint8_t* const from = keys ? Host(base, Get(variable + 32)) : Host(base, Get(variable + 44)) + 48;
      if (keys > 1) variables_[used_++] = {from, keys, at, size};
      else Set(at, size, Load(keys ? from + 16 : from));
      at += size;
    }
  }

  const float* At(float life) {
    for (uint32_t i = 0; i < used_; ++i) {
      const Variable& v = variables_[i];
      uint32_t key = 1;
      while (key < v.keys && !(Number(v.from + key * 32) > life)) ++key;
      const Floats last = Load(v.from + (key - 1) * 32 + 16);
      if (key == v.keys) {
        Set(v.at, v.size, last);
        continue;
      }
      const float part = (life - Number(v.from + (key - 1) * 32)) * Number(v.from + key * 32 + 4);
      Set(v.at, v.size, MulAdd(vsubq_f32(Load(v.from + key * 32 + 16), last), vdupq_n_f32(part), last));
    }
    return values_.data();
  }

 private:
  struct Variable {
    const uint8_t* from;
    uint32_t keys, at, size;
  };

  void Set(uint32_t at, uint32_t size, Floats v) {
    float lanes[4];
    vst1q_f32(lanes, v);
    for (uint32_t i = 0; i < size && at + i < values_.size(); ++i) values_[at + i] = lanes[i];
  }

  std::array<float, kFieldCount> values_;
  std::array<Variable, kMostVariables> variables_;
  uint32_t used_ = 0;
};

struct Frames {
  uint32_t table, rows, columns;
};

struct Rows {
  std::array<Halves, 3> u, v;
};

class Facing {
 public:
  Facing(uint8_t* base, const SpriteBatch& batch, const Frames& frames, uint32_t fields_before)
      : base_(base), settings_(Host(base, batch.settings)), sines_(base), fields_(base, batch.rule + 312, fields_before),
        points_(settings_[73] & 1 ? 9 : 4), camera_(Load(Host(base, Get(Host(base, kViewport)) + 240))),
        table_(Host(base, frames.table)), columns_(frames.columns), frames_(frames.columns * frames.rows),
        column_(1.0f / float(int32_t(frames.columns))), row_(1.0f / float(int32_t(frames.rows))) {
    const uint32_t buffer = Host(base, Get(Host(base, kDrawBuffer)))[2];
    next_ = (buffer + 2) * 4;
    state_ = buffer * 128 + 224;
    const uint8_t* const grid = Host(base, points_ == 9 ? kNinePoints : kFourCorners);
    for (uint32_t i = 0; i < points_; ++i) places_[i] = {uint8_t(Get(grid + i * 8)), uint8_t(Get(grid + i * 8 + 4))};
    colour_scale_ = Load(Host(base, kColourScale));
    shortest_ = Load(Host(base, kShortest));
    steep_ = vdupq_n_f32(Number(Host(base, kSteep)));
    nothing_ = Number(Host(base, kNothing));
    random_scale_ = Number(Host(base, kRandomScale));
    flip_u_ = Number(settings_ + 52);
    flip_v_ = Number(settings_ + 56);
    randoms_ = Host(base, kRandoms);
  }

  uint32_t points() const { return points_; }

  void Write(uint32_t item, uint32_t count, uint8_t* out) {
    while (count) {
      const uint32_t some = std::min(count, kGroup);
      std::array<uint32_t, kGroup> items;
      for (uint32_t i = 0; i < some; ++i) {
        items[i] = item;
        item = Get(Host(base_, item + next_));
      }
      for (uint32_t i = some; i < kGroup; ++i) items[i] = items[0];
      WriteGroup(items, some, out);
      out += some * points_ * kVertexBytes;
      count -= some;
    }
  }

 private:
  struct Place {
    uint8_t a, b;
  };

  Floats Rectangle(uint32_t frame) const {
    const uint32_t row = frame / columns_, column = frame - row * columns_;
    const float x = float(column) * column_, y = float(row) * row_;
    const float lanes[4] = {x, x + column_, y, y + row_};
    return vld1q_f32(lanes);
  }

  static Rows Texture(const std::array<Floats, 3>& across, const std::array<Floats, 3>& down, const Vectors& rectangle) {
    const Floats width = vsubq_f32(rectangle.y, rectangle.x), height = vsubq_f32(rectangle.z, rectangle.w);
    Rows rows;
    for (uint32_t i = 0; i < 3; ++i) {
      rows.u[i] = Pack(MulAdd(across[i], width, rectangle.x));
      rows.v[i] = Pack(MulAdd(down[i], height, rectangle.w));
    }
    return rows;
  }

  void WriteGroup(const std::array<uint32_t, kGroup>& items, uint32_t some, uint8_t* out) {
    std::array<const uint8_t*, kGroup> state, body;
    std::array<Floats, kGroup> centres, sizes, shapes, first, second;
    std::array<float, kGroup> angles;
    bool changes = false;
    const Floats one = vdupq_n_f32(1.0f);
    for (uint32_t i = 0; i < kGroup; ++i) {
      body[i] = Host(base_, items[i] + 16);
      state[i] = Host(base_, items[i] + state_);
      centres[i] = Load(state[i] + 16);
      sizes[i] = Load(state[i] + 64);
      angles[i] = Number(body[i]) + Number(state[i] + 80);
      const uint32_t a = state[i][116] < frames_ ? state[i][116] : 0, b = state[i][117] < frames_ ? state[i][117] : 0;
      const Floats from = Load(table_ + a * 16);
      Floats shape = MulAdd(vsubq_f32(Load(table_ + b * 16), from), vdupq_n_f32(Number(state[i] + 60)), from);
      Floats old_frame = Rectangle(a), new_frame = Rectangle(b);
      const float random = Number(randoms_ + body[i][75] * 4), scaled = random * random_scale_;
      if (!(random > flip_u_)) {
        const Floats turned = vsubq_f32(one, vrev64q_f32(shape));
        shape = vcombine_f32(vget_low_f32(turned), vget_high_f32(shape));
        old_frame = vcombine_f32(vrev64_f32(vget_low_f32(old_frame)), vget_high_f32(old_frame));
        new_frame = vcombine_f32(vrev64_f32(vget_low_f32(new_frame)), vget_high_f32(new_frame));
      }
      if (!(scaled - float(int32_t(scaled)) > flip_v_)) {
        const Floats turned = vsubq_f32(one, vrev64q_f32(shape));
        shape = vcombine_f32(vget_low_f32(shape), vget_high_f32(turned));
        old_frame = vcombine_f32(vget_low_f32(old_frame), vrev64_f32(vget_high_f32(old_frame)));
        new_frame = vcombine_f32(vget_low_f32(new_frame), vrev64_f32(vget_high_f32(new_frame)));
      }
      shapes[i] = shape;
      first[i] = old_frame;
      second[i] = new_frame;
      changes |= a != b;
    }

    const Vectors centre = Transpose(centres[0], centres[1], centres[2], centres[3]);
    const Vectors size = Transpose(sizes[0], sizes[1], sizes[2], sizes[3]);
    const Vectors shape = Transpose(shapes[0], shapes[1], shapes[2], shapes[3]);
    const Vectors camera{vdupq_laneq_f32(camera_, 0), vdupq_laneq_f32(camera_, 1), vdupq_laneq_f32(camera_, 2), vdupq_laneq_f32(camera_, 3)};
    const Floats zero = vdupq_n_f32(0.0f), half = vdupq_n_f32(0.5f);

    const Vectors away = ForEach([&](auto part) { return vsubq_f32(camera.*part, centre.*part); });
    const Floats away_square = Square(away), away_inverse = Inverse(away_square);
    const Vectors facing = Scaled(away, away_inverse), up_world{zero, zero, one, zero};
    const uint32x4_t tilted = vcgtq_f32(steep_, facing.z);
    Vectors right = Cross(up_world, facing);
    right = Scaled(right, Inverse(Square(right)));
    Vectors up = Cross(facing, right);
    up = Scaled(up, Inverse(Square(up)));
    right = {Select(tilted, right.x, one), Select(tilted, right.y, zero), Select(tilted, right.z, zero), Select(tilted, right.w, zero)};
    up = {Select(tilted, up.x, zero), Select(tilted, up.y, one), Select(tilted, up.z, zero), Select(tilted, up.w, zero)};

    const Turn turn = sines_.Of(vld1q_f32(angles.data()));
    const Vectors across = ForEach([&](auto part) { return MulSub(up.*part, turn.sine, vmulq_f32(right.*part, turn.cosine)); });
    const Vectors along = ForEach([&](auto part) { return MulAdd(right.*part, turn.sine, vmulq_f32(up.*part, turn.cosine)); });
    const Vectors low = ForEach([&](auto part) { return vmulq_f32(vsubq_f32(zero, along.*part), size.y); });
    const Vectors left = ForEach([&](auto part) { return vmulq_f32(vsubq_f32(zero, across.*part), size.z); });
    const Vectors rise = ForEach([&](auto part) { return vsubq_f32(vmulq_f32(along.*part, size.x), low.*part); });
    const Vectors width = ForEach([&](auto part) { return vsubq_f32(vmulq_f32(across.*part, size.w), left.*part); });
    const Vectors corner = ForEach([&](auto part) { return vaddq_f32(vaddq_f32(centre.*part, low.*part), left.*part); });
    const Vectors middle = ForEach([&](auto part) { return MulAdd(vaddq_f32(width.*part, rise.*part), half, corner.*part); });
    Vectors normal = Cross(width, rise);
    normal = Scaled(normal, Inverse(Square(normal)));
    const Floats reach = Inverse(Square(ForEach([&](auto part) { return vsubq_f32(middle.*part, corner.*part); })));

    const std::array<Floats, 3> column{shape.x, half, shape.y}, line{shape.z, half, shape.w};
    const Rows now = Texture(column, line, Transpose(first[0], first[1], first[2], first[3]));
    const Rows then = changes ? Texture(column, line, Transpose(second[0], second[1], second[2], second[3])) : now;

    alignas(16) std::array<std::array<uint16_t, kGroup>, 3> u, v, u2, v2;
    for (uint32_t i = 0; i < 3; ++i) {
      vst1_u16(u[i].data(), now.u[i]);
      vst1_u16(v[i].data(), now.v[i]);
      vst1_u16(u2[i].data(), then.u[i]);
      vst1_u16(v2[i].data(), then.v[i]);
    }
    const auto rows_of = [](const Vectors& p) {
      const Vectors t = Transpose(p.x, p.y, p.z, p.w);
      return std::array<Floats, kGroup>{t.x, t.y, t.z, t.w};
    };
    const auto widths = rows_of(width), rises = rows_of(rise), corners = rows_of(corner), middles = rows_of(middle), normals = rows_of(normal);
    const Floats distance = vmulq_f32(away_square, away_inverse);
    const Floats far = vreinterpretq_f32_u32(
        vandq_u32(vcgeq_f32(away_square, vdupq_laneq_f32(shortest_, 0)), vreinterpretq_u32_f32(distance)));
    std::array<float, kGroup> fars, reaches;
    vst1q_f32(fars.data(), far);
    vst1q_f32(reaches.data(), reach);

    for (uint32_t i = 0; i < some; ++i) {
      const float* const fields = fields_.At(std::min(std::max(vgetq_lane_f32(centres[i], 3), 0.0f), 1.0f));
      const float fade = fields[3] > nothing_ ? std::min(std::max(1.0f / fields[3] * fars[i], 0.0f), 1.0f) : 1.0f;
      const float mixed[4] = {Number(state[i] + 60), Number(state[i] + 12), nothing_, nothing_};
      const float soft[4] = {fields[0], fields[1], fields[2], fade};
      const float rest[4] = {fields[4], fields[5], fields[6], fields[7]};
      uint32_t colour;
      std::memcpy(&colour, state[i] + 112, 4);
      const uint32x4_t bytes = vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(colour)))));
      const int32x4_t scaled = vcvtq_s32_f32(vmulq_n_f32(vmulq_f32(vcvtq_f32_u32(bytes), colour_scale_), 256.0f));
      const uint8x8_t packed = vqmovun_s16(vcombine_s16(vqmovn_s32(scaled), vdup_n_s16(0)));
      const uint8x16_t place = vreinterpretq_u8_u32(vsetq_lane_u32(vget_lane_u32(vreinterpret_u32_u8(packed), 0),
                                                                    vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_f32(middles[i]))), 3));
      const uint8x16_t light = vreinterpretq_u8_u16(vcombine_u16(Pack(normals[i]), Pack(vld1q_f32(mixed))));
      const uint8x16_t look = vreinterpretq_u8_u16(vcombine_u16(Pack(vld1q_f32(soft)), Pack(vld1q_f32(rest))));

      const std::array<Floats, 3> base{MulAdd(widths[i], vdupq_laneq_f32(shapes[i], 0), corners[i]), MulAdd(widths[i], half, corners[i]),
                                       MulAdd(widths[i], vdupq_laneq_f32(shapes[i], 1), corners[i])};
      const std::array<Floats, 3> steps{vdupq_laneq_f32(shapes[i], 2), half, vdupq_laneq_f32(shapes[i], 3)};
      const bool hidden = state[i][112] == 0;
      std::array<Floats, kMostPoints + 3> squares;
      alignas(8) std::array<uint16_t, kMostPoints + 3> spans;
      for (uint32_t k = 0; k < points_; ++k) {
        const Place p = places_[k];
        Floats at = MulAdd(rises[i], steps[p.b], base[p.a]);
        if (hidden) at = vmulq_f32(at, zero);
        uint8_t* const vertex = out + k * kVertexBytes;
        vst1q_u8(vertex, place);
        vst1q_u8(vertex + 16, light);
        vst1q_u8(vertex + 32, look);
        Store(vertex + 48, at);
        const Floats off = vsubq_f32(middles[i], at);
        squares[k] = vsetq_lane_f32(0.0f, vmulq_f32(off, off), 3);
      }
      for (uint32_t k = points_; k % kGroup; ++k) squares[k] = zero;
      const Floats reach_now = vdupq_n_f32(reaches[i]);
      for (uint32_t k = 0; k < points_; k += kGroup) {
        const Floats square = vpaddq_f32(vpaddq_f32(squares[k], squares[k + 1]), vpaddq_f32(squares[k + 2], squares[k + 3]));
        const Floats long_ = vmulq_f32(square, Inverse(square));
        const uint32x4_t kept = vandq_u32(vcgeq_f32(square, vdupq_laneq_f32(shortest_, 0)), vreinterpretq_u32_f32(long_));
        vst1_u16(&spans[k], Pack(vmulq_f32(vreinterpretq_f32_u32(kept), reach_now)));
      }
      for (uint32_t k = 0; k < points_; ++k) {
        const Place p = places_[k];
        const uint64_t uv = uint64_t(u[p.a][i]) | uint64_t(v[p.b][i]) << 16;
        const uint64_t both[2] = {uv | uint64_t(u2[p.a][i]) << 32 | uint64_t(v2[p.b][i]) << 48, uv | uint64_t(spans[k]) << 32};
        std::memcpy(out + k * kVertexBytes + 64, both, sizeof(both));
      }
      out += points_ * kVertexBytes;
    }
  }

  uint8_t* const base_;
  const uint8_t* const settings_;
  Sines sines_;
  Fields fields_;
  const uint32_t points_;
  const Floats camera_;
  const uint8_t* const table_;
  const uint32_t columns_, frames_;
  const float column_, row_;
  uint32_t next_, state_;
  std::array<Place, kMostPoints> places_;
  Floats colour_scale_, shortest_, steep_;
  float nothing_, random_scale_, flip_u_, flip_v_;
  const uint8_t* randoms_;
};

uint32_t Listed(uint8_t* base, uint32_t list, uint32_t from) {
  const uint32_t buffer = Host(base, Get(Host(base, kDrawBuffer)))[2];
  return Get(Host(base, list + (buffer + from) * 4));
}

template <class... Values>
uint32_t Ask(PPCContext& ctx, uint8_t* base, uint32_t function, Values... values) {
  PPCRegister* const registers[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7};
  uint32_t i = 0;
  ((registers[i++]->u64 = uint32_t(values)), ...);
  CallGuest(ctx, base, function);
  return ctx.r3.u32;
}

Frames FindFrames(PPCContext& ctx, uint8_t* base, uint32_t shader, uint32_t frame) {
  Put(Host(base, frame + 80), 0);
  Ask(ctx, base, kFindVariable, shader, kFramesVariable, frame + 96);
  ctx.r4.u64 = frame + 80;
  ctx.r6.u64 = frame + 88;
  CallGuest(ctx, base, kFrameTable);
  return {Get(Host(base, frame + 80)), Get(Host(base, frame + 88)), Get(Host(base, frame + 96))};
}

void DrawVertices(PPCContext& ctx, uint8_t* base, const SpriteBatch& batch, uint32_t frame) {
  const uint32_t shader = batch.rule + 312;
  if (!Ask(ctx, base, kBeginPass, shader)) return;
  const Frames frames = FindFrames(ctx, base, shader, frame);
  Facing facing(base, batch, frames, frame + kFieldsAt);
  const uint32_t count = Listed(base, batch.list, 5), bytes = count * facing.points() * kVertexBytes;
  Ask(ctx, base, kBeginVertices, count, facing.points(), 0);
  const uint32_t vertices = Get(Host(base, kVertices));
  ctx.fpscr.enableFlushMode();
  facing.Write(Listed(base, batch.list, 1), count, Host(base, vertices));
  Mark(base, vertices, bytes);
  Put(Host(base, kVertices), vertices + bytes);
  if (facing.points() == 9) Ask(ctx, base, kEndIndexed, Get(Host(base, kDevice)));
  else Ask(ctx, base, kEndQuads, vertices + bytes);
  const uint32_t pass = Get(Host(base, Get(Host(base, shader + 12)) + 4));
  Ask(ctx, base, kEndPass, pass);
  Ask(ctx, base, kEndEffect, pass);
  Ask(ctx, base, kSetIndices, 0);
}

bool AskSetup(PPCContext& ctx, uint8_t* base, const SpriteBatch& batch, uint32_t setup) {
  const uint32_t buffer = Host(base, Get(Host(base, kDrawBuffer)))[2];
  const Floats box = Load(Host(base, batch.list + (buffer + 8) * 32 + 16)), reach = vdupq_laneq_f32(box, 3);
  const Floats low = vsubq_f32(box, reach), high = vaddq_f32(box, reach);
  if (vminvq_u32(vsetq_lane_u32(~0u, vcgeq_f32(high, low), 3)) == 0) return true;
  const auto put = [](PPCVRegister& to, Floats v) {
    const Floats turned = vrev64q_f32(v);
    vst1q_f32(to.f32, vextq_f32(turned, turned, 2));
  };
  put(ctx.v1, low);
  put(ctx.v2, high);
  const uint32_t effect = Get(Host(base, batch.rule + 324));
  return Ask(ctx, base, Get(Host(base, Get(Host(base, setup)) + 12)), setup, batch.effect, batch.list, Get(Host(base, batch.rule + 368)),
             effect ? Get(Host(base, effect + 4)) : 0) & 0xFF;
}

}  // namespace

bool FacesCamera(uint8_t* base, const SpriteBatch& batch) {
  const uint8_t* const settings = Host(base, batch.settings);
  if (Get(settings + 48) || settings[72] & 1 || Get(Host(base, batch.rule + 340))) return false;
  return Listed(base, batch.list, 5) <= kMostBytes / (settings[73] & 1 ? 9 : 4) / kVertexBytes &&
         Get16(Host(base, batch.rule + 312 + 44)) <= kMostVariables;
}

void DrawFacing(PPCContext& ctx, uint8_t* base, const SpriteBatch& batch) {
  const auto stack = ctx.r1;
  const uint32_t outer = stack.u32 - kOuterFrame, inner = outer - kInnerFrame;
  Put(Host(base, outer), stack.u32);
  Put(Host(base, inner), outer);
  ctx.r1.u64 = outer;
  ctx.fpscr.enableFlushMode();
  Ask(ctx, base, kSort, batch.list);
  Ask(ctx, base, kSetStates, batch.rule + 208, 0);
  Ask(ctx, base, kResetWorld);
  Ask(ctx, base, kSetShaderValues, batch.rule + 312, Get(Host(base, batch.rule + 212)));
  const uint32_t setup = Get(Host(base, batch.effect + 260));
  if (!setup || AskSetup(ctx, base, batch, setup)) {
    ctx.r1.u64 = inner;
    ctx.fpscr.enableFlushMode();
    DrawVertices(ctx, base, batch, inner);
    ctx.r1.u64 = outer;
    if (setup && !(Get(Host(base, batch.effect + 404)) & 4))
      Ask(ctx, base, Get(Host(base, Get(Host(base, setup)) + 16)), setup, batch.effect, batch.list);
    Ask(ctx, base, kClearShaderValues, batch.rule + 312);
  }
  ctx.r1 = stack;
}

}  // namespace gtav::ptx
