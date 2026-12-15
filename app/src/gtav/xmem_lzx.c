#include "xmem_lzx.h"

#include <stdlib.h>
#include <string.h>

#include "system.h"
#include "lzx.h"

#define lzxd_init gtav_lzxd_init
#define lzxd_set_reference_data gtav_lzxd_set_reference_data
#define lzxd_set_output_length gtav_lzxd_set_output_length
#define lzxd_decompress gtav_lzxd_decompress
#define lzxd_free gtav_lzxd_free
#define block_length block_remaining
#include "lzxd.c"
#undef block_length

enum { kXMemFrame = 0x8000, kXMemWindowBits = 16 };

struct XMemFile {
  uint8_t* data;
  off_t size;
  off_t at;
};

static int XMemRead(struct mspack_file* file, void* buffer, int bytes) {
  struct XMemFile* f = (struct XMemFile*)file;
  off_t n = f->size - f->at;
  if (n > bytes) n = bytes;
  memcpy(buffer, f->data + f->at, (size_t)n);
  f->at += n;
  return (int)n;
}

static int XMemWrite(struct mspack_file* file, void* buffer, int bytes) {
  struct XMemFile* f = (struct XMemFile*)file;
  off_t n = f->size - f->at;
  if (n > bytes) n = bytes;
  memcpy(f->data + f->at, buffer, (size_t)n);
  f->at += n;
  return (int)n;
}

static void* XMemAlloc(struct mspack_system* system, size_t bytes) {
  (void)system;
  return calloc(bytes, 1);
}

static void XMemFree(void* p) { free(p); }

static void XMemCopy(void* src, void* dst, size_t bytes) { memcpy(dst, src, bytes); }

static size_t XMemChunks(const uint8_t* data, size_t size, uint8_t* payload, size_t* payload_size) {
  size_t at = 0, full = 0, used = 0;
  while (at + 2 <= size) {
    size_t bytes, frame = kXMemFrame;
    if (data[at] == 0xFF) {
      if (at + 5 > size) return 0;
      frame = (size_t)data[at + 1] << 8 | data[at + 2];
      bytes = (size_t)data[at + 3] << 8 | data[at + 4];
      at += 5;
    } else {
      bytes = (size_t)data[at] << 8 | data[at + 1];
      at += 2;
    }
    if (!bytes) break;
    if (at + bytes > size) return 0;
    if (payload) memcpy(payload + used, data + at, bytes);
    used += bytes;
    full += frame;
    at += bytes;
  }
  if (payload_size) *payload_size = used;
  return full;
}

size_t gtav_xmem_lzx_size(const uint8_t* data, size_t size) { return XMemChunks(data, size, NULL, NULL); }

int gtav_xmem_lzx_unpack(const uint8_t* data, size_t size, uint8_t* out, size_t out_size) {
  uint8_t* payload = (uint8_t*)malloc(size ? size : 1);
  size_t payload_size = 0;
  if (!payload) return MSPACK_ERR_NOMEMORY;
  if (!XMemChunks(data, size, payload, &payload_size)) {
    free(payload);
    return MSPACK_ERR_DATAFORMAT;
  }
  struct mspack_system system = {0};
  system.read = XMemRead;
  system.write = XMemWrite;
  system.alloc = XMemAlloc;
  system.free = XMemFree;
  system.copy = XMemCopy;
  struct XMemFile in = {payload, (off_t)payload_size, 0};
  struct XMemFile dst = {out, (off_t)out_size, 0};
  struct lzxd_stream* lzx = gtav_lzxd_init(&system, (struct mspack_file*)&in, (struct mspack_file*)&dst,
                                           kXMemWindowBits, 0, kXMemFrame, (off_t)out_size, 0);
  int result = MSPACK_ERR_NOMEMORY;
  if (lzx) {
    result = gtav_lzxd_decompress(lzx, (off_t)out_size);
    gtav_lzxd_free(lzx);
  }
  free(payload);
  return result;
}
