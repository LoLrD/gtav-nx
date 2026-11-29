/**
 * libc functions newlib for devkitA64 does not provide and the SDK's
 * dependencies call (FFmpeg's av_malloc).
 */
#include <errno.h>
#include <malloc.h>
#include <stddef.h>

int posix_memalign(void** out, size_t alignment, size_t size) {
  void* block = memalign(alignment, size);
  if (!block) return ENOMEM;
  *out = block;
  return 0;
}
