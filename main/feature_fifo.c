#include "feature_fifo.h"

#include <string.h>

void feature_fifo_reset(feature_fifo_t *fifo)
{
    if (fifo == NULL) {
        return;
    }
    memset(fifo, 0, sizeof(*fifo));
}

bool feature_fifo_push(feature_fifo_t *fifo, const float *mfcc_frame, size_t coeff_count)
{
    if (fifo == NULL || mfcc_frame == NULL || coeff_count > KEYWORD_MFCC_COEFFS) {
        return false;
    }

    for (size_t coeff = 0; coeff < coeff_count; ++coeff) {
        fifo->data[coeff * KEYWORD_MODEL_FRAMES + fifo->next_frame] = mfcc_frame[coeff];
    }

    fifo->next_frame = (fifo->next_frame + 1U) % KEYWORD_MODEL_FRAMES;
    if (fifo->frame_count < KEYWORD_MODEL_FRAMES) {
        ++fifo->frame_count;
    }

    return true;
}

bool feature_fifo_is_full(const feature_fifo_t *fifo)
{
    return fifo != NULL && fifo->frame_count == KEYWORD_MODEL_FRAMES;
}

size_t feature_fifo_frame_count(const feature_fifo_t *fifo)
{
    return fifo != NULL ? fifo->frame_count : 0U;
}

void feature_fifo_export_contiguous(const feature_fifo_t *fifo,
                                    float *output,
                                    size_t coeff_count,
                                    size_t frame_count)
{
    if (fifo == NULL || output == NULL) {
        return;
    }

    memset(output, 0, coeff_count * frame_count * sizeof(float));

    const size_t available_frames = fifo->frame_count < frame_count ? fifo->frame_count : frame_count;
    const size_t start = feature_fifo_is_full(fifo) ? fifo->next_frame : 0U;
    const size_t dst_offset = frame_count - available_frames;

    for (size_t coeff = 0; coeff < coeff_count; ++coeff) {
        for (size_t frame = 0; frame < available_frames; ++frame) {
            const size_t src_frame = (start + frame) % KEYWORD_MODEL_FRAMES;
            output[coeff * frame_count + dst_offset + frame] =
                fifo->data[coeff * KEYWORD_MODEL_FRAMES + src_frame];
        }
    }
}