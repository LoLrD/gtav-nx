#ifndef AVCODEC_XMAFRAMES_H
#define AVCODEC_XMAFRAMES_H

#include <stdint.h>

#include "avcodec.h"

#define FF_XMAFRAMES_CHANNELS 2
#define FF_XMAFRAMES_SAMPLES  512
#define FF_XMAFRAMES_BANDS    29

typedef struct FFXmaFramesChannel {
    float    overlap[FF_XMAFRAMES_SAMPLES / 2];
    int      saved_scale_factors[2][FF_XMAFRAMES_BANDS];
    int      max_scale_factor;
    int      quant_step;
    uint16_t num_vec_coeffs;
    int16_t  prev_block_len;
    int8_t   scale_factor_step;
    int8_t   scale_factor_idx;
    uint8_t  table_idx;
} FFXmaFramesChannel;

typedef struct FFXmaFramesState {
    FFXmaFramesChannel channel[FF_XMAFRAMES_CHANNELS];
} FFXmaFramesState;

void ff_xmaframes_state_reset(FFXmaFramesState *state);

int ff_xmaframes_decode(AVCodecContext *avctx, FFXmaFramesState *state,
                        const uint8_t *data, int size, float *const *planes);

#endif
