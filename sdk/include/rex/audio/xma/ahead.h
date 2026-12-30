#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>

#include <rex/audio/xma/context.h>
#include <rex/thread.h>

struct AVCodecContext;
struct FFXmaFramesState;

namespace rex::audio {

struct XmaAheadRun {
  static constexpr uint32_t kPackets = 3;
  static constexpr uint32_t kFrames = 16;
  static constexpr uint32_t kPrevBytes = 1024;
  static constexpr uint32_t kFrameBytes = 8 * 1024;
  static constexpr uint32_t kPcmBytes = kFrames * XmaContext::kBytesPerFrameChannel;

  enum State : uint32_t { kFree, kFilling, kQueued, kDecoding, kDone, kDropped };

  struct Frame {
    uint32_t offset;
    uint32_t size;
    bool decoded;
  };

  uint32_t frame_limit() const { return kFrames >> uint32_t(stereo); }
  uint32_t pcm_bytes() const { return XmaContext::kBytesPerFrameChannel << uint32_t(stereo); }
  const uint8_t* frame_data(uint32_t index) const { return bytes.data() + frames[index].offset; }
  const uint8_t* frame_pcm(uint32_t index) const { return pcm.data() + size_t(index) * pcm_bytes(); }

  std::atomic<uint32_t> state{kFree};
  std::atomic<uint32_t> ready{0};
  std::atomic<uint32_t> passed{0};
  std::atomic<uint64_t> order{0};
  int sample_rate = 0;
  bool stereo = false;
  uint32_t csr = 0;
  uint32_t first_bit = 0;
  uint32_t loop_end = 0;
  uint32_t packet_count = 0;
  uint32_t prev_size = 0;
  std::array<uint32_t, kPackets> packet_bit;
  std::array<Frame, kFrames> frames;
  std::array<uint8_t, kPrevBytes + XmaContext::kXmaPacketPadding> prev;
  std::array<uint8_t, kPackets * XmaContext::kBytesPerPacket> packets;
  std::array<uint8_t, kFrameBytes> bytes;
  alignas(16) std::array<uint8_t, kPcmBytes> pcm;
};

class XmaAhead {
 public:
  XmaAhead();
  ~XmaAhead();

  static XmaAhead* Get() { return instance_; }

  XmaAheadRun* Take();
  void Queue(XmaAheadRun* run);
  static void Drop(XmaAheadRun* run);
  static bool Spent(const XmaAheadRun& run, uint32_t used);

  uint64_t TakeRuns() { return runs_queued_.exchange(0, std::memory_order_relaxed); }
  uint64_t TakeRefused() { return runs_refused_.exchange(0, std::memory_order_relaxed); }

 private:
  static constexpr size_t kRuns = 16;

  void Main();
  XmaAheadRun* NextQueued();
  void Decode(XmaAheadRun& run);
  AVCodecContext* CodecOf(const XmaAheadRun& run);

  static inline XmaAhead* instance_ = nullptr;

  std::array<XmaAheadRun, kRuns> runs_;
  std::array<AVCodecContext*, std::size(kIdToSampleRate) * 2> codecs_{};
  std::unique_ptr<FFXmaFramesState> state_;
  std::unique_ptr<rex::thread::Event> wake_;
  std::atomic<uint64_t> next_order_{0};
  std::atomic<uint64_t> runs_queued_{0};
  std::atomic<uint64_t> runs_refused_{0};
  std::atomic<bool> running_{true};
  std::thread thread_;
};

AVCodecContext* OpenXmaCodec(int sample_rate, int channels);
int DecodeXmaSamples(AVCodecContext* codec, FFXmaFramesState* state, const uint8_t* data, int size, bool stereo,
                     uint8_t* pcm);

}  // namespace rex::audio
