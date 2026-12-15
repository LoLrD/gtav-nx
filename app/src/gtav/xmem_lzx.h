#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

size_t gtav_xmem_lzx_size(const uint8_t* data, size_t size);
int gtav_xmem_lzx_unpack(const uint8_t* data, size_t size, uint8_t* out, size_t out_size);

#ifdef __cplusplus
}
#endif
