#include "platforms/new.h"
#include "fl/system/arduino.h"
#include "fl/log/log.h"
#include "fl/stl/cstdio.h"
#include "esp_log.h"
#include "sdkconfig.h"

// Keep upstream support functions, but replace its serial log emitters.
#define log_emit fastled_original_log_emit
#define log_emit_literal fastled_original_log_emit_literal
#include "fl/log/log.cpp.hpp"
#undef log_emit
#undef log_emit_literal

#include "fl/log/async_log_queue.cpp.hpp"
#include "fl/log/async_logger.cpp.hpp"

namespace fl {
namespace detail {

static void emit_esp_log(log_kind kind, const char *file, int line, const char *message)
{
    if (getLogLevel() == static_cast<u8>(LogLevel::FL_LOG_LEVEL_NONE)) {
        return;
    }

    switch (kind) {
    case log_kind::ERROR:
        ESP_LOGE("FastLED", "%s(%d): %s", file, line, message);
        break;
    case log_kind::WARN:
        ESP_LOGW("FastLED", "%s(%d): %s", file, line, message);
        break;
    case log_kind::INFO:
        ESP_LOGI("FastLED", "%s(%d): %s", file, line, message);
        break;
    default:
        ESP_LOGD("FastLED", "%s(%d): %s", file, line, message);
        break;
    }
}

void log_emit(log_kind kind, const char *file, int line, fl::sstream &body) FL_NO_EXCEPT
{
    emit_esp_log(kind, file, line, body.c_str());
}

void log_emit_literal(log_kind kind, const char *file, int line, const char *body) FL_NO_EXCEPT
{
    emit_esp_log(kind, file, line, body);
}

} // namespace detail
} // namespace fl
