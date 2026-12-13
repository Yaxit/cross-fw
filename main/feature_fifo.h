#ifndef FEATURE_FIFO_H
#define FEATURE_FIFO_H

#include <stdbool.h>
#include <stddef.h>

#include "keyword_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    size_t next_frame;
    size_t frame_count;
    float data[KEYWORD_MFCC_COEFFS * KEYWORD_MODEL_FRAMES];
} feature_fifo_t;

void feature_fifo_reset(feature_fifo_t *fifo);
bool feature_fifo_push(feature_fifo_t *fifo, const float *mfcc_frame, size_t coeff_count);
bool feature_fifo_is_full(const feature_fifo_t *fifo);
size_t feature_fifo_frame_count(const feature_fifo_t *fifo);
void feature_fifo_export_contiguous(const feature_fifo_t *fifo,
                                    float *output,
                                    size_t coeff_count,
                                    size_t frame_count);

#ifdef __cplusplus
}
#endif

#endif