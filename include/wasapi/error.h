#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Error Handling
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <cstdio>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <windows.h>
#include <audioclient.h>
#endif

namespace wasapi {

/**
 * @brief Typed WASAPI error codes.
 */
enum class ErrorCode {
    Success = 0,
    DeviceNotFound,
    DeviceInUse,
    DeviceDisconnected,       ///< Device unplugged or audio service stopped
    InvalidFormat,            ///< Format unsupported or negotiation failed
    InvalidParameter,         ///< Invalid configuration or argument
    InitializationFailed,     ///< Stream or endpoint initialization failed
    AllocationFailed,         ///< Out of memory
    NotInitialized,           ///< Operation requires initialized stream/service
    AlreadyInitialized,       ///< Stream already initialized or running
    Timeout,                  ///< Operation timed out
    BufferUnderrun,           ///< Playback buffer underrun
    BufferOverrun,            ///< Capture buffer overrun / discontinuity
    BufferSizeNotAligned,     ///< Exclusive-mode buffer duration alignment error
    ExclusiveModeNotAllowed,  ///< Exclusive mode disabled on endpoint
    RateAdjustmentUnsupported,///< IAudioClockAdjustment unavailable or out of range
    SessionExpired,           ///< Audio session terminated (e.g. exclusive takeover)
    CpuUsageExceeded,         ///< AUDCLNT_E_CPUUSAGE_EXCEEDED
    ComError,                 ///< Unmapped COM / Win32 HRESULT error
    UnknownError
};

/**
 * @brief Exception thrown when a WASAPI operation fails.
 */
class WasapiException : public std::runtime_error {
public:
    explicit WasapiException(ErrorCode code, const std::string& message)
        : std::runtime_error(message)
        , errorCode_(code)
    {}

#ifdef _WIN32
    explicit WasapiException(HRESULT hr, const std::string& context)
        : std::runtime_error(formatHresultMessage(hr, context))
        , errorCode_(hresultToErrorCode(hr))
        , hresult_(hr)
    {}

    /// Returns the raw HRESULT, or S_OK if not constructed from an HRESULT.
    [[nodiscard]] HRESULT hresult() const noexcept { return hresult_; }

    [[nodiscard]] static ErrorCode hresultToErrorCode(HRESULT hr) noexcept {
        if (hr == AUDCLNT_E_DEVICE_IN_USE)             return ErrorCode::DeviceInUse;
        if (hr == AUDCLNT_E_UNSUPPORTED_FORMAT)        return ErrorCode::InvalidFormat;
        if (hr == AUDCLNT_E_NOT_INITIALIZED)           return ErrorCode::NotInitialized;
        if (hr == AUDCLNT_E_ALREADY_INITIALIZED)       return ErrorCode::AlreadyInitialized;
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED ||
            hr == AUDCLNT_E_SERVICE_NOT_RUNNING ||
            hr == AUDCLNT_E_RESOURCES_INVALIDATED)     return ErrorCode::DeviceDisconnected;
        if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED)   return ErrorCode::BufferSizeNotAligned;
        if (hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED) return ErrorCode::ExclusiveModeNotAllowed;
        if (hr == AUDCLNT_E_CPUUSAGE_EXCEEDED)         return ErrorCode::CpuUsageExceeded;
        if (hr == AUDCLNT_E_BUFFER_ERROR ||
            hr == AUDCLNT_E_BUFFER_SIZE_ERROR ||
            hr == AUDCLNT_E_INVALID_SIZE ||
            hr == AUDCLNT_E_INVALID_DEVICE_PERIOD)     return ErrorCode::InvalidParameter;
        if (hr == AUDCLNT_E_OUT_OF_ORDER ||
            hr == AUDCLNT_E_ENDPOINT_CREATE_FAILED)    return ErrorCode::InitializationFailed;
        if (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return ErrorCode::DeviceNotFound;
        if (hr == E_OUTOFMEMORY)                       return ErrorCode::AllocationFailed;
        if (hr == E_INVALIDARG || hr == E_POINTER)     return ErrorCode::InvalidParameter;
        return ErrorCode::ComError;
    }
#endif

    [[nodiscard]] ErrorCode code() const noexcept { return errorCode_; }

private:
    ErrorCode errorCode_;
#ifdef _WIN32
    HRESULT   hresult_ = S_OK;

    [[nodiscard]] static std::string formatHresultMessage(HRESULT hr, const std::string& context) {
        char hexStr[16];
        std::snprintf(hexStr, sizeof(hexStr), "0x%08lX",
                      static_cast<unsigned long>(hr));

        std::string message = context + " failed with HRESULT: " + hexStr;

        if (hr == AUDCLNT_E_DEVICE_IN_USE)                  message += " (Device in use)";
        else if (hr == AUDCLNT_E_UNSUPPORTED_FORMAT)        message += " (Unsupported format)";
        else if (hr == AUDCLNT_E_NOT_INITIALIZED)           message += " (Not initialized)";
        else if (hr == AUDCLNT_E_ALREADY_INITIALIZED)       message += " (Already initialized)";
        else if (hr == AUDCLNT_E_DEVICE_INVALIDATED)        message += " (Device disconnected/invalidated)";
        else if (hr == AUDCLNT_E_SERVICE_NOT_RUNNING)       message += " (Audio service not running)";
        else if (hr == AUDCLNT_E_RESOURCES_INVALIDATED)     message += " (Audio resources invalidated)";
        else if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED)   message += " (Buffer size not aligned)";
        else if (hr == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED) message += " (Exclusive mode not allowed)";
        else if (hr == AUDCLNT_E_CPUUSAGE_EXCEEDED)         message += " (CPU usage exceeded)";
        else if (hr == AUDCLNT_E_INVALID_DEVICE_PERIOD)     message += " (Invalid device period)";
        else if (hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) message += " (Device not found)";
        else if (hr == E_OUTOFMEMORY)                       message += " (Out of memory)";
        else if (hr == E_INVALIDARG)                        message += " (Invalid argument)";

        return message;
    }
#endif
};

#ifdef _WIN32
/**
 * @brief Helper macro: check HRESULT and throw WasapiException on failure.
 */
#define WASAPI_CHECK_HR(hrExpr, context) \
    do { \
        const HRESULT wasapiCheckedHr = (hrExpr); \
        if (FAILED(wasapiCheckedHr)) { \
            throw ::wasapi::WasapiException(wasapiCheckedHr, (context)); \
        } \
    } while (0)
#endif

/// Returns the string name of an ErrorCode.
[[nodiscard]] inline constexpr const char* getErrorCodeName(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Success:                   return "Success";
        case ErrorCode::DeviceNotFound:            return "DeviceNotFound";
        case ErrorCode::DeviceInUse:               return "DeviceInUse";
        case ErrorCode::DeviceDisconnected:        return "DeviceDisconnected";
        case ErrorCode::InvalidFormat:             return "InvalidFormat";
        case ErrorCode::InvalidParameter:          return "InvalidParameter";
        case ErrorCode::InitializationFailed:      return "InitializationFailed";
        case ErrorCode::AllocationFailed:          return "AllocationFailed";
        case ErrorCode::NotInitialized:            return "NotInitialized";
        case ErrorCode::AlreadyInitialized:        return "AlreadyInitialized";
        case ErrorCode::Timeout:                   return "Timeout";
        case ErrorCode::BufferUnderrun:            return "BufferUnderrun";
        case ErrorCode::BufferOverrun:             return "BufferOverrun";
        case ErrorCode::BufferSizeNotAligned:      return "BufferSizeNotAligned";
        case ErrorCode::ExclusiveModeNotAllowed:   return "ExclusiveModeNotAllowed";
        case ErrorCode::RateAdjustmentUnsupported: return "RateAdjustmentUnsupported";
        case ErrorCode::SessionExpired:            return "SessionExpired";
        case ErrorCode::CpuUsageExceeded:          return "CpuUsageExceeded";
        case ErrorCode::ComError:                  return "ComError";
        case ErrorCode::UnknownError:              return "UnknownError";
        default:                                   return "Unknown";
    }
}

} // namespace wasapi
