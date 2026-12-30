#include <algorithm>
#include <cstring>

#include <rex/audio/xma/ahead.h>
#include <rex/audio/xma/frame_guard.h>
#include <rex/audio/xma/helpers.h>
#include <rex/platform.h>
#include <rex/platform/fpscr.h>

#if REX_PLATFORM_SWITCH
#include "../core/threading_switch.h"
#endif

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavcodec/xmaframes.h"
}

namespace rex::audio {
namespace {

constexpr uint32_t kPacketBits = XmaContext::kBitsPerPacket;
constexpr uint32_t kHeaderBits = XmaContext::kBitsPerPacketHeader;
constexpr uint32_t kDataBytes = XmaContext::kBytesPerPacketData;

class FrameWalk {
 public:
  explicit FrameWalk(XmaAheadRun& run) : run_(run), bit_(run.first_bit) {}

  bool Next(XmaAheadRun::Frame& out) {
    while (!finished_ && packet_ < run_.packet_count) {
      uint8_t* const packet = Packet(packet_);
      bit_ = std::max(bit_, xma::GetPacketFrameOffset(packet));
      if (bit_ >= kPacketBits || xma::GetPacketSkipCount(packet) == 0xFF) {
        NextPacket();
        continue;
      }
      const kPacketInfo info = xma::WalkPacket(packet, bit_);
      const bool has_next = packet_ + 1 < run_.packet_count;
      uint32_t bits = info.current_frame_size_;
      if (!bits) {
        if (!has_next) return false;
        bits = SplitHeader();
        if (!bits) {
          NextPacket();
          continue;
        }
      }
      if (bits > kPacketBits - bit_ && !has_next) return false;
      if (!Cut(bits, out)) return false;
      finished_ = run_.loop_end && run_.packet_bit[packet_] + bit_ == run_.loop_end;
      bit_ += bits;
      if (info.isLastFrameInPacket() || bit_ >= kPacketBits) NextPacket();
      return true;
    }
    return false;
  }

 private:
  uint8_t* Packet(uint32_t index) { return run_.packets.data() + size_t(index) * XmaContext::kBytesPerPacket; }

  void NextPacket() {
    bit_ = 0;
    ++packet_;
  }

  uint32_t SplitHeader() {
    const uint32_t bits = XmaContext::JoinedFrameSize(Packet(packet_), Packet(packet_ + 1), bit_);
    return bits == xma::kMaxFrameLength ? 0 : bits;
  }

  bool Cut(uint32_t bits, XmaAheadRun::Frame& out) {
    const size_t room = run_.bytes.size() - used_;
    if (room <= XmaContext::kXmaPacketPadding ||
        !xma::FrameFitsCopy(bit_, bits, kHeaderBits, XmaContext::kBitsPerFrameHeader, kDataBytes * 2 * 8,
                            room - XmaContext::kXmaPacketPadding)) {
      return false;
    }
    out.offset = used_;
    const uint8_t* const second_half =
        packet_ + 1 < run_.packet_count ? Packet(packet_ + 1) + XmaContext::kBytesPerPacketHeader : nullptr;
    out.size = XmaContext::CutFrame(Packet(packet_), second_half, bit_, bits, run_.bytes.data() + used_, room);
    used_ += out.size + uint32_t(XmaContext::kXmaPacketPadding);
    return true;
  }

  XmaAheadRun& run_;
  uint32_t packet_ = 0;
  uint32_t bit_;
  uint32_t used_ = 0;
  bool finished_ = false;
};

}  // namespace

XmaAhead::XmaAhead()
    : state_(std::make_unique<FFXmaFramesState>()), wake_(rex::thread::Event::CreateAutoResetEvent(false)) {
  instance_ = this;
  thread_ = std::thread([this] { Main(); });
}

XmaAhead::~XmaAhead() {
  instance_ = nullptr;
  running_.store(false, std::memory_order_release);
  wake_->Set();
  thread_.join();
  for (AVCodecContext*& codec : codecs_) avcodec_free_context(&codec);
}

XmaAheadRun* XmaAhead::Take() {
  for (XmaAheadRun& run : runs_) {
    uint32_t expected = XmaAheadRun::kFree;
    if (run.state.load(std::memory_order_relaxed) == XmaAheadRun::kFree &&
        run.state.compare_exchange_strong(expected, XmaAheadRun::kFilling, std::memory_order_acquire)) {
      return &run;
    }
  }
  runs_refused_.fetch_add(1, std::memory_order_relaxed);
  return nullptr;
}

void XmaAhead::Queue(XmaAheadRun* run) {
  run->ready.store(0, std::memory_order_relaxed);
  run->passed.store(0, std::memory_order_relaxed);
  run->order.store(next_order_.fetch_add(1, std::memory_order_relaxed), std::memory_order_relaxed);
  run->state.store(XmaAheadRun::kQueued, std::memory_order_release);
  runs_queued_.fetch_add(1, std::memory_order_relaxed);
  wake_->Set();
}

void XmaAhead::Drop(XmaAheadRun* run) {
  uint32_t state = run->state.load(std::memory_order_acquire);
  uint32_t next;
  do {
    next = state == XmaAheadRun::kDecoding ? XmaAheadRun::kDropped : XmaAheadRun::kFree;
  } while (!run->state.compare_exchange_weak(state, next, std::memory_order_acq_rel, std::memory_order_acquire));
}

bool XmaAhead::Spent(const XmaAheadRun& run, uint32_t used) {
  switch (run.state.load(std::memory_order_acquire)) {
    case XmaAheadRun::kDone:
      return used >= run.ready.load(std::memory_order_acquire);
    case XmaAheadRun::kDecoding:
      return used >= run.frame_limit();
    default:
      return true;
  }
}

void XmaAhead::Main() {
  rex::thread::set_current_thread_name("XMA Ahead");
#if REX_PLATFORM_SWITCH
  RexSwitchUnpinCurrentThread(-1);
  RexSwitchSetCurrentThreadPriority(REX_SWITCH_PRIO_GUEST);
#endif
  while (running_.load(std::memory_order_acquire)) {
    XmaAheadRun* const run = NextQueued();
    if (!run) {
      rex::thread::Wait(wake_.get(), false);
      continue;
    }
    Decode(*run);
    uint32_t expected = XmaAheadRun::kDecoding;
    if (!run->state.compare_exchange_strong(expected, XmaAheadRun::kDone, std::memory_order_acq_rel)) {
      run->state.store(XmaAheadRun::kFree, std::memory_order_release);
    }
  }
}

XmaAheadRun* XmaAhead::NextQueued() {
  for (;;) {
    XmaAheadRun* oldest = nullptr;
    for (XmaAheadRun& run : runs_) {
      if (run.state.load(std::memory_order_acquire) == XmaAheadRun::kQueued &&
          (!oldest || run.order.load(std::memory_order_relaxed) < oldest->order.load(std::memory_order_relaxed))) {
        oldest = &run;
      }
    }
    uint32_t expected = XmaAheadRun::kQueued;
    if (!oldest || oldest->state.compare_exchange_strong(expected, XmaAheadRun::kDecoding, std::memory_order_acq_rel)) {
      return oldest;
    }
  }
}

void XmaAhead::Decode(XmaAheadRun& run) {
  AVCodecContext* const codec = CodecOf(run);
  if (!codec) return;
  rex::platform::FPSCRPlatform::setcsr(run.csr);
  FrameWalk walk(run);
  const uint8_t* last = run.prev.data();
  uint32_t last_size = run.prev_size;
  bool behind = true;
  for (uint32_t i = 0; i < run.frame_limit(); ++i) {
    if (run.state.load(std::memory_order_relaxed) != XmaAheadRun::kDecoding) return;
    XmaAheadRun::Frame& frame = run.frames[i];
    if (!walk.Next(frame)) return;
    const uint8_t* const data = run.frame_data(i);
    frame.decoded = false;
    if (run.passed.load(std::memory_order_acquire) > i) {
      behind = true;
    } else {
      if (behind) {
        ff_xmaframes_state_reset(state_.get());
        if (DecodeXmaSamples(codec, state_.get(), last, int(last_size), run.stereo, nullptr) <= 0) return;
        behind = false;
      }
      uint8_t* const pcm = run.pcm.data() + size_t(i) * run.pcm_bytes();
      if (DecodeXmaSamples(codec, state_.get(), data, int(frame.size), run.stereo, pcm) <= 0) return;
      frame.decoded = true;
    }
    last = data;
    last_size = frame.size;
    run.ready.store(i + 1, std::memory_order_release);
  }
}

AVCodecContext* XmaAhead::CodecOf(const XmaAheadRun& run) {
  const auto rate = std::find(std::begin(kIdToSampleRate), std::end(kIdToSampleRate), run.sample_rate);
  AVCodecContext*& codec = codecs_[size_t(rate - std::begin(kIdToSampleRate)) * 2 + size_t(run.stereo)];
  if (!codec) codec = OpenXmaCodec(run.sample_rate, run.stereo ? 2 : 1);
  return codec;
}

}  // namespace rex::audio
