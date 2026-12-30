#include "gtav_photos.h"

#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "gtav_photo_files.h"
#include "renut_engine/gpu/banjo_renut_tuning.h"
#include "renut_engine/gpu/d3d/resolved_readback.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <deque>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_photos, true, "GTAV",
                    "The phone's photos are kept in the photos folder next to the game and the pause menu's gallery shows "
                    "them, without the publisher's services")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_826C0E10);
REX_EXTERN(__imp__sub_82755210);
REX_EXTERN(__imp__sub_82755420);
REX_EXTERN(__imp__sub_827558A8);
REX_EXTERN(__imp__sub_8275DC50);
REX_EXTERN(__imp__sub_82768C28);
REX_EXTERN(__imp__sub_827716C8);
REX_EXTERN(__imp__sub_82773B00);
REX_EXTERN(__imp__sub_827F5B50);
REX_EXTERN(__imp__sub_83004720);

namespace gtav::photos {

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kListUpdate = At(0x768EB0), kLoadUpdate = At(0x7718B8), kSaveUpdate = At(0x763B40);

constexpr uint32_t kTextureLoader = At(0x1B4EFA8), kLoadedPhotos = At(0x1B2AFC0), kError = At(0x1919E64);

constexpr uint32_t kGallery = At(0x1B2B190);
constexpr uint32_t kGalleryCount = 13832, kFirstPhoto = 8, kPhotoBytes = 144;
constexpr uint32_t kPhotoTitle = 12, kPhotoDescription = 20, kPhotoData = 32, kPhotoName = 112;
constexpr uint32_t kStringLength = 4;

constexpr uint32_t kListed = 56, kListCount = 5376, kListTotal = 5388;

constexpr uint32_t kStatus = 4, kStep = 12;
constexpr uint32_t kCountOnly = 16;
constexpr uint32_t kSaveJpeg = 16, kSaveSize = 20, kSaveData = 104, kSaveTitle = 108, kSaveDescription = 116;
constexpr uint32_t kOpDone = 0;
constexpr uint32_t kSaveSends = 1, kSaveFails = 3, kLoadWaits = 3, kOurStep = 100;

constexpr uint32_t kDelete = 14, kRename = 17;
constexpr uint32_t kRequestPhoto = 4, kRequestIsNew = 292;
constexpr uint32_t kRequestDone = 0, kRequestWaits = 1, kRequestFailed = 2;

constexpr uint32_t kTargetTexture = 88;

constexpr uint32_t kErrorNoRoom = 5, kErrorNotSaved = 17;

constexpr uint32_t kThreadBlock = 308, kScriptName = 104;
constexpr uint32_t kFirstRequest = 0x50000000, kFound = 200, kMissing = 404;

constexpr std::string_view kOurs = "photo:";
constexpr size_t kWorkerStack = 256 << 10;

enum Scratch : uint32_t {
  kName = 0,
  kTitle = 64,
  kDescription = 384,
  kTaken = 704,
  kLanguage = 712,
  kEvent = 720,
  kData = 768,
  kDataRoom = 1280,
  kScratchBytes = kData + kDataRoom
};

struct Job {
  std::atomic<bool> done{false};
  Result result = Result::kFailed;
  std::vector<Photo> photos;
  std::vector<uint8_t> jpeg;
};

struct Answer {
  uint32_t native, value;
  bool also_controller;
};
constexpr Answer kAnswers[] = {
    {At(0xCE9F98), 1, false}, {At(0xCDAAB0), 1, false}, {At(0xCDAAF0), 1, true}, {At(0xCDAB28), 1, false},
    {At(0xCE1AF8), 1, false}, {At(0xCDAD58), 1, false}, {At(0xCDAD90), 3, false},
};
constexpr size_t kAnswerCount = std::size(kAnswers);

bool g_on = false;
std::filesystem::path g_folder;
uint32_t g_scratch = 0;
uint32_t g_request = 0;
std::shared_ptr<Job> g_job;
std::shared_ptr<Job> g_file;
PPCFunc* g_load_update = nullptr;
PPCFunc* g_save_update = nullptr;
std::array<PPCFunc*, kAnswerCount> g_natives;

std::mutex g_work_mutex;
std::condition_variable g_work_added;
std::deque<std::function<void()>> g_work;

void WorkLoop() {
  for (;;) {
    std::unique_lock lock(g_work_mutex);
    g_work_added.wait(lock, [] { return !g_work.empty(); });
    const std::function<void()> work = std::move(g_work.front());
    g_work.pop_front();
    lock.unlock();
    work();
  }
}

template <class Work>
std::shared_ptr<Job> StartJob(Work&& work) {
  static const bool started = banjo::renut_gpu::StartLongLivedThread(&WorkLoop, kWorkerStack);
  static_cast<void>(started);
  auto job = std::make_shared<Job>();
  {
    const std::lock_guard lock(g_work_mutex);
    g_work.emplace_back([job, work = std::forward<Work>(work)] {
      work(*job);
      job->done.store(true, std::memory_order_release);
    });
  }
  g_work_added.notify_one();
  return job;
}

bool Done(const Job& job) { return job.done.load(std::memory_order_acquire); }

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

void PutWord(uint8_t* base, uint32_t at, uint32_t value) {
  Put(Host(base, at), value);
  Mark(base, at, 4);
}

void PutLong(uint8_t* base, uint32_t at, int64_t value) {
  PutWord(base, at, uint32_t(uint64_t(value) >> 32));
  PutWord(base, at + 4, uint32_t(value));
}

const char* Text(uint8_t* base, uint32_t at) { return reinterpret_cast<const char*>(Host(base, at)); }

std::string StringAt(uint8_t* base, uint32_t at) {
  const uint32_t length = Get16(Host(base, at + kStringLength));
  return length ? std::string(Text(base, Word(base, at)), length) : std::string();
}

uint32_t PutText(uint8_t* base, uint32_t at, const std::string& text) {
  std::memcpy(Host(base, at), text.c_str(), text.size() + 1);
  Mark(base, at, uint32_t(text.size() + 1));
  return at;
}

uint32_t ScratchAt(uint32_t place) {
  if (!g_scratch) g_scratch = rex::system::kernel_memory()->SystemHeapAlloc(kScratchBytes);
  return g_scratch + place;
}

uint32_t CallGame(PPCContext& ctx, uint8_t* base, PPCFunc* function, std::initializer_list<uint32_t> arguments,
                  uint32_t ninth = 0) {
  const PPCContext saved = ctx;
  ctx.r1.u32 = (ctx.r1.u32 - 512) & ~15u;
  PutLong(base, ctx.r1.u32 + 80, ninth);
  PPCRegister* const registers[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10};
  size_t i = 0;
  for (const uint32_t argument : arguments) registers[i++]->u64 = argument;
  rex::ppc::CallGuest(function, ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

uint32_t PhotoAt(uint8_t* base, uint32_t photo) { return kGallery + kFirstPhoto + photo * kPhotoBytes; }

bool IsOurs(const char* name) { return std::string_view(name).starts_with(kOurs); }

std::string FileName(const std::string& name) { return name.substr(kOurs.size()); }

void FillList(PPCContext& ctx, uint8_t* base, bool count_only) {
  const uint32_t list = Word(base, kGallery);
  CallGame(ctx, base, __imp__sub_82755420, {list});
  uint32_t at = list;
  if (!count_only) {
    for (const Photo& photo : g_job->photos) {
      const uint32_t name = PutText(base, ScratchAt(kName), std::string(kOurs) + photo.name);
      const uint32_t title = PutText(base, ScratchAt(kTitle), photo.details.title);
      const uint32_t description = PutText(base, ScratchAt(kDescription), photo.details.description);
      const uint32_t data = PutText(base, ScratchAt(kData), photo.details.data);
      PutLong(base, ScratchAt(kTaken), LocalSeconds(photo.details.taken));
      PutWord(base, ScratchAt(kLanguage), 0);
      CallGame(ctx, base, __imp__sub_82755210, {at, name, title, description, ScratchAt(kTaken), data, 0, 0}, ScratchAt(kLanguage));
      at += kListed;
    }
  }
  const uint32_t count = uint32_t(g_job->photos.size());
  PutWord(base, list + kListCount, count);
  PutWord(base, list + kListTotal, count);
  CallGame(ctx, base, __imp__sub_82768C28, {count_only});
}

void ListUpdate(PPCContext& ctx, uint8_t* base) {
  const uint32_t op = ctx.r3.u32;
  ctx.r3.u64 = 0;
  if (Word(base, op + kStep) != kOurStep) {
    g_job = StartJob([](Job& job) { job.photos = ListPhotos(g_folder); });
    PutWord(base, op + kStep, kOurStep);
  }
  if (!Done(*g_job)) return;
  FillList(ctx, base, *Host(base, op + kCountOnly) != 0);
  REXLOG_INFO("[photos] {} in the folder", g_job->photos.size());
  PutWord(base, op + kStatus, kOpDone);
  ctx.r3.u64 = 1;
}

void SendFile(PPCContext& ctx, uint8_t* base) {
  auto* memory = rex::system::kernel_memory();
  const std::vector<uint8_t>& jpeg = g_file->jpeg;
  const uint32_t size = uint32_t(jpeg.size()), data = size ? memory->SystemHeapAlloc(size) : 0;
  if (data) {
    std::memcpy(Host(base, data), jpeg.data(), size);
    Mark(base, data, size);
  }
  const uint32_t event = ScratchAt(kEvent);
  PutWord(base, event, 0);
  PutWord(base, event + 8, g_request);
  PutWord(base, event + 12, data ? 0x01000000 : 0);
  PutWord(base, event + 16, data ? kFound : kMissing);
  PutWord(base, event + 20, data);
  PutWord(base, event + 24, data ? size : 0);
  CallGame(ctx, base, __imp__sub_827F5B50, {Word(base, kTextureLoader), event});
  if (data) memory->SystemHeapFree(data);
  g_file.reset();
}

void LoadUpdate(PPCContext& ctx, uint8_t* base) {
  if (Word(base, ctx.r3.u32 + kStep) == kLoadWaits && g_file && Done(*g_file)) SendFile(ctx, base);
  rex::ppc::CallGuest(g_load_update, ctx, base);
}

void SaveUpdate(PPCContext& ctx, uint8_t* base) {
  const uint32_t op = ctx.r3.u32;
  const uint32_t step = Word(base, op + kStep);
  if (step == kSaveSends) {
    const uint8_t* const jpeg = Host(base, Word(base, op + kSaveJpeg));
    g_job = StartJob([picture = std::vector<uint8_t>(jpeg, jpeg + Word(base, op + kSaveSize)),
                      details = Details{StringAt(base, op + kSaveTitle), StringAt(base, op + kSaveDescription),
                                        Text(base, Word(base, op + kSaveData)), int64_t(std::time(nullptr))}](Job& job) {
      job.result = WritePhoto(g_folder, details, picture);
      if (job.result == Result::kDone)
        REXLOG_INFO("[photos] saved, {} bytes", picture.size());
      else
        REXLOG_WARN("[photos] not saved to {}: reason {}, {} bytes", g_folder.string(), int(job.result), picture.size());
    });
    PutWord(base, op + kStep, kOurStep);
  }
  if (step == kSaveSends || step == kOurStep) {
    if (!Done(*g_job)) {
      ctx.r3.u64 = 0;
      return;
    }
    if (g_job->result == Result::kDone) {
      PutWord(base, op + kStatus, kOpDone);
    } else {
      PutWord(base, kError, g_job->result == Result::kNoRoom ? kErrorNoRoom : kErrorNotSaved);
      PutWord(base, op + kStep, kSaveFails);
    }
  }
  rex::ppc::CallGuest(g_save_update, ctx, base);
}

void StartChange(PPCContext& ctx, uint8_t* base, bool remove, uint32_t photo) {
  const uint32_t entry = PhotoAt(base, photo);
  std::string name = FileName(StringAt(base, entry + kPhotoName));
  if (remove) {
    g_job = StartJob([name = std::move(name)](Job& job) {
      job.result = RemovePhoto(g_folder, name);
      REXLOG_INFO("[photos] {} {}", name, job.result == Result::kDone ? "deleted" : "not deleted");
    });
    return;
  }
  const uint32_t data = ScratchAt(kData);
  CallGame(ctx, base, __imp__sub_8275DC50, {entry + kPhotoData, data, 1024, 1});
  g_job = StartJob([name = std::move(name),
                    details = Details{StringAt(base, entry + kPhotoTitle), StringAt(base, entry + kPhotoDescription),
                                      Text(base, data)}](Job& job) {
    job.result = ChangeDetails(g_folder, name, details);
    if (job.result != Result::kDone) REXLOG_WARN("[photos] {} not renamed: reason {}", name, int(job.result));
  });
}

uint32_t Change(PPCContext& ctx, uint8_t* base, uint32_t request, bool remove) {
  const uint32_t photo = Word(base, request + kRequestPhoto);
  if (*Host(base, request + kRequestIsNew)) {
    if (photo >= Word(base, kGallery + kGalleryCount)) return kRequestFailed;
    StartChange(ctx, base, remove, photo);
    *Host(base, request + kRequestIsNew) = 0;
    Mark(base, request + kRequestIsNew, 1);
  }
  if (!Done(*g_job)) return kRequestWaits;
  if (g_job->result != Result::kDone) return kRequestFailed;
  if (remove && CallGame(ctx, base, __imp__sub_827558A8, {kLoadedPhotos, request + kRequestPhoto}) & 0xFF)
    CallGame(ctx, base, __imp__sub_827716C8, {1, request + kRequestPhoto});
  return kRequestDone;
}

std::string_view ScriptName(const PPCContext& ctx, uint8_t* base) {
  return Text(base, Word(base, Word(base, ctx.r13.u32) + kThreadBlock) + kScriptName);
}

template <size_t I>
void AnswerCamera(PPCContext& ctx, uint8_t* base) {
  const std::string_view script = ScriptName(ctx, base);
  if (script != "appcamera" && !(kAnswers[I].also_controller && script == "cellphone_controller"))
    return rex::ppc::CallGuest(g_natives[I], ctx, base);
  PutWord(base, Word(base, ctx.r3.u32), kAnswers[I].value);
}

template <size_t... I>
void InstallAnswers(rex::runtime::FunctionDispatcher& dispatcher, std::index_sequence<I...>) {
  ((g_natives[I] = dispatcher.GetFunction(kAnswers[I].native), dispatcher.SetFunction(kAnswers[I].native, &AnswerCamera<I>)), ...);
}

}  // namespace

void Install() {
  g_on = REXCVAR_GET(gtav_photos);
  if (!g_on) return;
  g_folder = rex::filesystem::GetExecutableFolder() / "photos";
  auto& dispatcher = *rex::system::kernel_state()->function_dispatcher();
  g_load_update = dispatcher.GetFunction(kLoadUpdate);
  g_save_update = dispatcher.GetFunction(kSaveUpdate);
  dispatcher.SetFunction(kListUpdate, &ListUpdate);
  dispatcher.SetFunction(kLoadUpdate, &LoadUpdate);
  dispatcher.SetFunction(kSaveUpdate, &SaveUpdate);
  InstallAnswers(dispatcher, std::make_index_sequence<kAnswerCount>());
  REXLOG_INFO("[photos] on, folder {}", g_folder.string());
}

}  // namespace gtav::photos

using namespace gtav::photos;

bool GtavPhotoGalleryOpens(PPCRegister&) { return g_on; }

void GtavPhotoFileAllowed(PPCRegister& available) {
  if (g_on) available.u64 = 1;
}

void GtavPhotoTextAllowed(PPCRegister& refused) {
  if (g_on) refused.u64 = 0;
}

REX_HOOK_RAW(sub_826C0E10) {
  if (g_on) renut::gpu::ReadBackResolved(Word(base, ctx.r4.u32 + kTargetTexture));
  __imp__sub_826C0E10(ctx, base);
}

REX_HOOK_RAW(sub_82773B00) {
  const uint32_t request = ctx.r3.u32;
  const uint32_t kind = Word(base, request);
  if (g_on && (kind == kDelete || kind == kRename)) {
    ctx.r3.u64 = Change(ctx, base, request, kind == kDelete);
    return;
  }
  __imp__sub_82773B00(ctx, base);
}

REX_HOOK_RAW(sub_83004720) {
  if (!g_on || !ctx.r6.u32 || !IsOurs(Text(base, ctx.r6.u32))) {
    __imp__sub_83004720(ctx, base);
    return;
  }
  g_file = StartJob([name = FileName(Text(base, ctx.r6.u32))](Job& job) {
    job.jpeg = ReadPhoto(g_folder, name);
    if (job.jpeg.empty()) REXLOG_WARN("[photos] {} cannot be read", name);
  });
  g_request = g_request < kFirstRequest ? kFirstRequest : g_request + 1;
  ctx.r3.u64 = g_request;
}
