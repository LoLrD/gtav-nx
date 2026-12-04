/**
******************************************************************************
* Xenia : Xbox 360 Emulator Research Project                                 *
******************************************************************************
* Copyright 2021 Ben Vanik. All rights reserved.                             *
* Released under the BSD license - see LICENSE in the root for more details. *
******************************************************************************
*
* @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
*/

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <rex/audio/xma/context.h>
#include <rex/audio/xma/decoder.h>
#include <rex/audio/xma/helpers.h>
#include <rex/cvar.h>
#include <rex/dbg.h>
#include <rex/logging.h>
#include <rex/memory/ring_buffer.h>
#include <rex/platform.h>
#include <rex/stream.h>
#include <rex/filesystem.h>

#if defined(__aarch64__) && !REX_ARCH_AMD64
#include <arm_neon.h>
#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif
#endif

extern "C" {
#if REX_COMPILER_MSVC
#pragma warning(push)
#pragma warning(disable : 4101 4244 5033)
#endif
#include "libavcodec/avcodec.h"
#include "libavutil/error.h"
#if REX_COMPILER_MSVC
#pragma warning(pop)
#endif
}  // extern "C"

REXCVAR_DEFINE_BOOL(audio_xma_diag, true, "Audio",
                    "Stuck-voice diagnostics, measurement only (nothing decoded changes): logs a context that "
                    "writes the same non-silent 256-byte block many times in a row, a context that is still "
                    "kicked but has produced nothing for a second, and loops whose start and end are the same "
                    "frame; counts them in the 10 s report ('XMA:' on the audio line). Hashes each block written "
                    "(about 165 contexts/s, a few blocks each)");

REXCVAR_DEFINE_BOOL(audio_xma_loop_zero_end_off, true, "Audio",
                    "XMA loops whose end offset is below the first frame of a packet (loop_end < 32 bits, "
                    "typically loop count 255 with start = end = 0) are treated as no loop, as on the hardware: "
                    "no frame can start at such an offset, so the loop end is never reached. false = old "
                    "behavior (the offset was clamped to 32, the first frame of the buffer became the loop end "
                    "and the context repeated its first 128-sample subframe forever: the 344.5 Hz buzz)");

#if defined(__SWITCH__)
// switch_perf.cpp (in the executable): 56 = repeated-block runs, 57 = stalls of 1 s or more,
// 58 = output blocks written by the XMA contexts.
extern "C" void RexSwitchPerfAdd(unsigned id, uint64_t value);
#define REX_XMA_PERF_ADD(id, value) RexSwitchPerfAdd((id), (value))
#else
#define REX_XMA_PERF_ADD(id, value) ((void)0)
#endif

// Credits for most of this code goes to:
// https://github.com/koolkdev/libertyv/blob/master/libav_wrapper/xma2dec.c

REXCVAR_DEFINE_INT32(audio_dump_xma_s, 0, "Audio",
                     "Diagnostic: seconds of each XMA context that are saved to "
                     "xma_<context>_frames/output_<hz>.wav next to the executable; 0 = none");
REXCVAR_DEFINE_INT32(audio_dump_xma_from_s, 0, "Audio",
                     "Diagnostic: seconds after the first XMA audio before starting to dump");
REXCVAR_DEFINE_INT32(audio_dump_xma_contexts, 12, "Audio",
                     "Diagnostic: maximum number of XMA contexts that are dumped");
REXCVAR_DEFINE_INT32(audio_dump_xma_mb, 32, "Audio",
                     "Diagnostic: maximum MB of accumulated XMA audio not yet written");
REXCVAR_DEFINE_INT32(audio_dump_xma_min_s, 2, "Audio",
                     "Diagnostic: minimum seconds of an XMA sound that are saved when it ends");

namespace {

// Robotic audio diagnostic: 16-bit big-endian PCM of an XMA context, kept in memory until the
// requested seconds are collected, then written as a little-endian WAV in one go.
struct XmaDump {
  uint32_t frequency = 0;
  uint32_t channels = 0;
  std::vector<int16_t> samples;
  bool written = false;
  uint32_t sequence = 0;  // segment number in the file name
};

std::mutex dump_xma_mutex;
std::map<std::pair<uint32_t, int>, XmaDump> dumped_xma;  // (context, 0 frames / 1 output)
uint32_t dumped_files_xma = 0;
uint32_t dumped_sequence_xma = 0;
uint32_t recorded_xma = 0;
size_t accumulated_samples_xma = 0;  // total of the dumps not yet written
// Contexts currently accumulating (at most audio_dump_xma_contexts): with all of them at once
// the memory cap filled up and none got written.
std::set<uint32_t> dumped_contexts_xma;
bool dump_xma_with_clock = false;
std::chrono::steady_clock::time_point dump_xma_start;

// Written on a separate thread: on the Switch SD the file can take a while, and the caller holds
// the context lock on the game's audio thread.
void WriteDumpXmaInThread(uint32_t context, int type, const XmaDump& v) {
  const std::string number = std::to_string(context);
  const auto path = rex::filesystem::GetExecutableFolder() /
                    ("xma_" + std::string(number.size() < 3 ? 3 - number.size() : 0, '0') + number + "_" +
                     std::to_string(v.sequence) + (type ? "_output_" : "_frames_") +
                     std::to_string(v.frequency) + ".wav");
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) {
    return;
  }
  const uint32_t bytes = uint32_t(v.samples.size() * 2);
  const auto u32 = [&](uint32_t x) { file.write(reinterpret_cast<const char*>(&x), 4); };
  const auto u16 = [&](uint16_t x) { file.write(reinterpret_cast<const char*>(&x), 2); };
  file.write("RIFF", 4);
  u32(36 + bytes);
  file.write("WAVEfmt ", 8);
  u32(16);
  u16(1);  // PCM
  u16(uint16_t(v.channels));
  u32(v.frequency);
  u32(v.frequency * v.channels * 2);
  u16(uint16_t(v.channels * 2));
  u16(16);
  file.write("data", 4);
  u32(bytes);
  file.write(reinterpret_cast<const char*>(v.samples.data()), bytes);
  REXAPU_INFO("XMA: dump {} of context {}: {} samples at {} Hz, {} channels",
              type ? "of output" : "of frames", context, v.samples.size() / v.channels,
              v.frequency, v.channels);
}

// Dumps are written on a single thread that lives until the process ends: on the Switch SD a file
// can take seconds and the game's audio thread must not wait for that. There is no thread per file:
// on the Switch, std::thread::detach() threw std::system_error (the writer thread had already
// finished) and the game closed. If the thread cannot be created, the file is written immediately.
class DumpedWriter {
 public:
  static void Enqueue(std::function<void()> work) {
    static DumpedWriter* const writer = Create();  // never destroyed
    if (!writer) {
      work();
      return;
    }
    {
      std::lock_guard<std::mutex> latch(writer->mutex_);
      writer->queue_.push_back(std::move(work));
    }
    writer->warning_.notify_one();
  }

 private:
  DumpedWriter() : thread_([this]() { Loop(); }) {}

  static DumpedWriter* Create() {
    try {
      return new DumpedWriter();
    } catch (const std::system_error&) {
      return nullptr;
    }
  }

  void Loop() {
    for (;;) {
      std::function<void()> work;
      {
        std::unique_lock<std::mutex> latch(mutex_);
        warning_.wait(latch, [this]() { return !queue_.empty(); });
        work = std::move(queue_.front());
        queue_.pop_front();
      }
      work();
    }
  }

  std::mutex mutex_;
  std::condition_variable warning_;
  std::deque<std::function<void()>> queue_;
  std::thread thread_;  // last: it starts with the other members already constructed
};

void WriteDumpXma(uint32_t context, int type, XmaDump& v) {
  XmaDump copy;
  copy.frequency = v.frequency;
  copy.channels = v.channels;
  copy.sequence = v.sequence;
  copy.samples = std::move(v.samples);
  DumpedWriter::Enqueue([context, type, copy = std::move(copy)]() {
    WriteDumpXmaInThread(context, type, copy);
  });
}

void DumpXma(uint32_t context, int type, uint32_t frequency, uint32_t channels, const uint8_t* be,
               size_t bytes) {
  const int32_t seconds = REXCVAR_GET(audio_dump_xma_s);
  if (seconds <= 0 || !frequency || !channels) {
    return;
  }
  std::lock_guard<std::mutex> latch(dump_xma_mutex);
  if (!dump_xma_with_clock) {
    dump_xma_with_clock = true;
    dump_xma_start = std::chrono::steady_clock::now();
  }
  if (std::chrono::steady_clock::now() - dump_xma_start <
      std::chrono::seconds(std::max(REXCVAR_GET(audio_dump_xma_from_s), 0))) {
    return;
  }
  if (dumped_files_xma >= 2 * uint32_t(std::max(REXCVAR_GET(audio_dump_xma_contexts), 0))) {
    return;
  }
  if (const auto written = dumped_xma.find({context, type});
      written != dumped_xma.end() && written->second.written) {
    return;
  }
  if (!dumped_contexts_xma.count(context)) {
    if (dumped_contexts_xma.size() >=
        size_t(std::max(REXCVAR_GET(audio_dump_xma_contexts), 0))) {
      return;
    }
    dumped_contexts_xma.insert(context);
  }
  XmaDump& v = dumped_xma[{context, type}];
  if (!v.samples.empty() && (v.frequency != frequency || v.channels != channels)) {
    // A different format in the same context: start over.
    accumulated_samples_xma -= v.samples.size();
    v.samples = std::vector<int16_t>();
  }
  if (v.samples.empty() && type == 0 && recorded_xma < 64) {
    ++recorded_xma;
    REXAPU_INFO("XMA: context {} with audio at {} Hz, {} channels", context, frequency, channels);
  }
  if (v.samples.empty()) {
    v.sequence = ++dumped_sequence_xma;
  }
  v.frequency = frequency;
  v.channels = channels;
  const size_t cap = size_t(std::max(REXCVAR_GET(audio_dump_xma_mb), 1)) * (1024 * 1024 / 2);
  if (accumulated_samples_xma + bytes / 2 > cap) {
    // It does not fit: this context starts over so the dump has no gap.
    accumulated_samples_xma -= v.samples.size();
    v.samples = std::vector<int16_t>();
    return;
  }
  accumulated_samples_xma += bytes / 2;
  for (size_t i = 0; i + 1 < bytes; i += 2) {
    v.samples.push_back(int16_t(uint16_t((uint16_t(be[i]) << 8) | be[i + 1])));
  }
  if (v.samples.size() >= size_t(seconds) * frequency * channels) {
    ++dumped_files_xma;
    v.written = true;
    accumulated_samples_xma -= v.samples.size();
    WriteDumpXma(context, type, v);  // takes the samples
    v.samples = std::vector<int16_t>();
    const auto other = dumped_xma.find({context, 1 - type});
    if (other == dumped_xma.end() || other->second.written) {
      dumped_contexts_xma.erase(context);  // it has written its part: frees its slot
    }
  }
}

// Another sound in the context: what was accumulated is no longer continuous with what follows.
void ResetDumpXma(uint32_t context) {
  if (REXCVAR_GET(audio_dump_xma_s) <= 0) {
    return;
  }
  std::lock_guard<std::mutex> latch(dump_xma_mutex);
  for (int type = 0; type < 2; ++type) {
    const auto it = dumped_xma.find({context, type});
    if (it != dumped_xma.end() && !it->second.written) {
      XmaDump& v = it->second;
      accumulated_samples_xma -= v.samples.size();
      // The sound has ended: if it is long enough it is saved as a segment.
      const size_t min = size_t(std::max(REXCVAR_GET(audio_dump_xma_min_s), 1)) *
                            std::max<uint32_t>(v.frequency, 1) * std::max<uint32_t>(v.channels, 1);
      if (v.frequency && v.samples.size() >= min &&
          dumped_files_xma < 2 * uint32_t(std::max(REXCVAR_GET(audio_dump_xma_contexts), 0))) {
        ++dumped_files_xma;
        WriteDumpXma(context, type, v);
      }
      dumped_xma.erase(it);
    }
  }
  dumped_contexts_xma.erase(context);  // the sound has ended: frees its slot
}

}  // namespace

// Loud audio burst hunt (gtav): xma_trace logs each context's decoded frames that are near full
// scale or jump 20 dB over that context's previous frame, plus every "starved on input" reset;
// xma_starved_reset=false turns that reset off for an A/B run.
// Off: flushing (ffmpeg-gtav.patch xmaframes_flush, even with the full fresh-context reset) gave
// 13-16 audio bursts in the scripted boot capture where reopening gave 4 (audio_bursts.py, 10-30);
// reopening costs the audio thread ~20% (table setup) but that thread does not limit the fps.
REXCVAR_DEFINE_BOOL(xma_flush_streams, false, "Audio",
                    "Experiment: a new XMA stream flushes the decoder instead of reopening it (rebuilding its "
                    "tables); more audio bursts in tests");
REXCVAR_DEFINE_INT32(xma_fresh_contexts, 3, "Audio",
                     "Decoder contexts per format kept opened ahead on a background thread: a new XMA stream "
                     "takes one instead of reopening its own (same fresh state, without rebuilding the codec "
                     "tables on the audio thread); 0 = reopen in place");
REXCVAR_DEFINE_BOOL(xma_trace, false, "Audio", "Log loud decoded XMA frames and starved-input resets");
REXCVAR_DEFINE_BOOL(xma_direct_decode, false, "Audio",
                    "Decode each XMA frame with the codec's decode callback instead of avcodec_send_packet / "
                    "avcodec_receive_frame: same samples, without the per-frame packet reference, bitstream filter "
                    "and skip-samples side data allocations");
REXCVAR_DEFINE_BOOL(xma_verify_flush, false, "Audio",
                    "Diagnostic: the first 4 frames after a decoder flush (xma_flush_streams, or a context that was "
                    "kicked quiet) are also decoded by a freshly opened decoder and compared bit for bit ([xma] "
                    "report line)");
REXCVAR_DEFINE_STRING(xma_dump_raw, "", "Audio", "Write every decoded XMA frame (with context and rate) to this file");
REXCVAR_DEFINE_BOOL(xma_persistent_enable, false, "Audio",
                    "XMA contexts stay enabled until the game disables them (as the hardware does) and decode "
                    "whenever they have input and output space; off = one decode pass per kick");
REXCVAR_DEFINE_BOOL(xma_output_keep_free_block, false, "Audio",
                    "Never fill an XMA output ring completely (write == read must mean empty)");
REXCVAR_DEFINE_BOOL(xma_kick_one_decode, false, "Audio",
                    "A kick delivers at most subframe_decode_count output blocks, as the hardware does. GTA V "
                    "primes the next block of a cutscene stream with one kick and waits for those blocks; "
                    "filling the whole ring (write == read, valid cleared) left that channel waiting forever");
REXCVAR_DEFINE_BOOL(xma_flush_tail, true, "Audio",
                    "When a context is kicked with no input left, deliver the last decoded frame's tail held "
                    "back for realignment (it waits for the next frame otherwise). GTA V stream channels "
                    "count every sample of a block before playing the next; without it a cutscene channel "
                    "stopped 384 samples short and the dialogue stopped after the first block");
REXCVAR_DEFINE_BOOL(xma_trace_buffers, false, "Audio",
                    "Log every XMA input buffer swap and every buffer the game (re)validates, per context");
REXCVAR_DEFINE_BOOL(xma_starved_reset, true, "Audio",
                    "Reset output write_offset to read_offset when a context runs out of input");

REXCVAR_DEFINE_BOOL(xma_frame_cache, true, "Audio",
                    "XMA: a frame met before right after the same previous frame, in the same format, takes the "
                    "samples decoded then instead of FFmpeg's decode");
REXCVAR_DEFINE_BOOL(xma_frame_cache_verify, false, "Audio",
                    "XMA frame cache: decode every frame anyway and compare the cached samples with FFmpeg's");
REXCVAR_DEFINE_INT32(xma_frame_cache_mb, 24, "Audio", "XMA frame cache: memory for the decoded frames");

namespace rex::audio {

namespace {

struct FrameNode {
  uint64_t key = 0;
  uint64_t format = 0;
  uint32_t prev_size = 0;
  uint32_t packet_size = 0;
  uint32_t pcm_bytes = 0;
  uint32_t cost = 0;
  uint8_t referenced = 0;
  std::unique_ptr<uint8_t[]> data;
  const uint8_t* prev() const { return data.get(); }
  const uint8_t* packet() const { return data.get() + prev_size; }
  const uint8_t* pcm() const { return data.get() + prev_size + packet_size; }
};

struct FrameCache {
  std::mutex mutex;
  std::deque<FrameNode> nodes;
  std::vector<uint32_t> free_nodes;
  size_t hand = 0;
  struct KeySlot {
    uint64_t key = 0;
    uint32_t index_plus1 = 0;
  };
  std::vector<KeySlot> table = std::vector<KeySlot>(size_t(1) << 16);
  size_t table_used = 0;
  size_t bytes = 0;
  size_t live = 0;
  uint64_t answered = 0, decoded = 0, caught_up = 0, unkeyed = 0, verified = 0, differ = 0, evicted = 0;
  uint64_t fresh = 0;
};
FrameCache& Cache() {
  static FrameCache c;
  return c;
}

uint64_t FormatKey(int sample_rate, bool stereo) { return uint64_t(uint32_t(sample_rate)) << 1 | uint64_t(stereo); }

uint64_t PacketKey(uint64_t seed, const uint8_t* data, size_t size) {
#if defined(__ARM_FEATURE_CRC32)
  uint32_t a = uint32_t(seed) ^ uint32_t(size), b = uint32_t(seed >> 32);
  size_t i = 0;
  for (; i + 16 <= size; i += 16) {
    uint64_t v0, v1;
    std::memcpy(&v0, data + i, 8);
    std::memcpy(&v1, data + i + 8, 8);
    a = __crc32cd(a, v0);
    b = __crc32cd(b, v1);
  }
  for (; i < size; ++i) a = __crc32cb(a, data[i]);
  return (uint64_t(b) << 32 | a) ^ seed * 0x9E3779B97F4A7C15ull;
#else
  uint64_t h = seed * 0x9E3779B97F4A7C15ull ^ size;
  size_t i = 0;
  for (; i + 8 <= size; i += 8) {
    uint64_t v;
    std::memcpy(&v, data + i, 8);
    h = (h ^ v) * 0xFF51AFD7ED558CCDull;
    h ^= h >> 29;
  }
  for (; i < size; ++i) h = (h ^ data[i]) * 0x100000001B3ull;
  return h ^ (h >> 32);
#endif
}

uint64_t PairKey(uint64_t prev_hash, uint64_t hash) {
  return hash ^ (prev_hash * 0xC2B2AE3D27D4EB4Full + 0x165667B19E3779F9ull);
}

size_t SlotOf(const FrameCache& c, uint64_t key) { return size_t(key ^ (key >> 32)) & (c.table.size() - 1); }

void InsertKey(FrameCache& c, uint64_t key, uint32_t index) {
  if ((c.table_used + 1) * 2 > c.table.size()) {
    std::vector<FrameCache::KeySlot> old(c.table.size() * 2);
    old.swap(c.table);
    for (const FrameCache::KeySlot& s : old) {
      if (!s.index_plus1) continue;
      size_t i = SlotOf(c, s.key);
      while (c.table[i].index_plus1) i = (i + 1) & (c.table.size() - 1);
      c.table[i] = s;
    }
  }
  size_t i = SlotOf(c, key);
  while (c.table[i].index_plus1) i = (i + 1) & (c.table.size() - 1);
  c.table[i].key = key;
  c.table[i].index_plus1 = index + 1;
  ++c.table_used;
}

void EraseKey(FrameCache& c, uint64_t key, uint32_t index) {
  const size_t mask = c.table.size() - 1;
  size_t i = SlotOf(c, key);
  for (;; i = (i + 1) & mask) {
    if (!c.table[i].index_plus1) return;
    if (c.table[i].index_plus1 == index + 1) break;
  }
  for (size_t j = i;;) {
    j = (j + 1) & mask;
    if (!c.table[j].index_plus1) break;
    const size_t home = SlotOf(c, c.table[j].key);
    const bool stays = i <= j ? (i < home && home <= j) : (i < home || home <= j);
    if (stays) continue;
    c.table[i] = c.table[j];
    i = j;
  }
  c.table[i] = FrameCache::KeySlot{};
  --c.table_used;
}

FrameNode* FindNode(FrameCache& c, uint64_t key, uint64_t format, const uint8_t* prev, uint32_t prev_size,
                    const uint8_t* data, uint32_t size, uint32_t pcm_bytes) {
  for (size_t i = SlotOf(c, key); c.table[i].index_plus1; i = (i + 1) & (c.table.size() - 1)) {
    if (c.table[i].key != key) continue;
    FrameNode& n = c.nodes[c.table[i].index_plus1 - 1];
    if (n.format != format || n.prev_size != prev_size || n.packet_size != size || n.pcm_bytes != pcm_bytes) continue;
    if (std::memcmp(n.packet(), data, size) == 0 && std::memcmp(n.prev(), prev, prev_size) == 0) return &n;
  }
  return nullptr;
}

bool EvictOne(FrameCache& c) {
  if (!c.live) return false;
  for (;;) {
    if (c.hand >= c.nodes.size()) c.hand = 0;
    const uint32_t index = uint32_t(c.hand++);
    FrameNode& n = c.nodes[index];
    if (!n.cost) continue;
    if (n.referenced) {
      n.referenced = 0;
      continue;
    }
    EraseKey(c, n.key, index);
    c.bytes -= n.cost;
    n.cost = 0;
    n.data.reset();
    c.free_nodes.push_back(index);
    --c.live;
    ++c.evicted;
    return true;
  }
}

void AddNode(FrameCache& c, uint64_t key, uint64_t format, const uint8_t* prev, uint32_t prev_size, const uint8_t* data,
             uint32_t size, const uint8_t* pcm, uint32_t pcm_bytes) {
  const size_t need = size_t(prev_size) + size + pcm_bytes;
  const size_t cost = sizeof(FrameNode) + need;
  const size_t limit = size_t(REXCVAR_GET(xma_frame_cache_mb)) << 20;
  if (cost > limit) return;
  std::unique_ptr<uint8_t[]> bytes(new (std::nothrow) uint8_t[need]);
  if (!bytes) {
    REXAPU_WARN("XMA frame cache: {} bytes refused by the allocator, the frame is not cached", need);
    return;
  }
  while (c.bytes + cost > limit && EvictOne(c)) {
  }
  uint32_t index;
  if (!c.free_nodes.empty()) {
    index = c.free_nodes.back();
    c.free_nodes.pop_back();
  } else {
    index = uint32_t(c.nodes.size());
    c.nodes.emplace_back();
  }
  FrameNode& n = c.nodes[index];
  n.key = key;
  n.format = format;
  n.prev_size = prev_size;
  n.packet_size = size;
  n.pcm_bytes = pcm_bytes;
  n.cost = uint32_t(cost);
  n.referenced = 0;
  n.data = std::move(bytes);
  std::memcpy(n.data.get(), prev, prev_size);
  std::memcpy(n.data.get() + prev_size, data, size);
  std::memcpy(n.data.get() + prev_size + size, pcm, pcm_bytes);
  InsertKey(c, key, index);
  c.bytes += cost;
  ++c.live;
}

std::string FrameCacheReport() {
  FrameCache& c = Cache();
  std::lock_guard<std::mutex> lock(c.mutex);
  if (!c.answered && !c.decoded) return {};
  std::string out = fmt::format(
      "XMA frame cache: {} frames answered, {} decoded ({:.1f} % answered), {} decoded again to catch the codec "
      "up, {} decoded unkeyed; verify {} checked, {} differ; {} nodes, {:.1f} MB, {} evicted; {} new sounds",
      c.answered, c.decoded, 100.0 * double(c.answered) / double(c.answered + c.decoded), c.caught_up, c.unkeyed,
      c.verified, c.differ, c.live, double(c.bytes) / 1048576.0, c.evicted, c.fresh);
  c.answered = c.decoded = c.caught_up = c.unkeyed = c.verified = c.differ = 0;
  c.evicted = c.fresh = 0;
  return out;
}

}  // namespace

uint64_t TrimXmaFrameCache(uint64_t bytes) {
  FrameCache& c = Cache();
  std::unique_lock<std::mutex> lock(c.mutex, std::try_to_lock);
  if (!lock.owns_lock()) return 0;
  const size_t before = c.bytes;
  while (before - c.bytes < bytes && EvictOne(c)) {
  }
  return before - c.bytes;
}

void XmaContext::CacheKeepPrev(const uint8_t* data, uint32_t size, uint64_t hash) {
  static_assert(sizeof(cache_prev_packet_) >= sizeof(xma_frame_) + AV_INPUT_BUFFER_PADDING_SIZE);
  std::memcpy(cache_prev_packet_.data(), data, size);
  std::memset(cache_prev_packet_.data() + size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
  cache_prev_size_ = size;
  cache_prev_hash_ = hash;
  cache_prev_ = CachePrev::kKnown;
}

bool XmaContext::DecodeFrame(bool fresh, int sample_rate, bool stereo) {
  static const bool on = REXCVAR_GET(xma_frame_cache);
  static const bool verify = REXCVAR_GET(xma_frame_cache_verify);
  frame_from_codec_ = false;
  if (fresh) {
    cache_prev_ = CachePrev::kFresh;
    cache_behind_ = false;
  }
  auto decode = [&]() {
    if (!DecodePacket(av_context_, av_packet_, av_frame_)) return false;
    frame_from_codec_ = true;
    ConvertFrame(reinterpret_cast<const uint8_t**>(&av_frame_->data), stereo, decoded_frame_.data());
    return true;
  };
  if (!on) return EnsureCodec() && decode();
  if (static std::atomic<uint32_t> frames{0}; (frames.fetch_add(1, std::memory_order_relaxed) & 63) == 0) {
    static std::atomic<int64_t> last_ns{0};
    const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count();
    int64_t prev_ns = last_ns.load(std::memory_order_relaxed);
    if (prev_ns == 0) {
      last_ns.compare_exchange_strong(prev_ns, now_ns, std::memory_order_relaxed);
    } else if (now_ns - prev_ns >= 10'000'000'000LL &&
               last_ns.compare_exchange_strong(prev_ns, now_ns, std::memory_order_relaxed)) {
      if (const std::string r = FrameCacheReport(); !r.empty()) REXAPU_INFO("{}", r);
    }
  }
  const uint32_t pcm_bytes = kBytesPerFrameChannel << uint32_t(stereo);
  const bool prev_first = cache_prev_ == CachePrev::kKnown && cache_prev_first_;
  const uint64_t format = FormatKey(sample_rate, stereo) | uint64_t(prev_first) << 40;
  uint8_t* const data = av_packet_->data;
  const int size = av_packet_->size;
  const bool keyed = cache_prev_ != CachePrev::kUnknown;
  const uint32_t prev_size = cache_prev_ == CachePrev::kKnown ? cache_prev_size_ : 0;
  const uint64_t hash = keyed ? PacketKey(format, data, size_t(size)) : 0;
  const uint64_t key = PairKey(prev_size ? cache_prev_hash_ : 0, hash);
  FrameCache& c = Cache();
  bool verify_hit = false;
  std::array<uint8_t, kBytesPerFrameChannel * 2> verify_pcm;
  if (keyed) {
    std::lock_guard<std::mutex> lock(c.mutex);
    if (FrameNode* hit = FindNode(c, key, format, cache_prev_packet_.data(), prev_size, data, uint32_t(size),
                                  pcm_bytes)) {
      if (verify) {
        std::memcpy(verify_pcm.data(), hit->pcm(), pcm_bytes);
        verify_hit = true;
      } else {
        std::memcpy(decoded_frame_.data(), hit->pcm(), pcm_bytes);
        hit->referenced = 1;
        ++c.answered;
        if (fresh) ++c.fresh;
        CacheKeepPrev(data, uint32_t(size), hash);
        cache_prev_first_ = fresh;
        cache_behind_ = true;
        return true;
      }
    }
  }
  if (!EnsureCodec()) return false;
  bool caught_up = false;
  if (cache_behind_) {
    av_packet_->data = cache_prev_packet_.data();
    av_packet_->size = int(cache_prev_size_);
    if (prev_first) avcodec_flush_buffers(av_context_);
    const bool ok = DecodePacket(av_context_, av_packet_, av_frame_);
    av_packet_->data = data;
    av_packet_->size = size;
    cache_behind_ = false;
    caught_up = true;
    if (!ok) cache_prev_ = CachePrev::kUnknown;
  }
  const bool ok = decode();
  if (!ok) cache_prev_ = CachePrev::kUnknown;
  const bool add = ok && keyed && cache_prev_ != CachePrev::kUnknown && !verify_hit;
  {
    std::lock_guard<std::mutex> lock(c.mutex);
    if (caught_up) ++c.caught_up;
    if (fresh) ++c.fresh;
    if (!ok) return false;
    ++c.decoded;
    if (!keyed) ++c.unkeyed;
    if (verify_hit) {
      ++c.verified;
      if (std::memcmp(decoded_frame_.data(), verify_pcm.data(), pcm_bytes) != 0) {
        ++c.differ;
        static std::atomic<uint32_t> logged{0};
        if (logged.fetch_add(1, std::memory_order_relaxed) < 16)
          REXAPU_ERROR("xma_frame_cache_verify: context {}: a cached frame differs from FFmpeg's decode", id_);
      }
    }
    if (add) AddNode(c, key, format, cache_prev_packet_.data(), prev_size, data, uint32_t(size), decoded_frame_.data(),
                     pcm_bytes);
  }
  if (cache_prev_ != CachePrev::kUnknown) CacheKeepPrev(data, uint32_t(size), hash);
  cache_prev_first_ = fresh;
  return true;
}

using stream::BitStream;

namespace {

/*
 * Fork fix (audio_xma_loop_zero_end_off). XMA_CONTEXT_DATA.loop_start / loop_end are the bit offsets, from the
 * start of the input buffer and counting the 32-bit packet headers, of the frames that hold the loop start and
 * loop end samples (XMA_LOOP_DATA LoopStartOffset / LoopEndOffset in the XDK's xma2defs.h); loop_count 255 is
 * XAUDIO2_LOOP_INFINITE / XMA_INFINITE_LOOP, 0 is no loop. A frame never starts inside a packet header, so an end
 * offset below 32 matches no frame and the hardware never takes that loop. ME1's voices program loop count 255
 * with start = end = 0 on ordinary sounds (XAudio2 loops a whole buffer by resubmitting it: several of those
 * contexts show both input buffers valid with the same packet count). Upstream Xenia clamps the offsets to 32,
 * which turns the first frame of every buffer into the loop end: canary (UpdateLoopStatus before the decode)
 * only cuts that frame to loop_subframe_end + 1 subframes, but this fork jumps back after decoding the loop end
 * frame without advancing, so it decoded frame 0 and emitted its first subframe forever.
 *
 * Returns whether the context has an active loop; *loop_end gets the end offset to compare with the read offset.
 */
bool ActiveLoopEnd(const XMA_CONTEXT_DATA& data, uint32_t* loop_end) {
  if (data.loop_count == 0) {
    return false;
  }
  if (data.loop_end < XmaContext::kBitsPerPacketHeader && REXCVAR_GET(audio_xma_loop_zero_end_off)) {
    return false;
  }
  *loop_end = std::max(XmaContext::kBitsPerPacketHeader, uint32_t(data.loop_end));
  return true;
}

// audio_xma_diag: once per context and sound (the decoder state reset clears it), at most 50 lines per run.
void NoteLoopDisabled(uint32_t context, const XMA_CONTEXT_DATA& data, bool* reported) {
  if (*reported || !REXCVAR_GET(audio_xma_diag) || data.loop_count == 0 ||
      data.loop_end >= XmaContext::kBitsPerPacketHeader || !REXCVAR_GET(audio_xma_loop_zero_end_off) ||
      data.input_buffer_read_offset != XmaContext::kBitsPerPacketHeader) {
    return;
  }
  *reported = true;
  static std::atomic<uint32_t> lines{0};
  if (lines.fetch_add(1, std::memory_order_relaxed) < 50) {
    REXLOG_INFO("[xma] loop off: context {} has loop count {} with start {} end {} (below the first frame): "
                "decoded as no loop (audio_xma_loop_zero_end_off); the old path would loop frame 0 here",
                context, uint32_t(data.loop_count), uint32_t(data.loop_start), uint32_t(data.loop_end));
  }
}

thread_local uint32_t g_trace_ctx = 0;  // xma_trace_buffers: the context Work() is on
// Peak |sample| of a converted frame (big-endian int16).
uint32_t FramePeak(const uint8_t* frame, size_t bytes) {
  uint32_t peak = 0;
  for (size_t i = 0; i + 1 < bytes; i += 2) {
    int32_t v = int16_t(uint16_t(frame[i]) << 8 | frame[i + 1]);
    peak = std::max<uint32_t>(peak, uint32_t(v < 0 ? -v : v));
  }
  return peak;
}

// Freshly opened decoder contexts by (sample rate, channels), made on a background thread, and
// contexts to free there. Opening builds the codec's MDCT/sine/VLC tables (~20% of the game's
// audio thread on a phone); a pre-opened context is the same fresh state as a reopen.
class FreshContexts {
 public:
  static FreshContexts& Get() {
    static FreshContexts* instance = new FreshContexts();  // lives for the process
    return *instance;
  }
  // A fresh opened context for the format, or nullptr (the caller opens one). Asks for more.
  AVCodecContext* Take(const AVCodec* codec, int sample_rate, int channels) {
    const int want = REXCVAR_GET(xma_fresh_contexts);
    if (want <= 0) return nullptr;
    std::lock_guard lock(mutex_);
    codec_ = codec;
    auto& pool = pools_[{sample_rate, channels}];
    AVCodecContext* context = nullptr;
    if (!pool.empty()) {
      context = pool.back();
      pool.pop_back();
    }
    Start();
    cv_.notify_one();
    return context;
  }
  void Free(AVCodecContext* context) {
    if (!context) return;
    std::lock_guard lock(mutex_);
    if (!started_) {
      avcodec_free_context(&context);
      return;
    }
    to_free_.push_back(context);
    cv_.notify_one();
  }

 private:
  void Start() {  // mutex_ held
    if (started_) return;
    started_ = true;
    std::thread([this] { Run(); }).detach();
  }
  void Run() {
    std::unique_lock lock(mutex_);
    for (;;) {
      cv_.wait(lock, [&] { return !to_free_.empty() || Missing() != nullptr; });
      while (!to_free_.empty()) {
        AVCodecContext* context = to_free_.back();
        to_free_.pop_back();
        lock.unlock();
        avcodec_free_context(&context);
        lock.lock();
      }
      while (auto* key = Missing()) {
        const auto format = *key;
        const AVCodec* codec = codec_;
        lock.unlock();
        AVCodecContext* context = avcodec_alloc_context3(codec);
        if (context) {
          context->sample_rate = format.first;
          context->channels = format.second;
          context->flags2 |= AV_CODEC_FLAG2_SKIP_MANUAL;
          if (avcodec_open2(context, codec, NULL) < 0) avcodec_free_context(&context);
        }
        lock.lock();
        if (!context) {
          failed_ = true;  // (never seen) the callers open their own from now on
          break;
        }
        pools_[format].push_back(context);
      }
    }
  }
  const std::pair<int, int>* Missing() {  // mutex_ held: a format below its count
    const size_t want = size_t(std::max(REXCVAR_GET(xma_fresh_contexts), 0));
    if (failed_) return nullptr;
    for (auto& [format, pool] : pools_)
      if (pool.size() < want) return &format;
    return nullptr;
  }

  std::mutex mutex_;
  std::condition_variable cv_;
  std::map<std::pair<int, int>, std::vector<AVCodecContext*>> pools_;
  std::vector<AVCodecContext*> to_free_;
  const AVCodec* codec_ = nullptr;
  bool started_ = false;
  bool failed_ = false;
};
}  // namespace

const uint32_t XmaContext::kBitsPerPacketHeader;
const uint32_t XmaContext::kOutputMaxSizeBytes;

XmaContext::XmaContext()
    : work_completion_event_(rex::thread::Event::CreateAutoResetEvent(false)) {}

XmaContext::~XmaContext() {
  if (av_context_) {
    avcodec_free_context(&av_context_);
  }
  for (auto& spare : spare_contexts_) {
    if (spare) avcodec_free_context(&spare);
  }
  if (av_frame_) {
    av_frame_free(&av_frame_);
  }
  if (verify_context_) avcodec_free_context(&verify_context_);
  if (verify_frame_) av_frame_free(&verify_frame_);
}

int XmaContext::Setup(uint32_t id, memory::Memory* memory, uint32_t guest_ptr) {
  id_ = id;
  memory_ = memory;
  guest_ptr_ = guest_ptr;

  // Allocate ffmpeg stuff:
  av_packet_ = av_packet_alloc();
  assert_not_null(av_packet_);
  av_packet_->buf = av_buffer_alloc(int(xma_frame_.size()) + AV_INPUT_BUFFER_PADDING_SIZE);

  // find the XMA2 audio decoder
  av_codec_ = avcodec_find_decoder(AV_CODEC_ID_XMAFRAMES);
  if (!av_codec_) {
    REXAPU_ERROR("XmaContext {}: Codec not found", id);
    return 1;
  }

  av_frame_ = av_frame_alloc();
  if (!av_frame_) {
    REXAPU_ERROR("XmaContext {}: Couldn't allocate frame", id);
    return 1;
  }

  // FYI: We're purposely not opening the codec here. That is done later.
  return 0;
}

/*
 * Fork addition: silence watchdog, measurement only.
 *
 * In one recording, after braking in a corner, the engine acceleration sound takes ~2.5 s to come
 * back, coinciding with a zone load. If the voice that goes quiet is XMA, it shows here: every time
 * the game enables the context with an output buffer pending and the pass produces no PCM, a silence
 * starts (or continues); when it produces again, if the silence lasted 50 ms or more, a log line
 * gives the context, how long it lasted, how many empty passes there were and why (1 only flush
 * without subframes, 2 no input, 3 no progress, 4 error). Contexts that never sound again (end of a
 * sound) write nothing. It does not change anything that is decoded. At most 200 lines per run.
 */
void XmaContext::NoteProduction(bool produced, uint8_t reason, const XMA_CONTEXT_DATA& data) {
  if (!REXCVAR_GET(audio_xma_diag)) return;
  static std::atomic<uint32_t> lines{0};
  const auto now = std::chrono::steady_clock::now();
  if (!produced) {
    if (!in_silence_) {
      in_silence_ = true;
      silence_from_ = now;
      passed_silence_ = 0;
      stall_reported_ = false;
    }
    ++passed_silence_;
    silence_reason_ = reason;
    // audio_xma_diag: the game still kicks this context (it expects PCM) but nothing has come out for
    // a second. While that lasts the voice reading this context may keep rendering its last block,
    // which is a constant buzz at sample_rate / 128 (344.5 Hz for 44.1 kHz). Once per silence.
    if (!stall_reported_ && REXCVAR_GET(audio_xma_diag) && now - silence_from_ >= std::chrono::seconds(1)) {
      stall_reported_ = true;
      REX_XMA_PERF_ADD(57, 1);
      static std::atomic<uint32_t> stall_lines{0};
      if (stall_lines.fetch_add(1, std::memory_order_relaxed) < 100) {
        char state[512];
        DescribeState(data, state, sizeof(state));
        REXLOG_INFO("[xma] stall: context {} kicked {} times in {} ms without producing (last reason {}: 1 flush "
                    "only, 2 no input, 3 no progress, 4 error); {}",
                    id_, passed_silence_,
                    int64_t(std::chrono::duration_cast<std::chrono::milliseconds>(now - silence_from_).count()),
                    reason, state);
      }
    }
    return;
  }
  if (!in_silence_) {
    return;
  }
  in_silence_ = false;
  const double ms = std::chrono::duration<double, std::milli>(now - silence_from_).count();
  if (ms >= 50.0 && lines.fetch_add(1, std::memory_order_relaxed) < 200) {
    REXLOG_INFO("[xma] silence: context {} spent {:.0f} ms without producing and plays again ({} empty passes, "
                "last reason {}: 1 flush only, 2 no input, 3 no progress, 4 error; inputs {}{}, current buffer {}, "
                "loops {})",
                id_, ms, passed_silence_, silence_reason_, uint32_t(data.input_buffer_0_valid),
                uint32_t(data.input_buffer_1_valid), uint32_t(data.current_buffer), uint32_t(data.loop_count));
  }
}

void XmaContext::DescribeState(const XMA_CONTEXT_DATA& data, char* out, size_t size) const {
  std::snprintf(out, size,
                "rate id %u, %s, inputs %u%u (packets %u/%u), current buffer %u, read offset %u bits, output "
                "valid %u, blocks %u (read %u, write %u), padding %u, subframe decode count %u, loop count %u "
                "start %u end %u subframe skip %u end %u, error %u, pending subframes %u",
                uint32_t(data.sample_rate), data.is_stereo ? "stereo" : "mono",
                uint32_t(data.input_buffer_0_valid), uint32_t(data.input_buffer_1_valid),
                uint32_t(data.input_buffer_0_packet_count), uint32_t(data.input_buffer_1_packet_count),
                uint32_t(data.current_buffer), uint32_t(data.input_buffer_read_offset),
                uint32_t(data.output_buffer_valid), uint32_t(data.output_buffer_block_count),
                uint32_t(data.output_buffer_read_offset), uint32_t(data.output_buffer_write_offset),
                uint32_t(data.output_buffer_padding), uint32_t(data.subframe_decode_count),
                uint32_t(data.loop_count), uint32_t(data.loop_start), uint32_t(data.loop_end),
                uint32_t(data.loop_subframe_skip), uint32_t(data.loop_subframe_end), uint32_t(data.error_status),
                uint32_t(current_frame_remaining_subframes_));
}

/*
 * Fork addition (audio_xma_diag), measurement only. The 2026-10-08 captures carry a constant comb at
 * exactly 44100/128 Hz: one 128-sample block of a 44.1 kHz mono voice repeated for tens of seconds.
 * If this decoder is what writes the same block again and again, it shows here: a run of identical,
 * non-silent 256-byte blocks in one context. If it never fires while the comb is audible, the repeat
 * happens in the game's voice (it re-reads a block we did not refresh): look at the "[xma] stall" lines.
 */
void XmaContext::NoteBlocksWritten(const uint8_t* blocks, uint32_t count, const XMA_CONTEXT_DATA& data) {
  REX_XMA_PERF_ADD(58, count);
  for (uint32_t b = 0; b < count; ++b) {
    const uint8_t* block = blocks + size_t(b) * kOutputBytesPerBlock;
    uint64_t hash = 1469598103934665603ull;  // FNV-1a over 64-bit words
    uint64_t any = 0;
    for (uint32_t i = 0; i < kOutputBytesPerBlock; i += 8) {
      uint64_t word;
      std::memcpy(&word, block + i, 8);
      any |= word;
      hash = (hash ^ word) * 1099511628211ull;
    }
    if (!any) {  // silence repeats legitimately
      identical_blocks_ = 0;
      last_block_hash_ = 0;
      continue;
    }
    if (hash != last_block_hash_) {
      last_block_hash_ = hash;
      identical_blocks_ = 0;
      repeat_reported_ = false;
      continue;
    }
    // 16 identical blocks after the first: 2048 samples (46 ms at 44.1 kHz mono), never real audio.
    if (++identical_blocks_ == 16 && !repeat_reported_) {
      repeat_reported_ = true;
      REX_XMA_PERF_ADD(56, 1);
      static std::atomic<uint32_t> repeat_lines{0};
      if (repeat_lines.fetch_add(1, std::memory_order_relaxed) < 100) {
        char state[512];
        DescribeState(data, state, sizeof(state));
        REXLOG_INFO("[xma] repeat: context {} wrote the same non-silent block 17 times in a row; {}", id_, state);
      }
    }
  }
}

bool XmaContext::Work() {
  if (!is_allocated() || !is_enabled()) {
    return false;
  }

  std::lock_guard<std::mutex> lock(lock_);
  // The immediate work and the XMA thread may have seen the same notification.
  // Only one must consume it; Disable/Release also use this lock.
  if (!is_allocated()) {
    return false;
  }
  // Hardware: a context decodes while enabled, until XMADisableContext. GTA V's streamer refills an
  // enabled context (next block of a cutscene track) without kicking it again; with one pass per
  // kick that block was never decoded and the cutscene's dialogue stopped after ~7 s (issues #3/#4).
  const bool persistent = REXCVAR_GET(xma_persistent_enable);
  if (persistent ? !is_enabled() : !is_enabled_.exchange(false, std::memory_order_acq_rel)) {
    return false;
  }

  auto context_ptr = memory()->TranslateVirtual(guest_ptr());
  XMA_CONTEXT_DATA data(context_ptr);
  const XMA_CONTEXT_DATA initial_data = data;
  if (persistent) {
    // Only passes that can move something: valid output with space, and input (or a frame to finish).
    if (!data.output_buffer_valid) return false;
    if (!data.IsAnyInputBufferValid() && current_frame_remaining_subframes_ == 0 && !data.IsConsumeOnlyContext())
      return false;
  }
  g_trace_ctx = id_;
  if (REXCVAR_GET(xma_trace_buffers)) {
    // What the game handed us since the last pass: newly valid buffers.
    const uint32_t valid = uint32_t(data.input_buffer_0_valid) | uint32_t(data.input_buffer_1_valid) << 1;
    if (valid != traced_valid_)
      REXLOG_INFO("xma: ctx {} buffers valid {:02b} (was {:02b}) current {} read {} pkts {}/{} out valid {} w/r {}/{}",
                  id_, valid, traced_valid_, uint32_t(data.current_buffer), uint32_t(data.input_buffer_read_offset),
                  uint32_t(data.input_buffer_0_packet_count), uint32_t(data.input_buffer_1_packet_count),
                  uint32_t(data.output_buffer_valid), uint32_t(data.output_buffer_write_offset),
                  uint32_t(data.output_buffer_read_offset));
    traced_valid_ = valid;
    // Big buffers (stream blocks): saved for offline decoding, with the context registers.
    static int dumped = 0;
    if (valid && data.GetCurrentInputBufferPacketCount() >= 20 && dumped < 400 &&
        data.GetCurrentInputBufferAddress() != dumped_ptr_) {
      dumped_ptr_ = data.GetCurrentInputBufferAddress();
      traced_passes_ = 0;
      traced_frames_ = 0;
      const uint32_t packets = data.GetCurrentInputBufferPacketCount();
      const uint8_t* in = memory()->TranslatePhysical(data.GetCurrentInputBufferAddress());
      const std::string path = fmt::format("/tmp/xma_buf_{:02}_ctx{}_p{}_off{}.bin", dumped++, id_, packets,
                                           uint32_t(data.input_buffer_read_offset));
      if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(&data, 1, sizeof(XMA_CONTEXT_DATA), f);  // 64-byte register snapshot first
        std::fwrite(in, 1, size_t(packets) * 2048, f);
        std::fclose(f);
      }
    }
  }

  if (!data.output_buffer_valid) {
    if (REXCVAR_GET(xma_trace_buffers) && dumped_ptr_ && traced_passes_ < 4000 &&
        (data.input_buffer_0_ptr == dumped_ptr_ || data.input_buffer_1_ptr == dumped_ptr_)) {
      ++traced_passes_;
      REXLOG_INFO("xma: ctx {} pass skipped: output not valid (read {} w/r {}/{})", id_,
                  uint32_t(data.input_buffer_read_offset), uint32_t(data.output_buffer_write_offset),
                  uint32_t(data.output_buffer_read_offset));
    }
    return true;
  }

  // Avoid modulo by zero and accesses outside the guest buffer.
  if (!data.output_buffer_block_count) {
    return true;
  }
  if (data.output_buffer_read_offset >= data.output_buffer_block_count ||
      data.output_buffer_write_offset >= data.output_buffer_block_count) {
    data.error_status = 4;
    data.output_buffer_valid = 0;
    StoreContextMerged(data, initial_data, context_ptr);
    return true;
  }

  memory::RingBuffer output_rb = PrepareOutputRingBuffer(&data);
  const uint32_t ring_start_write = output_rb.write_offset();
  uint32_t output_bytes_written = 0;

  const bool flushed = !data.IsAnyInputBufferValid() && FlushCarry(data);

  // Consume-only context: no input, just drain remaining subframes.
  if (data.IsConsumeOnlyContext()) {
    if (current_frame_remaining_subframes_ == 0) {
      return true;
    }
    // Room for this part of the frame (plus the padding after its last part); otherwise wait for
    // the game to read and kick again. Writing past the read offset made write == read, which the
    // game's XMAPlayback reads as "nothing decoded" (output valid set): it lost the whole ring.
    {
      const int32_t sdc = std::max<int32_t>(1, data.subframe_decode_count);
      const int32_t part = std::min<int32_t>(current_frame_remaining_subframes_, sdc);
      const int32_t need = part + data.output_buffer_padding;
      if (data.output_buffer_block_count != 0 && remaining_subframe_blocks_in_output_buffer_ < need) {
        StoreContextMerged(data, initial_data, context_ptr);
        return true;
      }
    }
    output_bytes_written = Consume(&output_rb, &data);
    data.output_buffer_write_offset = output_rb.write_offset() / kOutputBytesPerBlock;
    if (data.output_buffer_block_count != 0 && output_rb.empty() &&
        data.output_buffer_write_offset != initial_data.output_buffer_write_offset) {
      data.output_buffer_valid = 0;
    }
    StoreContextMerged(data, initial_data, context_ptr);
    NoteProduction(output_bytes_written != 0, 1, data);  // Measurement only
    return true;
  }

  // Minimum free blocks needed before attempting a decode.
  // Use subframe_decode_count (clamped to 1) instead of full frame size.
  const uint32_t effective_sdc = std::max(static_cast<uint32_t>(1), data.subframe_decode_count);
  const int32_t minimum_subframe_decode_count =
      static_cast<int32_t>(effective_sdc) + data.output_buffer_padding;

  if (minimum_subframe_decode_count > remaining_subframe_blocks_in_output_buffer_) {
    StoreContextMerged(data, initial_data, context_ptr);
    NoteProduction(true, 0, data);  // output full, not silence
    return true;
  }

  uint8_t silence_reason = 0;  // Measurement only
  const uint32_t pass_start_write = output_rb.write_offset();
  const uint32_t ring_bytes = output_rb.capacity();
  while (remaining_subframe_blocks_in_output_buffer_ >= minimum_subframe_decode_count) {
    const uint32_t pre_decode_offset = data.input_buffer_read_offset;
    const uint8_t pre_remaining_subframes = current_frame_remaining_subframes_;
    const uint32_t previous_buffer = data.current_buffer;
    const auto previous_valid = data.input_buffer_0_valid | (data.input_buffer_1_valid << 1);
    const uint32_t previous_loop_count = data.loop_count;

    Decode(&data);
    const uint32_t written = Consume(&output_rb, &data);
    output_bytes_written += written;

    if (REXCVAR_GET(xma_kick_one_decode) && ring_bytes) {
      const uint32_t blocks_written =
          (output_rb.write_offset() + ring_bytes - pass_start_write) % ring_bytes / kOutputBytesPerBlock;
      if (blocks_written >= effective_sdc) break;
    }

    // Don't abandon a partially consumed frame (xenia-canary fix). Consume() hands over at most
    // subframe_decode_count blocks per pass, so the pass that exhausts the input usually leaves
    // the rest of the last frame undelivered; nothing would kick the context again to deliver it
    // and the game's stream never finishes (GTA V cutscene audio hang).
    if ((!data.IsAnyInputBufferValid() || data.error_status == 4) &&
        current_frame_remaining_subframes_ == 0) {
      silence_reason = data.error_status == 4 ? 4 : 2;
      break;
    }

    // No progress: Decode didn't advance and no frame is pending.
    if (pre_remaining_subframes == 0 && data.input_buffer_read_offset == pre_decode_offset &&
        current_frame_remaining_subframes_ == 0) {
      silence_reason = 3;
      break;
    }
    // A frame's continuation may be missing while the producer refills the other
    // buffer. Keep the state and release the lock until the next Enable, without
    // spinning here or turning an input wait into an error.
    if (!written && pre_decode_offset == data.input_buffer_read_offset &&
        previous_buffer == data.current_buffer &&
        previous_valid == (data.input_buffer_0_valid | (data.input_buffer_1_valid << 1)) &&
        previous_loop_count == data.loop_count &&
        pre_remaining_subframes == current_frame_remaining_subframes_) {
      silence_reason = 3;
      break;
    }
  }

  if (output_rb.write_offset() != ring_start_write) {
    memory()->MarkStoreCards(0xA0000000u + (data.output_buffer_ptr & 0x1FFFFFFFu), uint32_t(output_rb.capacity()));
  }
  if (initial_data.IsAnyInputBufferValid() || flushed || output_rb.write_offset() != ring_start_write) {
    data.output_buffer_write_offset = output_rb.write_offset() / kOutputBytesPerBlock;
  } else if (REXCVAR_GET(xma_starved_reset) &&
             data.output_buffer_write_offset != data.output_buffer_read_offset) {
    // Starved on input: games use write_offset == read_offset as a stall detector.
    if (REXCVAR_GET(xma_trace))
      REXLOG_INFO("xma: ctx {} starved on input, write offset {} -> read offset {}", id_,
                  uint32_t(data.output_buffer_write_offset), uint32_t(data.output_buffer_read_offset));
    data.output_buffer_write_offset = data.output_buffer_read_offset;
    data.output_buffer_valid = 0;
  }

  // Output buffer full: this pass filled it (write caught up with read). Not for a buffer the game
  // has not sized yet (0 blocks reads as "no space, empty": the context was marked full before the
  // game finished setting it up and never decoded again; GTA V cutscene streams went silent).
  if (data.output_buffer_block_count != 0 && remaining_subframe_blocks_in_output_buffer_ == 0 &&
      output_rb.empty()) {
    data.output_buffer_valid = 0;
  }

  if (REXCVAR_GET(xma_trace_buffers) && dumped_ptr_ && traced_passes_ < 4000 &&
      (initial_data.input_buffer_0_ptr == dumped_ptr_ || initial_data.input_buffer_1_ptr == dumped_ptr_)) {
    ++traced_passes_;
    REXLOG_INFO("xma: ctx {} pass: read {} -> {} cur {} -> {} valid {}{} -> {}{} out w/r {}/{} -> {} valid {} -> {} "
                "frame left {} pad {} err {}",
                id_, uint32_t(initial_data.input_buffer_read_offset), uint32_t(data.input_buffer_read_offset),
                uint32_t(initial_data.current_buffer), uint32_t(data.current_buffer),
                uint32_t(initial_data.input_buffer_0_valid), uint32_t(initial_data.input_buffer_1_valid),
                uint32_t(data.input_buffer_0_valid), uint32_t(data.input_buffer_1_valid),
                uint32_t(initial_data.output_buffer_write_offset), uint32_t(initial_data.output_buffer_read_offset),
                uint32_t(data.output_buffer_write_offset), uint32_t(initial_data.output_buffer_valid),
                uint32_t(data.output_buffer_valid), current_frame_remaining_subframes_,
                uint32_t(data.output_buffer_padding), uint32_t(data.error_status));
  }
  if (REXCVAR_GET(xma_trace_buffers) && initial_data.IsAnyInputBufferValid()) {
    // A pass with input that moved nothing: what the decoder is waiting on.
    const bool moved = data.input_buffer_read_offset != initial_data.input_buffer_read_offset ||
                       data.current_buffer != initial_data.current_buffer ||
                       data.output_buffer_write_offset != initial_data.output_buffer_write_offset;
    if (!moved) {
      if (++stalled_passes_ == 50)
        REXLOG_INFO("xma: ctx {} no progress for 50 passes: valid {}{} current {} read {} bits of {} packets, "
                    "out valid {} w/r {}/{} space {} subframes left {} error {}",
                    id_, uint32_t(data.input_buffer_0_valid), uint32_t(data.input_buffer_1_valid),
                    uint32_t(data.current_buffer), uint32_t(data.input_buffer_read_offset),
                    data.GetCurrentInputBufferPacketCount(), uint32_t(data.output_buffer_valid),
                    uint32_t(data.output_buffer_write_offset), uint32_t(data.output_buffer_read_offset),
                    remaining_subframe_blocks_in_output_buffer_, current_frame_remaining_subframes_,
                    uint32_t(data.error_status));
    } else {
      stalled_passes_ = 0;
    }
  }

  StoreContextMerged(data, initial_data, context_ptr);
  NoteProduction(output_bytes_written != 0, silence_reason, data);  // Measurement only
  if (persistent) {
    return data.input_buffer_read_offset != initial_data.input_buffer_read_offset ||
           data.current_buffer != initial_data.current_buffer ||
           data.output_buffer_write_offset != initial_data.output_buffer_write_offset ||
           data.input_buffer_0_valid != initial_data.input_buffer_0_valid ||
           data.input_buffer_1_valid != initial_data.input_buffer_1_valid ||
           data.output_buffer_valid != initial_data.output_buffer_valid;
  }
  return true;
}

void XmaContext::Enable() {
  set_is_enabled(true);
}

bool XmaContext::Block(bool poll) {
  if (!lock_.try_lock()) {
    if (poll) {
      return false;
    }
    lock_.lock();
  }
  lock_.unlock();
  return true;
}

void XmaContext::Clear() {
  std::lock_guard<std::mutex> lock(lock_);
  REXAPU_NOISY_DEBUG("XmaContext: reset context {}", id());

  auto context_ptr = memory()->TranslateVirtual(guest_ptr());
  XMA_CONTEXT_DATA data(context_ptr);
  ClearLocked(&data);
  data.Store(context_ptr);
}

void XmaContext::ClearLocked(XMA_CONTEXT_DATA* data) {
  data->input_buffer_0_valid = 0;
  data->input_buffer_1_valid = 0;
  data->output_buffer_valid = 0;

  data->input_buffer_read_offset = kBitsPerPacketHeader;
  data->output_buffer_read_offset = 0;
  data->output_buffer_write_offset = 0;

  ResetDecoderState();
}

void XmaContext::ResetDecoderState() {
  ResetDumpXma(id());  // diagnostic audio_dump_xma_s
  // A freed or re-initialized context is a new logical stream, so the previous
  // wave's MDCT overlap-add tail must not survive into frame 0 of the next one.
  // ff_xmaframes_decoder's flush callback (ffmpeg-gtav.patch) clears it and the
  // rest of the stream state, like a reopen without rebuilding the codec's tables
  // (reopening for every sound was ~20% of the audio thread on a phone).
  if (REXCVAR_GET(xma_flush_streams)) {
    codec_flush_pending_ = true;
    codec_flushed_ = true;
    VerifyNextFrames();
  } else if (av_context_ && av_context_->sample_rate) {  // makes PrepareDecoder reopen the codec on the next decode
    av_context_->sample_rate = 0;
    av_context_->channels = 0;
  }
  stream_rate_ = 0;
  stream_channels_ = 0;
  raw_frame_.fill(0);
  decoded_frame_.fill(0);
  carry_frame_.fill(0);
  carry_valid_ = false;
  decoder_stale_ = false;
  set_quiet(false);
  pending_output_limit_ = 0;
  pending_start_skip_ = 0;
  in_silence_ = false;  // a new sound does not inherit the previous one's silence
  stall_reported_ = false;
  last_block_hash_ = 0;
  identical_blocks_ = 0;
  repeat_reported_ = false;
  one_frame_loop_reported_ = false;
  loop_off_reported_ = false;
  current_frame_remaining_subframes_ = 0;
  loop_frame_output_limit_ = 0;
  loop_start_skip_pending_ = false;
}

void XmaContext::Disable() {
  std::lock_guard<std::mutex> lock(lock_);
  set_is_enabled(false);
}

void XmaContext::Release() {
  std::lock_guard<std::mutex> lock(lock_);
  assert_true(is_allocated());

  set_is_allocated(false);
  ResetDecoderState();
  auto context_ptr = memory()->TranslateVirtual(guest_ptr());
  std::memset(context_ptr, 0, sizeof(XMA_CONTEXT_DATA));
}

void XmaContext::LogState() {
  if (!is_allocated()) return;
  std::lock_guard<std::mutex> lock(lock_);
  XMA_CONTEXT_DATA d(memory()->TranslateVirtual(guest_ptr()));
  if (!d.input_buffer_0_valid && !d.input_buffer_1_valid && !d.output_buffer_valid) return;
  REXLOG_INFO("xma state: ctx {} enabled {} valid {}{} cur {} read {} pkts {}/{} out valid {} w/r {}/{} blocks {} "
              "err {} subframes left {} loop {} stereo {} rate {}",
              id_, is_enabled(), uint32_t(d.input_buffer_0_valid), uint32_t(d.input_buffer_1_valid),
              uint32_t(d.current_buffer), uint32_t(d.input_buffer_read_offset),
              uint32_t(d.input_buffer_0_packet_count), uint32_t(d.input_buffer_1_packet_count),
              uint32_t(d.output_buffer_valid), uint32_t(d.output_buffer_write_offset),
              uint32_t(d.output_buffer_read_offset), uint32_t(d.output_buffer_block_count),
              uint32_t(d.error_status), current_frame_remaining_subframes_, uint32_t(d.loop_count),
              uint32_t(d.is_stereo), uint32_t(d.sample_rate));
}

// The decoder's output lags the bitstream by kDecoderStartPadding samples: each frame's last part
// is carried until the next frame is decoded. With no input left, emit it now (the rest of that
// frame, the codec's overlap tail, as silence) so the block's sample count is complete. A later
// refill starts a fresh carry, so the stream stays sample-aligned either way.
bool XmaContext::FlushCarry(const XMA_CONTEXT_DATA& data) {
  if (!REXCVAR_GET(xma_flush_tail) || !carry_valid_ || current_frame_remaining_subframes_ != 0) return false;
  const size_t pad_bytes = kDecoderStartPadding * kBytesPerSample << data.is_stereo;
  const size_t carry_bytes = (kBytesPerFrameChannel << data.is_stereo) - pad_bytes;
  std::memcpy(raw_frame_.data(), carry_frame_.data(), carry_bytes);
  std::memset(raw_frame_.data() + carry_bytes, 0, pad_bytes);
  current_frame_remaining_subframes_ = 4 << data.is_stereo;
  loop_frame_output_limit_ = pending_output_limit_;
  current_frame_remaining_subframes_ -= std::min(pending_start_skip_, current_frame_remaining_subframes_);
  pending_output_limit_ = 0;
  pending_start_skip_ = 0;
  carry_valid_ = false;
  if (REXCVAR_GET(xma_trace_buffers)) REXLOG_INFO("xma: ctx {} input done: flushed the last frame's tail", id_);
  return true;
}

void XmaContext::WatchRegisters() {
  if (!is_allocated() || !dumped_ptr_ || watch_logs_ >= 20000) return;
  const auto* p = reinterpret_cast<const uint32_t*>(memory()->TranslateVirtual(guest_ptr()));
  uint32_t now[16];
  for (int i = 0; i < 16; i++) now[i] = rex::byte_swap(p[i]);
  std::string diff;
  for (int i = 0; i < 16; i++)
    if (now[i] != watched_[i]) diff += fmt::format(" d{}:{:08X}->{:08X}", i, watched_[i], now[i]);
  if (diff.empty()) return;
  std::memcpy(watched_, now, sizeof(now));
  ++watch_logs_;
  REXLOG_INFO("xma watch: ctx {} en {}{}", id_, is_enabled(), diff);
}

void XmaContext::LogKick(const char* what) {
  if (dumped_ptr_ && watch_logs_ < 20000) {
    ++watch_logs_;
    REXLOG_INFO("xma watch: ctx {} {}", id_, what);
  }
}

void XmaContext::SwapInputBuffer(XMA_CONTEXT_DATA* data) {
  if (REXCVAR_GET(xma_trace_buffers))
    REXLOG_INFO("xma: ctx {} swap: buffer {} done (read offset {} bits, {} packets), other valid {}", g_trace_ctx,
                uint32_t(data->current_buffer), uint32_t(data->input_buffer_read_offset),
                data->GetCurrentInputBufferPacketCount(),
                uint32_t(data->current_buffer ? data->input_buffer_0_valid : data->input_buffer_1_valid));
  if (data->current_buffer == 0) {
    data->input_buffer_0_valid = 0;
  } else {
    data->input_buffer_1_valid = 0;
  }
  data->current_buffer ^= 1;
  data->input_buffer_read_offset = kBitsPerPacketHeader;
}

void XmaContext::UpdateLoopStatus(XMA_CONTEXT_DATA* data) {
  uint32_t loop_end = 0;
  if (!ActiveLoopEnd(*data, &loop_end)) {
    return;
  }

  const uint32_t loop_start = std::max(kBitsPerPacketHeader, data->loop_start);

  if (data->input_buffer_read_offset != loop_end) {
    return;
  }

  data->input_buffer_read_offset = loop_start;
  loop_start_skip_pending_ = true;

  // audio_xma_diag: a loop whose start frame is its end frame. Each wrap then decodes the same frame
  // again and only subframes skip..end of it reach the output: a period of a few 128-sample blocks.
  if (loop_start == loop_end && !one_frame_loop_reported_ && REXCVAR_GET(audio_xma_diag)) {
    one_frame_loop_reported_ = true;
    static std::atomic<uint32_t> loop_lines{0};
    if (loop_lines.fetch_add(1, std::memory_order_relaxed) < 50) {
      char state[512];
      DescribeState(*data, state, sizeof(state));
      REXLOG_INFO("[xma] one-frame loop: context {}; {}", id_, state);
    }
  }

  if (data->loop_count < 255) {
    data->loop_count--;
  }
}

int XmaContext::GetSampleRate(int id) {
  return kIdToSampleRate[std::min(id, 3)];
}

int16_t XmaContext::GetPacketNumber(size_t size, size_t bit_offset) {
  if (bit_offset < kBitsPerPacketHeader) {
    assert_always();
    return -1;
  }
  if (bit_offset >= (size << 3)) {
    assert_always();
    return -1;
  }
  size_t byte_offset = bit_offset >> 3;
  size_t packet_number = byte_offset / kBytesPerPacket;
  return static_cast<int16_t>(packet_number);
}

uint32_t XmaContext::GetCurrentInputBufferSize(XMA_CONTEXT_DATA* data) {
  return data->GetCurrentInputBufferPacketCount() * kBytesPerPacket;
}

uint8_t* XmaContext::GetCurrentInputBuffer(XMA_CONTEXT_DATA* data) {
  return memory()->TranslatePhysical(data->GetCurrentInputBufferAddress());
}

uint32_t XmaContext::GetAmountOfBitsToRead(uint32_t remaining_stream_bits, uint32_t frame_size) {
  return std::min(remaining_stream_bits, frame_size);
}

const uint8_t* XmaContext::GetNextPacket(XMA_CONTEXT_DATA* data, uint32_t next_packet_index,
                                         uint32_t current_input_packet_count) {
  uint8_t buffer_index = data->current_buffer;
  if (next_packet_index >= current_input_packet_count) {
    buffer_index ^= 1;
    next_packet_index -= current_input_packet_count;
  }

  if (!data->IsInputBufferValid(buffer_index) ||
      next_packet_index >= data->GetInputBufferPacketCount(buffer_index)) {
    return nullptr;
  }

  const uint32_t next_buffer_address = data->GetInputBufferAddress(buffer_index);
  if (!next_buffer_address) {
    REXAPU_ERROR("XmaContext {}: Buffer marked valid but has null pointer!", id());
    return nullptr;
  }

  // The skip between packets may continue inside the second buffer.
  // Always reading its start mixes the continuation with another audio stream.
  return memory()->TranslatePhysical(next_buffer_address) + next_packet_index * kBytesPerPacket;
}

uint32_t XmaContext::GetNextPacketReadOffset(uint8_t* buffer, uint32_t next_packet_index,
                                             uint32_t current_input_packet_count) {
  while (next_packet_index < current_input_packet_count) {
    uint8_t* next_packet = buffer + (next_packet_index * kBytesPerPacket);
    const uint32_t packet_frame_offset = xma::GetPacketFrameOffset(next_packet);

    // The helper already includes the 32-bit header. Compare with the packet size,
    // not with its payload: a frame can start in the last bits and continue in the
    // next packet (Decode handles that split header).
    if (packet_frame_offset < kBitsPerPacket) {
      return (next_packet_index * kBitsPerPacket) + packet_frame_offset;
    }
    next_packet_index++;
  }

  // 32 is a valid offset: the first frame of the first packet.
  return UINT32_MAX;
}

void XmaContext::AdvanceInputPacket(XMA_CONTEXT_DATA* data, uint32_t next_packet_index) {
  // At most the two available buffers are consumed. Keep pending skips when
  // crossing them and search after packets with no new frames.
  for (unsigned buffer = 0; buffer < 2; ++buffer) {
    if (!data->IsCurrentInputBufferValid()) {
      return;
    }
    const uint32_t count = data->GetCurrentInputBufferPacketCount();
    if (!data->GetCurrentInputBufferAddress()) {
      data->error_status = 4;
      return;
    }
    if (next_packet_index < count) {
      const uint32_t offset = GetNextPacketReadOffset(
          GetCurrentInputBuffer(data), next_packet_index, count);
      if (offset != UINT32_MAX) {
        data->input_buffer_read_offset = offset;
        return;
      }
      next_packet_index = 0;
    } else {
      next_packet_index -= count;
    }
    SwapInputBuffer(data);
  }
}

memory::RingBuffer XmaContext::PrepareOutputRingBuffer(XMA_CONTEXT_DATA* data) {
  const uint32_t output_capacity = data->output_buffer_block_count * kOutputBytesPerBlock;
  const uint32_t output_read_offset = data->output_buffer_read_offset * kOutputBytesPerBlock;
  const uint32_t output_write_offset = data->output_buffer_write_offset * kOutputBytesPerBlock;

  if (output_capacity > kOutputMaxSizeBytes) {
    REXAPU_WARN(
        "XmaContext {}: Output buffer exceeds expected size! "
        "(Actual: {} Max: {})",
        id(), output_capacity, kOutputMaxSizeBytes);
  }

  uint8_t* output_buffer = memory()->TranslatePhysical(data->output_buffer_ptr);

  memory::RingBuffer output_rb(output_buffer, output_capacity);
  output_rb.set_read_offset(output_read_offset);
  output_rb.set_write_offset(output_write_offset);
  // One block always stays free: write == read must keep meaning "empty". A pass that filled the
  // ring exactly (3 frames = 12 blocks, the usual first pass) left write == read, which the game reads
  // as no audio: a cutscene track's pre-loaded next block then looked empty at the switch and the
  // dialogue stopped after its first block (~7 s; issues #3, #4).
  int32_t space = static_cast<int32_t>(output_rb.write_count()) / kOutputBytesPerBlock;
  if (REXCVAR_GET(xma_output_keep_free_block)) space = std::max(0, space - 1);
  remaining_subframe_blocks_in_output_buffer_ = space;

  return output_rb;
}

kPacketInfo XmaContext::GetPacketInfo(uint8_t* packet, uint32_t frame_offset) {
  kPacketInfo packet_info = {};

  const uint32_t first_frame_offset = xma::GetPacketFrameOffset(packet);
  BitStream stream(packet, kBitsPerPacket);
  stream.SetOffset(first_frame_offset);

  if (frame_offset < first_frame_offset) {
    packet_info.current_frame_ = 0;
    packet_info.current_frame_size_ = first_frame_offset - frame_offset;
  }

  while (true) {
    if (stream.BitsRemaining() < kBitsPerFrameHeader) {
      // A header that starts here may continue in the next packet. Counting it
      // avoids marking the previous frame as the last one and skipping this one.
      // Decode will join both fragments to get its full size.
      if (stream.BitsRemaining()) {
        if (stream.offset_bits() == frame_offset) {
          packet_info.current_frame_ = packet_info.frame_count_;
        }
        packet_info.frame_count_++;
      }
      break;
    }

    const uint64_t frame_size = stream.Peek(kBitsPerFrameHeader);
    if (frame_size == 0 || frame_size == xma::kMaxFrameLength) {
      break;
    }

    if (stream.offset_bits() == frame_offset) {
      packet_info.current_frame_ = packet_info.frame_count_;
      packet_info.current_frame_size_ = static_cast<uint32_t>(frame_size);
    }

    packet_info.frame_count_++;

    if (frame_size > stream.BitsRemaining()) {
      break;
    }

    stream.Advance(frame_size - 1);

    if (stream.Read(1) == 0) {
      break;
    }
  }

  if (xma::IsPacketXma2Type(packet)) {
    const uint8_t xma2_frame_count = xma::GetPacketFrameCount(packet);
    if (xma2_frame_count > packet_info.frame_count_) {
      if (packet_info.current_frame_size_ == 0) {
        packet_info.current_frame_ = packet_info.frame_count_;
      }
      packet_info.frame_count_ = xma2_frame_count;
    }
  }
  return packet_info;
}

void XmaContext::StoreContextMerged(const XMA_CONTEXT_DATA& data,
                                    const XMA_CONTEXT_DATA& initial_data, uint8_t* context_ptr) {
  XMA_CONTEXT_DATA fresh(context_ptr);

  fresh.loop_count = data.loop_count;
  fresh.output_buffer_write_offset = data.output_buffer_write_offset;
  if (initial_data.input_buffer_0_valid && !data.input_buffer_0_valid) {
    fresh.input_buffer_0_valid = 0;
  }
  if (initial_data.input_buffer_1_valid && !data.input_buffer_1_valid) {
    fresh.input_buffer_1_valid = 0;
  }

  if (initial_data.output_buffer_valid && !data.output_buffer_valid) {
    fresh.output_buffer_valid = 0;
  }

  // The game may seek (write the input read offset / current buffer) while a decode pass runs on
  // the worker thread: its value wins, and the decoder drops the frame state of the old position.
  // Writing the pass's offset back over it undid the seek: one channel of a cutscene track stayed
  // at the block start while its siblings were seeked, and the track stalled (issues #3, #4).
  const bool game_seeked = fresh.input_buffer_read_offset != initial_data.input_buffer_read_offset ||
                           fresh.current_buffer != initial_data.current_buffer;
  if (!game_seeked) {
    fresh.input_buffer_read_offset = data.input_buffer_read_offset;
    fresh.current_buffer = data.current_buffer;
  } else {
    if (REXCVAR_GET(xma_trace_buffers))
      REXLOG_INFO("xma: ctx {} game seeked during a pass: read {} -> {} (pass reached {})", id_,
                  uint32_t(initial_data.input_buffer_read_offset), uint32_t(fresh.input_buffer_read_offset),
                  uint32_t(data.input_buffer_read_offset));
    current_frame_remaining_subframes_ = 0;
    carry_valid_ = false;
  }
  fresh.error_status = data.error_status;
  // The output read offset is the game's: it advances it as it plays the decoded audio, also while
  // a decode pass runs. Writing back the pass's snapshot undid that progress (a stream context sat
  // at write 4 / read 0, the game waiting for audio it had already taken; GTA V cutscene dialogue
  // stopped after the first block). Only a starved reset (which moves the write offset) touches it.
  if (data.output_buffer_read_offset != initial_data.output_buffer_read_offset) {
    fresh.output_buffer_read_offset = data.output_buffer_read_offset;
  }

  fresh.Store(context_ptr);
}

uint32_t XmaContext::Consume(memory::RingBuffer* output_rb, const XMA_CONTEXT_DATA* data) {
  if (!current_frame_remaining_subframes_) {
    return 0;
  }

  if (loop_frame_output_limit_ > 0) {
    const uint8_t total_subframes = (kBytesPerFrameChannel / kOutputBytesPerBlock)
                                    << data->is_stereo;
    const uint8_t consumed = total_subframes - current_frame_remaining_subframes_;
    if (consumed >= loop_frame_output_limit_) {
      remaining_subframe_blocks_in_output_buffer_ -= data->output_buffer_padding;
      current_frame_remaining_subframes_ = 0;
      loop_frame_output_limit_ = 0;
      return 0;
    }
  }

  const uint8_t effective_sdc = std::max(static_cast<uint32_t>(1), data->subframe_decode_count);
  int8_t subframes_to_write = std::min(static_cast<int8_t>(current_frame_remaining_subframes_),
                                       static_cast<int8_t>(effective_sdc));

  if (loop_frame_output_limit_ > 0) {
    const uint8_t total_subframes = (kBytesPerFrameChannel / kOutputBytesPerBlock)
                                    << data->is_stereo;
    const uint8_t consumed = total_subframes - current_frame_remaining_subframes_;
    const int8_t remaining_until_limit = static_cast<int8_t>(loop_frame_output_limit_ - consumed);
    if (subframes_to_write > remaining_until_limit) {
      subframes_to_write = remaining_until_limit;
    }
  }

  // The no-input path also goes through here. Do not drop samples that do not
  // fit: keep them until the consumer frees space.
  if (remaining_subframe_blocks_in_output_buffer_ < subframes_to_write ||
      output_rb->write_count() < uint32_t(subframes_to_write) * kOutputBytesPerBlock) {
    return 0;
  }

  const int8_t raw_frame_read_offset =
      ((kBytesPerFrameChannel / kOutputBytesPerBlock) << data->is_stereo) -
      current_frame_remaining_subframes_;

  const uint32_t written = static_cast<uint32_t>(output_rb->Write(
      raw_frame_.data() + (kOutputBytesPerBlock * raw_frame_read_offset),
      subframes_to_write * kOutputBytesPerBlock));
  blocks_written_.fetch_add(written / kOutputBytesPerBlock, std::memory_order_relaxed);
  // Diagnostic (audio_dump_xma_s): the blocks as they reach the game's buffer.
  DumpXma(id(), 1, GetSampleRate(data->sample_rate), data->is_stereo ? 2 : 1,
            raw_frame_.data() + (kOutputBytesPerBlock * raw_frame_read_offset), written);
  if (REXCVAR_GET(audio_xma_diag)) {
    NoteBlocksWritten(raw_frame_.data() + (kOutputBytesPerBlock * raw_frame_read_offset),
                      written / kOutputBytesPerBlock, *data);
  }

  const int8_t headroom = (current_frame_remaining_subframes_ - subframes_to_write == 0)
                              ? data->output_buffer_padding
                              : 0;

  remaining_subframe_blocks_in_output_buffer_ -= subframes_to_write + headroom;
  current_frame_remaining_subframes_ -= subframes_to_write;
  return written;
}

bool XmaContext::EnsureCodec() {
  const int prepared = PrepareDecoder(codec_rate_id_, codec_stereo_);
  if (prepared < 0) {
    codec_failed_ = true;
    return false;
  }
  if (prepared == 1) {
    reopens_.fetch_add(1, std::memory_order_relaxed);
  } else if (codec_flush_pending_) {
    avcodec_flush_buffers(av_context_);
  }
  codec_flush_pending_ = false;
  return true;
}

int XmaContext::PrepareDecoder(int sample_rate, bool is_two_channel) {
  sample_rate = GetSampleRate(sample_rate);

  uint32_t channels = is_two_channel ? 2 : 1;
  if (!av_context_ || av_context_->sample_rate != sample_rate ||
      av_context_->channels != static_cast<int>(channels)) {
    for (auto& spare : spare_contexts_) {
      if (REXCVAR_GET(xma_flush_streams) && spare && spare->sample_rate == sample_rate &&
          spare->channels == static_cast<int>(channels)) {
        std::swap(av_context_, spare);  // the current one is kept for its format
        if (spare && !spare->sample_rate) avcodec_free_context(&spare);  // never opened
        avcodec_flush_buffers(av_context_);  // a new stream
        return 1;
      }
    }
    if (av_context_ && av_context_->sample_rate && REXCVAR_GET(xma_flush_streams)) {  // keep it, replacing the oldest spare
      auto& slot = spare_contexts_[next_spare_++ % spare_contexts_.size()];
      if (slot) avcodec_free_context(&slot);
      slot = av_context_;
    } else if (!REXCVAR_GET(xma_flush_streams)) {
      if (AVCodecContext* fresh = FreshContexts::Get().Take(av_codec_, sample_rate, int(channels))) {
        FreshContexts::Get().Free(av_context_);
        av_context_ = fresh;
        return 1;
      }
      FreshContexts::Get().Free(av_context_);
      av_context_ = nullptr;
    } else {
      avcodec_free_context(&av_context_);
    }
    av_context_ = avcodec_alloc_context3(av_codec_);

    av_context_->sample_rate = sample_rate;
    av_context_->channels = channels;
    av_context_->flags2 |= AV_CODEC_FLAG2_SKIP_MANUAL;

    if (avcodec_open2(av_context_, av_codec_, NULL) < 0) {
      REXAPU_ERROR("XmaContext: Failed to reopen FFmpeg context");
      return -1;
    }
    return 1;
  }
  return 0;
}

void XmaContext::PreparePacket(uint32_t frame_size, uint32_t frame_padding) {
  av_packet_->data = xma_frame_.data();
  av_packet_->size = static_cast<int>(1 + ((frame_padding + frame_size) / 8) +
                                      (((frame_padding + frame_size) % 8) ? 1 : 0));

  auto padding_end = av_packet_->size * 8 - (8 + frame_padding + frame_size);
  assert_true(padding_end < 8);
  xma_frame_[0] = ((frame_padding & 7) << 5) | ((padding_end & 7) << 2);
}

bool XmaContext::DecodePacket(AVCodecContext* av_context, const AVPacket* av_packet,
                              AVFrame* av_frame) {
  if (REXCVAR_GET(xma_direct_decode)) {
    av_frame_unref(av_frame);
    int got_frame = 0;
    const int ret = av_context->codec->decode(av_context, av_frame, &got_frame, const_cast<AVPacket*>(av_packet));
    if (ret < 0) {
      char errbuf[AV_ERROR_MAX_STRING_SIZE];
      av_strerror(ret, errbuf, sizeof(errbuf));
      REXAPU_ERROR("XmaContext {}: Error during decoding: {} ({})", id(), errbuf, ret);
      return false;
    }
    return got_frame != 0;
  }
  auto ret = avcodec_send_packet(av_context, av_packet);
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    REXAPU_ERROR("XmaContext {}: Error sending packet for decoding: {} ({})", id(), errbuf, ret);
    return false;
  }
  ret = avcodec_receive_frame(av_context, av_frame);

  if (ret == AVERROR(EAGAIN)) {
    return false;
  }
  if (ret < 0) {
    char errbuf[AV_ERROR_MAX_STRING_SIZE];
    av_strerror(ret, errbuf, sizeof(errbuf));
    REXAPU_ERROR("XmaContext {}: Error during decoding: {} ({})", id(), errbuf, ret);
    return false;
  }
  return true;
}

void XmaContext::VerifyNextFrames() {
  if (verify_context_) avcodec_free_context(&verify_context_);
  verify_frames_ = REXCVAR_GET(xma_verify_flush) ? 4 : 0;
}

void XmaContext::VerifyFlush() {
  --verify_frames_;
  if (!verify_context_) {
    verify_context_ = avcodec_alloc_context3(av_codec_);
    verify_context_->sample_rate = av_context_->sample_rate;
    verify_context_->channels = av_context_->channels;
    verify_context_->flags2 |= AV_CODEC_FLAG2_SKIP_MANUAL;
    avcodec_open2(verify_context_, av_codec_, nullptr);
    if (!verify_frame_) verify_frame_ = av_frame_alloc();
  }
  bool same = DecodePacket(verify_context_, av_packet_, verify_frame_) &&
              verify_frame_->nb_samples == av_frame_->nb_samples;
  for (int c = 0; same && c < av_context_->channels; ++c)
    same = !std::memcmp(verify_frame_->data[c], av_frame_->data[c], size_t(av_frame_->nb_samples) * sizeof(float));
  (same ? verified_same_ : verified_different_).fetch_add(1, std::memory_order_relaxed);
  if (!verify_frames_) avcodec_free_context(&verify_context_);
}

void XmaContext::Decode(XMA_CONTEXT_DATA* data) {
  SCOPE_profile_cpu_f("apu");

  if (!data->IsAnyInputBufferValid()) {
    return;
  }

  if (current_frame_remaining_subframes_ > 0) {
    return;
  }

  if (!data->IsCurrentInputBufferValid()) {
    SwapInputBuffer(data);
    if (!data->IsCurrentInputBufferValid()) {
      return;
    }
  }

  uint8_t* current_input_buffer = GetCurrentInputBuffer(data);
  const bool quiet = is_quiet();

  if (!quiet) input_buffer_.fill(0);

  // Loop-end frame: decode it here (output limited to loop_subframe_end),
  // jump to loop_start afterwards in the next-offset step.
  // A loop end below 32 bits matches no frame (see ActiveLoopEnd).
  bool is_loop_end_frame = false;
  if (uint32_t loop_end = 0; ActiveLoopEnd(*data, &loop_end)) {
    is_loop_end_frame = (data->input_buffer_read_offset == loop_end);
  } else {
    NoteLoopDisabled(id(), *data, &loop_off_reported_);
  }

  if (!data->output_buffer_block_count) {
    REXAPU_ERROR("XmaContext {}: Error - Received 0 for output_buffer_block_count!", id());
    return;
  }

  if (data->input_buffer_read_offset < kBitsPerPacketHeader) {
    data->input_buffer_read_offset = kBitsPerPacketHeader;
  }

  const uint32_t current_input_size = GetCurrentInputBufferSize(data);
  const uint32_t current_input_packet_count = current_input_size / kBytesPerPacket;

  const int16_t packet_index = GetPacketNumber(current_input_size, data->input_buffer_read_offset);

  if (packet_index == -1) {
    REXAPU_ERROR("XmaContext {}: Invalid packet index. Input read offset: {}", id(),
                 static_cast<uint32_t>(data->input_buffer_read_offset));
    // Work must publish the error and release the lock. Without this state, it
    // repeated Decode forever with the same offset outside the input.
    data->error_status = 4;
    return;
  }

  uint8_t* packet = current_input_buffer + (packet_index * kBytesPerPacket);
  const uint32_t packet_first_frame_offset = xma::GetPacketFrameOffset(packet);
  uint32_t relative_offset = data->input_buffer_read_offset % kBitsPerPacket;

  if (relative_offset < packet_first_frame_offset) {
    data->input_buffer_read_offset = (packet_index * kBitsPerPacket) + packet_first_frame_offset;
    relative_offset = packet_first_frame_offset;
  }

  const uint8_t skip_count = xma::GetPacketSkipCount(packet);

  // Full packet skip (0xFF) -- no new frames begin in this packet.
  if (skip_count == 0xFF) {
    AdvanceInputPacket(data, packet_index + 1);
    return;
  }

  kPacketInfo packet_info = GetPacketInfo(packet, relative_offset);
  const uint32_t packet_to_skip = skip_count + 1;
  const uint32_t next_packet_index = packet_index + packet_to_skip;

  // Frame header split across packet boundary.
  if (packet_info.current_frame_size_ == 0) {
    const uint8_t* next_packet = GetNextPacket(data, next_packet_index, current_input_packet_count);
    if (!next_packet) {
      // A split header still belongs to the current buffer. Do not release it
      // before the producer publishes its continuation in the other buffer.
      if (kBitsPerPacket - relative_offset < kBitsPerFrameHeader &&
          next_packet_index >= current_input_packet_count &&
          !data->IsInputBufferValid(data->current_buffer ^ 1)) {
        return;
      }
      SwapInputBuffer(data);
      return;
    }
    std::memcpy(input_buffer_.data(), packet + kBytesPerPacketHeader, kBytesPerPacketData);
    std::memcpy(input_buffer_.data() + kBytesPerPacketData, next_packet + kBytesPerPacketHeader,
                kBytesPerPacketData);

    BitStream combined(input_buffer_.data(), (kBitsPerPacket - kBitsPerPacketHeader) * 2);
    combined.SetOffset(relative_offset - kBitsPerPacketHeader);

    uint64_t frame_size = combined.Peek(kBitsPerFrameHeader);
    if (frame_size == xma::kMaxFrameLength) {
      data->error_status = 4;
      return;
    }
    packet_info.current_frame_size_ = static_cast<uint32_t>(frame_size);
  }

  BitStream stream(current_input_buffer, (packet_index + 1) * kBitsPerPacket);
  stream.SetOffset(data->input_buffer_read_offset);

  const uint64_t bits_to_copy = GetAmountOfBitsToRead(static_cast<uint32_t>(stream.BitsRemaining()),
                                                      packet_info.current_frame_size_);

  if (bits_to_copy == 0) {
    REXAPU_ERROR("XmaContext {}: There are no bits to copy!", id());
    SwapInputBuffer(data);
    return;
  }

  if (packet_info.isLastFrameInPacket()) {
    if (stream.BitsRemaining() < packet_info.current_frame_size_) {
      const uint8_t* next_packet =
          GetNextPacket(data, next_packet_index, current_input_packet_count);
      if (!next_packet) {
        if (next_packet_index >= current_input_packet_count &&
            !data->IsInputBufferValid(data->current_buffer ^ 1)) {
          return;
        }
        data->error_status = 4;
        return;
      }
      if (!quiet)
        std::memcpy(input_buffer_.data() + kBytesPerPacketData, next_packet + kBytesPerPacketHeader,
                    kBytesPerPacketData);
    }
  }

  if (!quiet) std::memcpy(input_buffer_.data(), packet + kBytesPerPacketHeader, kBytesPerPacketData);

  stream = BitStream(input_buffer_.data(), (kBitsPerPacket - kBitsPerPacketHeader) * 2);
  stream.SetOffset(relative_offset - kBitsPerPacketHeader);

  decoded_frame_.fill(0);

  bool decoded = quiet;
  if (quiet) {
    decoder_stale_ = true;
    frames_quiet_.fetch_add(1, std::memory_order_relaxed);
  } else {
    xma_frame_.fill(0);
    const uint32_t padding_start =
        static_cast<uint8_t>(stream.Copy(xma_frame_.data() + 1, packet_info.current_frame_size_));
    const int rate = GetSampleRate(data->sample_rate);
    const int channels = data->is_stereo ? 2 : 1;
    const bool new_format = rate != stream_rate_ || channels != stream_channels_;
    stream_rate_ = rate;
    stream_channels_ = channels;
    const bool fresh = new_format || decoder_stale_ || codec_flushed_;
    codec_flushed_ = false;
    if (decoder_stale_) {
      if (!new_format) VerifyNextFrames();
    } else if (new_format) {
      // A new codec format restarts its output; the carried tail belongs to the
      // old stream.
      carry_valid_ = false;
    }
    if (fresh) codec_flush_pending_ = true;
    decoder_stale_ = false;
    codec_rate_id_ = data->sample_rate;
    codec_stereo_ = bool(data->is_stereo);
    PreparePacket(packet_info.current_frame_size_, padding_start);
    decoded = DecodeFrame(fresh, rate, bool(data->is_stereo));
    if (codec_failed_) {
      codec_failed_ = false;
      data->error_status = 4;
      return;
    }
    frames_decoded_.fetch_add(1, std::memory_order_relaxed);
    if (verify_frames_ && decoded && frame_from_codec_) VerifyFlush();
    if (REXCVAR_GET(xma_trace_buffers) && dumped_ptr_ && traced_frames_ < 2000 &&
        data->GetCurrentInputBufferAddress() == dumped_ptr_) {
      ++traced_frames_;
      REXLOG_INFO("xma: ctx {} frame at bit {} (packet {}, rel {}) size {} bits, padding {}, decoded {}, carry {}, "
                  "codec rate {} ch {}, last frame in packet {}",
                  id_, uint32_t(data->input_buffer_read_offset), packet_index, relative_offset,
                  packet_info.current_frame_size_, padding_start, decoded, carry_valid_,
                  av_context_ ? av_context_->sample_rate : -1, av_context_ ? av_context_->channels : -1,
                  packet_info.isLastFrameInPacket());
    }
  }
  if (decoded && !quiet) {
    // Diagnostic (audio_dump_xma_s): the whole frame as it comes out of FFmpeg.
    DumpXma(id(), 0, GetSampleRate(data->sample_rate), data->is_stereo ? 2 : 1, decoded_frame_.data(),
              size_t(kBytesPerFrameChannel) << data->is_stereo);
    // --xma_dump_raw=PATH: every decoded frame as {u32 context, u32 sample rate, u32 channels,
    // u32 samples per channel, u32 steady-clock ms} + the big-endian int16 PCM the guest reads, to
    // tell decoder artifacts from the game mixer's. The clock lines up with --audio_dump_raw's
    // "audio dump starts at steady ms" log line.
    if (const std::string& path = REXCVAR_GET(xma_dump_raw); !path.empty()) {
      static std::mutex dump_mutex;
      static FILE* dump = nullptr;
      std::lock_guard lock(dump_mutex);
      if (!dump) dump = std::fopen(path.c_str(), "wb");
      if (dump) {
        const uint32_t ms = uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch())
                                         .count());
        uint32_t header[5] = {id_, uint32_t(av_context_->sample_rate), 1u + uint32_t(data->is_stereo),
                              uint32_t(kSamplesPerFrame), ms};
        std::fwrite(header, sizeof(header), 1, dump);
        std::fwrite(decoded_frame_.data(), 1, kBytesPerFrameChannel << data->is_stereo, dump);
      }
    }
    if (REXCVAR_GET(xma_trace)) {
      static uint32_t last_peak[512];
      uint32_t& last = last_peak[id_ & 511];
      const uint32_t peak = FramePeak(decoded_frame_.data(), kBytesPerFrameChannel << data->is_stereo);
      if (peak >= 29000 || (peak >= 3000 && peak > last * 10))
        REXLOG_INFO("xma: ctx {} loud frame peak {} (previous {}), stereo {}, input offset {}, out w/r {}/{}",
                    id_, peak, last, uint32_t(data->is_stereo), uint32_t(data->input_buffer_read_offset),
                    uint32_t(data->output_buffer_write_offset), uint32_t(data->output_buffer_read_offset));
      last = peak;
    }
  }
  if (decoded) {
    // Realign the decoder's output onto the bitstream's sample numbering: the
    // samples of the frame just decoded run from kDecoderStartPadding into this
    // block and finish in the head of the next one.
    const size_t pad_bytes = kDecoderStartPadding * kBytesPerSample << data->is_stereo;
    const size_t carry_bytes = (kBytesPerFrameChannel << data->is_stereo) - pad_bytes;

    // Loop end: limit output to subframes 0..loop_subframe_end.
    const uint8_t decoded_output_limit =
        is_loop_end_frame ? static_cast<uint8_t>((data->loop_subframe_end + 1) << data->is_stereo)
                          : 0;
    // Loop start: skip leading subframes per loop_subframe_skip. skip == 4
    // means the whole frame is a warm-up frame (frame-aligned loop start):
    // decode seeds the codec state, output is fully discarded.
    const uint8_t decoded_start_skip =
        loop_start_skip_pending_ ? static_cast<uint8_t>(data->loop_subframe_skip << data->is_stereo)
                                 : 0;
    loop_start_skip_pending_ = false;

    if (carry_valid_) {
      std::memcpy(raw_frame_.data(), carry_frame_.data(), carry_bytes);
      std::memcpy(raw_frame_.data() + carry_bytes, decoded_frame_.data(), pad_bytes);

      current_frame_remaining_subframes_ = 4 << data->is_stereo;
      loop_frame_output_limit_ = pending_output_limit_;
      current_frame_remaining_subframes_ -=
          std::min(pending_start_skip_, current_frame_remaining_subframes_);
    }

    std::memcpy(carry_frame_.data(), decoded_frame_.data() + pad_bytes, carry_bytes);
    carry_valid_ = true;
    pending_output_limit_ = decoded_output_limit;
    pending_start_skip_ = decoded_start_skip;
  } else {
    // A dropped frame breaks the carry's adjacency; re-prime rather than splice
    // two blocks that are not neighbors.
    carry_valid_ = false;
  }

  // Compute where to go next.
  if (is_loop_end_frame) {
    UpdateLoopStatus(data);
    return;
  }

  if (!packet_info.isLastFrameInPacket()) {
    const uint32_t next_frame_offset =
        (data->input_buffer_read_offset + bits_to_copy) % kBitsPerPacket;
    data->input_buffer_read_offset = (packet_index * kBitsPerPacket) + next_frame_offset;
    return;
  }

  AdvanceInputPacket(data, next_packet_index);
}

void XmaContext::ConvertFrame(const uint8_t** samples, bool is_two_channel,
                              uint8_t* output_buffer) {
  // Loop through every sample, convert and drop it into the output array.
  // If more than one channel, we need to interleave the samples from each
  // channel next to each other. Always saturate because FFmpeg output is
  // not limited to [-1, 1] (for example 1.095 as seen in 5454082B).
  constexpr float scale = (1 << 15) - 1;
  auto out = reinterpret_cast<int16_t*>(output_buffer);

  // For testing of vectorized versions, stereo audio is common in 4D5307E6,
  // since the first menu frame; the intro cutscene also has more than 2
  // channels.
#if REX_ARCH_AMD64
  static_assert(kSamplesPerFrame % 8 == 0);
  const auto in_channel_0 = reinterpret_cast<const float*>(samples[0]);
  const __m128 scale_mm = _mm_set1_ps(scale);
  if (is_two_channel) {
    const auto in_channel_1 = reinterpret_cast<const float*>(samples[1]);
    const __m128i shufmask = _mm_set_epi8(14, 15, 6, 7, 12, 13, 4, 5, 10, 11, 2, 3, 8, 9, 0, 1);
    for (uint32_t i = 0; i < kSamplesPerFrame; i += 4) {
      // Load 8 samples, 4 for each channel.
      __m128 in_mm0 = _mm_loadu_ps(&in_channel_0[i]);
      __m128 in_mm1 = _mm_loadu_ps(&in_channel_1[i]);
      // Rescale.
      in_mm0 = _mm_mul_ps(in_mm0, scale_mm);
      in_mm1 = _mm_mul_ps(in_mm1, scale_mm);
      // Cast to int32.
      __m128i out_mm0 = _mm_cvtps_epi32(in_mm0);
      __m128i out_mm1 = _mm_cvtps_epi32(in_mm1);
      // Saturated cast and pack to int16.
      __m128i out_mm = _mm_packs_epi32(out_mm0, out_mm1);
      // Interleave channels and byte swap.
      out_mm = _mm_shuffle_epi8(out_mm, shufmask);
      // Store, as [out + i * 4] movdqu.
      _mm_storeu_si128(reinterpret_cast<__m128i*>(&out[i * 2]), out_mm);
    }
  } else {
    const __m128i shufmask = _mm_set_epi8(14, 15, 12, 13, 10, 11, 8, 9, 6, 7, 4, 5, 2, 3, 0, 1);
    for (uint32_t i = 0; i < kSamplesPerFrame; i += 8) {
      // Load 8 samples, as [in_channel_0 + i * 4] and
      // [in_channel_0 + i * 4 + 16] movups.
      __m128 in_mm0 = _mm_loadu_ps(&in_channel_0[i]);
      __m128 in_mm1 = _mm_loadu_ps(&in_channel_0[i + 4]);
      // Rescale.
      in_mm0 = _mm_mul_ps(in_mm0, scale_mm);
      in_mm1 = _mm_mul_ps(in_mm1, scale_mm);
      // Cast to int32.
      __m128i out_mm0 = _mm_cvtps_epi32(in_mm0);
      __m128i out_mm1 = _mm_cvtps_epi32(in_mm1);
      // Saturated cast and pack to int16.
      __m128i out_mm = _mm_packs_epi32(out_mm0, out_mm1);
      // Byte swap.
      out_mm = _mm_shuffle_epi8(out_mm, shufmask);
      // Store, as [out + i * 2] movdqu.
      _mm_storeu_si128(reinterpret_cast<__m128i*>(&out[i]), out_mm);
    }
  }
#elif defined(__aarch64__)
  // NEON, bit-identical to the scalar loop below: clamp_float (isgreater/isless selects, so NaN becomes the
  // lower bound), multiply by 32767, truncate toward zero, big-endian int16, channels interleaved.
  static_assert(kSamplesPerFrame % 4 == 0);
  const float32x4_t lo = vdupq_n_f32(-1.0f);
  const float32x4_t hi = vdupq_n_f32(1.0f);
  const float32x4_t scale_v = vdupq_n_f32(scale);
  const auto convert4 = [&](const float* in) {
    float32x4_t x = vld1q_f32(in);
    x = vbslq_f32(vcgtq_f32(x, lo), x, lo);  // std::isgreater(x, lo) ? x : lo
    x = vbslq_f32(vcltq_f32(x, hi), x, hi);  // std::isless(x, hi) ? x : hi
    return vmovn_s32(vcvtq_s32_f32(vmulq_f32(x, scale_v)));
  };
  const auto in_channel_0 = reinterpret_cast<const float*>(samples[0]);
  if (is_two_channel) {
    const auto in_channel_1 = reinterpret_cast<const float*>(samples[1]);
    for (uint32_t i = 0; i < kSamplesPerFrame; i += 4) {
      const int16x4x2_t z = vzip_s16(convert4(&in_channel_0[i]), convert4(&in_channel_1[i]));
      const int16x8_t both = vcombine_s16(z.val[0], z.val[1]);
      vst1q_u8(reinterpret_cast<uint8_t*>(&out[i * 2]), vrev16q_u8(vreinterpretq_u8_s16(both)));
    }
  } else {
    for (uint32_t i = 0; i < kSamplesPerFrame; i += 4) {
      vst1_u8(reinterpret_cast<uint8_t*>(&out[i]),
              vrev16_u8(vreinterpret_u8_s16(convert4(&in_channel_0[i]))));
    }
  }
#else
  uint32_t o = 0;
  for (uint32_t i = 0; i < kSamplesPerFrame; i++) {
    for (uint32_t j = 0; j <= uint32_t(is_two_channel); j++) {
      // Select the appropriate array based on the current channel.
      auto in = reinterpret_cast<const float*>(samples[j]);

      // Raw samples sometimes aren't within [-1, 1]
      float scaled_sample = rex::clamp_float(in[i], -1.0f, 1.0f) * scale;

      // Convert the sample and output it in big endian.
      auto sample = static_cast<int16_t>(scaled_sample);
      out[o++] = rex::byte_swap(sample);
    }
  }
#endif
}

}  // namespace rex::audio
