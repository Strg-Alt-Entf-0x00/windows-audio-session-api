#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Optional Logger Adapter: core_logger::Logger integration
 *
 * Bridges wasapi internal logging to core-logger
 * (logger library).
 *
 * Usage (once at application startup):
 *
 *   // In your main.cpp or application init:
 *   #include <wasapi/logger_adapter.h>    // Declares connectCoreLogger()
 *
 *   // After core_logger::Logger is initialized:
 *   wasapi::connectCoreLogger();
 *
 * After this call, all wasapi messages appear in core-logger output
 * tagged with "[wasapi]" prefix.
 *
 * Thread-Safety: Call connectCoreLogger() once from the main thread
 * before creating any wasapi objects.
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <core_logger/logger.hpp>
#include <wasapi/logger.h>

namespace wasapi {

/// Wire WASAPI logging to core-logger.
///
/// Initialize core_logger::Logger before calling this function.
///
/// After this call, all WASAPI messages are routed to core-logger
/// with the "[wasapi] " prefix.
inline void connectCoreLogger() noexcept {
    setLogCallback([](LogLevel level, const char* msg) noexcept {
        try {
            switch (level) {
                case LogLevel::Debug:
                    CORE_LOGGER_DEBUGF("[wasapi] %s", msg);
                    break;
                case LogLevel::Info:
                    CORE_LOGGER_INFOF("[wasapi] %s", msg);
                    break;
                case LogLevel::Warning:
                    CORE_LOGGER_WARNINGF("[wasapi] %s", msg);
                    break;
                case LogLevel::Error:
                    CORE_LOGGER_ERRORF("[wasapi] %s", msg);
                    break;
            }
        } catch (...) {}
    });
}

} // namespace wasapi
