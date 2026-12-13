#pragma once

#include "fl/log/log.h"

// Upstream represents FL_DBG as INFO; retain its distinct ESP log level.
#if FASTLED_HAS_DBG
#undef _FASTLED_DGB
#define _FASTLED_DGB(X) ::fl::detail::log_emit_auto( \
    static_cast<::fl::detail::log_kind>(3), \
    ::fl::fastled_file_offset(__FILE__), int(__LINE__), \
    ::fl::detail::log_seed() << X)
#endif
