/*
 * Port 1687 (host code round 2, 2026-12-27): the XMA frame decoder's samples, read where it made them.
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#ifndef AVCODEC_XMAFRAMES_H
#define AVCODEC_XMAFRAMES_H

#include <stdint.h>

#include "avcodec.h"

/**
 * What a caller of ff_xmaframes_decoder's decode() can put into AVFrame.opaque, with data[0] NULL and format, channels and nb_samples as the
 * decoder's: take() is called during decode() when a frame is given (got_frame is set then, as always), with the decoder's own samples of each
 * channel. They are good until take() returns; nothing is copied, and the frame's data stays NULL. A frame that does not fit the decoder gets a
 * buffer of FFmpeg's, as any other (AVFrame.buf[0] is set then), and take() is not called.
 */
typedef struct XmaFrameTaker {
    void (*take)(struct XmaFrameTaker *taker, const uint8_t *const *samples);
} XmaFrameTaker;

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
                        const uint8_t *data, int size, XmaFrameTaker *taker);

#endif /* AVCODEC_XMAFRAMES_H */
