#include "model_inference.h"

#include <math.h>
#include <string>
#include <vector>

#include "dl_model_base.hpp"
#include "dl_tensor_base.hpp"
#include "esp_log.h"
#include "fbs_loader.hpp"
#include "keyword_config.h"

extern const uint8_t keyword_detector_espdl[] asm("_binary_keyword_detector_espdl_start");
extern const uint8_t _binary_keyword_detector_espdl_end[];

static const char *TAG = "model";

static dl::Model *s_model = nullptr;
static dl::TensorBase *s_input_tensor = nullptr;
static dl::TensorBase *s_output_tensor = nullptr;
static bool s_initialized = false;
static bool s_shape_logged = false;
static float s_float_input[KEYWORD_MFCC_COEFFS * KEYWORD_MODEL_FRAMES];
static int8_t s_quantized_input[KEYWORD_MFCC_COEFFS * KEYWORD_MODEL_FRAMES];
static float s_last_scores[KEYWORD_MODEL_OUTPUTS] = {0.0f};

static size_t tensor_element_count(const std::vector<int> &shape)
{
    size_t count = 1;
    for (int dim : shape) {
        if (dim <= 0) {
            return 0;
        }
        count *= (size_t)dim;
    }
    return count;
}

static int8_t quantize_with_exponent(float value, int exponent)
{
    const float scale = ldexpf(1.0f, exponent);
    const float scaled = value / scale;
    int quantized = (int)lroundf(scaled);
    if (quantized > 127) {
        quantized = 127;
    } else if (quantized < -128) {
        quantized = -128;
    }
    return (int8_t)quantized;
}

static float sigmoidf_stable(float value)
{
    if (value >= 0.0f) {
        const float exp_neg = expf(-value);
        return 1.0f / (1.0f + exp_neg);
    }

    const float exp_pos = expf(value);
    return exp_pos / (1.0f + exp_pos);
}

static bool dequantize_output_values(dl::TensorBase *tensor, float *scores_out, size_t score_count)
{
    if (tensor == nullptr || scores_out == nullptr || score_count == 0U) {
        return false;
    }

    const float scale = ldexpf(1.0f, tensor->get_exponent());

    switch (tensor->get_dtype()) {
        case dl::DATA_TYPE_INT8: {
            const int8_t *data = tensor->get_element_ptr<int8_t>();
            for (size_t index = 0; index < score_count; ++index) {
                scores_out[index] = (float)data[index] * scale;
            }
            return true;
        }
        case dl::DATA_TYPE_INT16: {
            const int16_t *data = tensor->get_element_ptr<int16_t>();
            for (size_t index = 0; index < score_count; ++index) {
                scores_out[index] = (float)data[index] * scale;
            }
            return true;
        }
        case dl::DATA_TYPE_INT32: {
            const int32_t *data = tensor->get_element_ptr<int32_t>();
            for (size_t index = 0; index < score_count; ++index) {
                scores_out[index] = (float)data[index] * scale;
            }
            return true;
        }
        case dl::DATA_TYPE_FLOAT: {
            const float *data = tensor->get_element_ptr<float>();
            for (size_t index = 0; index < score_count; ++index) {
                scores_out[index] = data[index];
            }
            return true;
        }
        default:
            ESP_LOGW(TAG, "unsupported output dtype: %s", tensor->get_dtype_string());
            return false;
    }
}

bool model_inference_init(void)
{
    if (s_initialized) {
        return s_model != nullptr;
    }

    const size_t model_size = model_inference_model_size_bytes();
    if (model_size == 0U) {
        ESP_LOGE(TAG, "embedded model not found");
        return false;
    }

    s_model = new dl::Model((const char *)keyword_detector_espdl,
                            fbs::MODEL_LOCATION_IN_FLASH_RODATA,
                            0,
                            dl::MEMORY_MANAGER_GREEDY,
                            nullptr,
                            false);
    if (s_model == nullptr) {
        ESP_LOGE(TAG, "failed to create model instance");
        return false;
    }

    if (s_model->get_inputs().empty() || s_model->get_outputs().empty()) {
        ESP_LOGE(TAG, "model inputs/outputs missing");
        delete s_model;
        s_model = nullptr;
        return false;
    }

    s_input_tensor = s_model->get_inputs().begin()->second;
    s_output_tensor = s_model->get_outputs().begin()->second;
    s_initialized = true;

    ESP_LOGI(TAG, "model ready: %u bytes", (unsigned)model_size);
    ESP_LOGI(TAG,
             "input shape=%s dtype=%s exp=%d",
             dl::vector_to_string(s_input_tensor->get_shape()).c_str(),
             s_input_tensor->get_dtype_string(),
             s_input_tensor->get_exponent());
    ESP_LOGI(TAG,
             "output shape=%s dtype=%s exp=%d",
             dl::vector_to_string(s_output_tensor->get_shape()).c_str(),
             s_output_tensor->get_dtype_string(),
             s_output_tensor->get_exponent());
    return true;
}

bool model_inference_has_model(void)
{
    return model_inference_model_size_bytes() > 0U;
}

size_t model_inference_model_size_bytes(void)
{
    return (size_t)(_binary_keyword_detector_espdl_end - keyword_detector_espdl);
}

bool model_inference_run(const feature_fifo_t *fifo, float *scores_out, size_t score_count)
{
    if (!s_initialized || fifo == nullptr || !feature_fifo_is_full(fifo)) {
        return false;
    }

    feature_fifo_export_contiguous(fifo,
                                   s_float_input,
                                   KEYWORD_MFCC_COEFFS,
                                   KEYWORD_MODEL_FRAMES);

    const size_t input_count = KEYWORD_MFCC_COEFFS * KEYWORD_MODEL_FRAMES;
    if (s_input_tensor->get_dtype() != dl::DATA_TYPE_INT8) {
        ESP_LOGE(TAG, "unexpected input dtype: %s", s_input_tensor->get_dtype_string());
        return false;
    }

    int8_t *input_ptr = s_input_tensor->get_element_ptr<int8_t>();
    const int exponent = s_input_tensor->get_exponent();
    for (size_t index = 0; index < input_count; ++index) {
        s_quantized_input[index] = quantize_with_exponent(s_float_input[index], exponent);
        input_ptr[index] = s_quantized_input[index];
    }

    s_model->run();

    const size_t output_count = tensor_element_count(s_output_tensor->get_shape());
    if (output_count < KEYWORD_MODEL_OUTPUTS) {
        ESP_LOGE(TAG,
                 "unexpected output element count: %u, expected at least %u",
                 (unsigned)output_count,
                 (unsigned)KEYWORD_MODEL_OUTPUTS);
        return false;
    }

    if (!s_shape_logged) {
        s_shape_logged = true;
        ESP_LOGI(TAG,
                 "using first %u output elements from shape=%s (%u elements)",
                 (unsigned)KEYWORD_MODEL_OUTPUTS,
                 dl::vector_to_string(s_output_tensor->get_shape()).c_str(),
                 (unsigned)output_count);
    }

    if (!dequantize_output_values(s_output_tensor, s_last_scores, KEYWORD_MODEL_OUTPUTS)) {
        return false;
    }

    for (size_t index = 0; index < KEYWORD_MODEL_OUTPUTS; ++index) {
        s_last_scores[index] = sigmoidf_stable(s_last_scores[index]);
    }

    if (scores_out != nullptr) {
        const size_t copy_count = score_count < KEYWORD_MODEL_OUTPUTS ? score_count : KEYWORD_MODEL_OUTPUTS;
        for (size_t index = 0; index < copy_count; ++index) {
            scores_out[index] = s_last_scores[index];
        }
    }
    return true;
}

const float *model_inference_last_scores(void)
{
    return s_last_scores;
}

const int8_t *model_inference_last_input(void)
{
    return s_quantized_input;
}