#ifndef MODEL_INFERENCE_H
#define MODEL_INFERENCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "feature_fifo.h"

#ifdef __cplusplus
extern "C" {
#endif

bool model_inference_init(void);
bool model_inference_has_model(void);
size_t model_inference_model_size_bytes(void);
bool model_inference_run(const feature_fifo_t *fifo, float *scores_out, size_t score_count);
const float *model_inference_last_scores(void);
const int8_t *model_inference_last_input(void);

#ifdef __cplusplus
}
#endif

#endif