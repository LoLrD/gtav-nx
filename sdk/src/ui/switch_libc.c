/**
 * libc functions newlib for devkitA64 does not provide and the SDK's
 * dependencies call (FFmpeg's av_malloc).
 */
#include <errno.h>
#include <malloc.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/reent.h>

int posix_memalign(void** out, size_t alignment, size_t size) {
  void* block = memalign(alignment, size);
  if (!block) return ENOMEM;
  *out = block;
  return 0;
}

extern char *fake_heap_start, *fake_heap_end;
extern uint64_t plume_region_give_back_for_sbrk(void) __attribute__((weak));

static char* heap_break;

void* _sbrk_r(struct _reent* r, ptrdiff_t incr) {
  __malloc_lock(r);
  if (!heap_break) heap_break = fake_heap_start;
  char* const prev = heap_break;
  char* end = fake_heap_end ? fake_heap_end : (char*)__builtin_frame_address(0);
  if (prev && incr > 0 && prev + incr > end && fake_heap_end && plume_region_give_back_for_sbrk &&
      plume_region_give_back_for_sbrk() != 0)
    end = fake_heap_end;
  void* result;
  if (!prev || prev + incr > end) {
    r->_errno = ENOMEM;
    result = (void*)-1;
  } else {
    heap_break = prev + incr;
    result = prev;
  }
  __malloc_unlock(r);
  return result;
}
