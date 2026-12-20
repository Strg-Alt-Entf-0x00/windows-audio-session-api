#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Core Type Definitions
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace wasapi {

/**
 * @brief Audio device type.
 *
 * - Playback: Speaker/headphone output (render endpoint)
 * - Capture:  Microphone/line-in input (capture endpoint)
 * - Loopback: System audio capture from a render endpoint ("What You Hear")
 */
enum class DeviceType {
    Playback,
    Capture,
    Loopback
};

/**
 * @brief Windows endpoint role for default device selection.
 */
enum class DeviceRole {
    Console,        ///< Games, system notifications, voice commands (eConsole)
    Multimedia,     ///< Music, movies, narration (eMultimedia)
    Communications  ///< Voice communications / VoIP (eCommunications)
};

/**
 * @brief Windows audio endpoint state.
 */
enum class DeviceState {
    Active,         ///< Enabled and present (DEVICE_STATE_ACTIVE)
    Disabled,       ///< Disabled in Windows Sound settings (DEVICE_STATE_DISABLED)
    NotPresent,     ///< Endpoint driver not present (DEVICE_STATE_NOTPRESENT)
    Unplugged       ///< Jack unplugged (DEVICE_STATE_UNPLUGGED)
};

/**
 * @brief Audio sharing mode.
 *
 * - Shared:    Shared with the Windows Audio Engine (supports IAudioClient3
 *              low-latency periods and optional Windows format conversion).
 * - Exclusive: Direct hardware access bypassing the Windows mixer (lowest
 *              latency; requires a hardware-supported format).
 */
enum class ShareMode {
    Shared,
    Exclusive
};

/**
 * @brief Audio sample format (native little-endian on Windows).
 */
enum class AudioFormat {
    Float32,     ///< 32-bit IEEE 754 floating point [-1.0, 1.0]
    Int16,       ///< 16-bit signed integer PCM
    Int24,       ///< 24-bit signed integer PCM left-justified in 32-bit container (S24_32LE)
    Int24Packed, ///< 24-bit signed integer PCM packed in 3 bytes (S24_3LE)
    Int32        ///< 32-bit signed integer PCM
};

/**
 * @brief Predefined latency targets (milliseconds).
 */
enum class LatencyMode : uint32_t {
    UltraLow = 3,   ///< 3ms  - Low-latency Shared (IAudioClient3) or Exclusive mode
    Low      = 10,  ///< 10ms - Recommended default for real-time audio
    Normal   = 20,  ///< 20ms - Balanced latency for voice/ASR
    Buffered = 50,  ///< 50ms - Non-latency-critical playback/capture
    Relaxed  = 100  ///< 100ms - Background capture; lowest CPU overhead
};

[[nodiscard]] inline constexpr uint32_t toMs(LatencyMode mode) noexcept {
    return static_cast<uint32_t>(mode);
}

// ---------------------------------------------------------------------------
// Standard Windows speaker channel masks (matches ksmedia.h SPEAKER_*)
// ---------------------------------------------------------------------------

namespace ChannelMask {
inline constexpr uint32_t FrontLeft           = 0x00000001U;
inline constexpr uint32_t FrontRight          = 0x00000002U;
inline constexpr uint32_t FrontCenter         = 0x00000004U;
inline constexpr uint32_t LowFrequency        = 0x00000008U;
inline constexpr uint32_t BackLeft            = 0x00000010U;
inline constexpr uint32_t BackRight           = 0x00000020U;
inline constexpr uint32_t FrontLeftOfCenter   = 0x00000040U;
inline constexpr uint32_t FrontRightOfCenter  = 0x00000080U;
inline constexpr uint32_t BackCenter          = 0x00000100U;
inline constexpr uint32_t SideLeft            = 0x00000200U;
inline constexpr uint32_t SideRight           = 0x00000400U;

inline constexpr uint32_t Mono   = FrontCenter;
inline constexpr uint32_t Stereo = FrontLeft | FrontRight;
inline constexpr uint32_t Quad   = FrontLeft | FrontRight | BackLeft | BackRight;
inline constexpr uint32_t Surround51 =
    FrontLeft | FrontRight | FrontCenter | LowFrequency | BackLeft | BackRight;
inline constexpr uint32_t Surround71 =
    FrontLeft | FrontRight | FrontCenter | LowFrequency |
    BackLeft | BackRight | SideLeft | SideRight;
} // namespace ChannelMask

// ---------------------------------------------------------------------------
// Format helpers
// ---------------------------------------------------------------------------

/// Minimum and maximum supported sample rates in Hz.
inline constexpr uint32_t kMinSampleRateHz = 8000;
inline constexpr uint32_t kMaxSampleRateHz = 384000;
inline constexpr uint16_t kMinChannelCount = 1;
inline constexpr uint16_t kMaxChannelCount = 32;

/// Returns true if the AudioFormat enum value is valid.
[[nodiscard]] inline constexpr bool isValidAudioFormat(AudioFormat format) noexcept {
    switch (format) {
        case AudioFormat::Float32:
        case AudioFormat::Int16:
        case AudioFormat::Int24:
        case AudioFormat::Int24Packed:
        case AudioFormat::Int32:
            return true;
        default:
            return false;
    }
}

/// Returns true if the format represents IEEE floating-point samples.
[[nodiscard]] inline constexpr bool isFloatFormat(AudioFormat format) noexcept {
    return format == AudioFormat::Float32;
}

/// Returns the container size of one sample in bytes.
[[nodiscard]] inline constexpr uint32_t getFormatSizeBytes(AudioFormat format) noexcept {
    switch (format) {
        case AudioFormat::Float32:     return 4;
        case AudioFormat::Int16:       return 2;
        case AudioFormat::Int24:       return 4; // 24-bit in 32-bit container
        case AudioFormat::Int24Packed: return 3; // 24-bit packed 3-byte sample
        case AudioFormat::Int32:       return 4;
        default:                       return 0;
    }
}

/// Returns the number of valid significant bits per sample.
[[nodiscard]] inline constexpr uint16_t getFormatValidBits(AudioFormat format) noexcept {
    switch (format) {
        case AudioFormat::Float32:     return 32;
        case AudioFormat::Int16:       return 16;
        case AudioFormat::Int24:       return 24;
        case AudioFormat::Int24Packed: return 24;
        case AudioFormat::Int32:       return 32;
        default:                       return 0;
    }
}

/// Returns the container bit depth per sample.
[[nodiscard]] inline constexpr uint16_t getFormatContainerBits(AudioFormat format) noexcept {
    return static_cast<uint16_t>(getFormatSizeBytes(format) * 8U);
}

/// Returns a human-readable name for the given format.
[[nodiscard]] inline constexpr const char* getFormatName(AudioFormat format) noexcept {
    switch (format) {
        case AudioFormat::Float32:     return "Float32";
        case AudioFormat::Int16:       return "Int16";
        case AudioFormat::Int24:       return "Int24";
        case AudioFormat::Int24Packed: return "Int24Packed";
        case AudioFormat::Int32:       return "Int32";
        default:                       return "Unknown";
    }
}

/// Returns the standard Windows speaker channel mask for a channel count (1..32).
[[nodiscard]] inline constexpr uint32_t defaultChannelMask(uint16_t channelCount) noexcept {
    switch (channelCount) {
        case 0: return 0U;
        case 1: return ChannelMask::Mono;
        case 2: return ChannelMask::Stereo;
        case 3: return ChannelMask::FrontLeft | ChannelMask::FrontRight | ChannelMask::LowFrequency;
        case 4: return ChannelMask::Quad;
        case 5: return ChannelMask::Quad | ChannelMask::LowFrequency;
        case 6: return ChannelMask::Surround51;
        case 7: return ChannelMask::Surround51 | ChannelMask::BackCenter;
        case 8: return ChannelMask::Surround71;
        default:
            if (channelCount >= 32) {
                return 0xFFFFFFFFU;
            }
            return (1U << channelCount) - 1U;
    }
}

// ---------------------------------------------------------------------------
// Complete Audio Stream Format & Negotiation Policy
// ---------------------------------------------------------------------------

/**
 * @brief Fully specified audio stream format descriptor.
 */
struct AudioStreamFormat {
    uint32_t    sampleRateHz = 48000;
    uint16_t    channelCount = 2;
    AudioFormat format       = AudioFormat::Float32;
    uint32_t    channelMask  = ChannelMask::Stereo; ///< 0 resolves to defaultChannelMask(channelCount)

    [[nodiscard]] constexpr uint32_t effectiveChannelMask() const noexcept {
        return channelMask != 0U ? channelMask : defaultChannelMask(channelCount);
    }

    [[nodiscard]] constexpr uint16_t validBitsPerSample() const noexcept {
        return getFormatValidBits(format);
    }

    [[nodiscard]] constexpr uint16_t containerBitsPerSample() const noexcept {
        return getFormatContainerBits(format);
    }

    [[nodiscard]] constexpr uint32_t bytesPerFrame() const noexcept {
        return getFormatSizeBytes(format) * channelCount;
    }

    [[nodiscard]] constexpr uint64_t bytesPerSecond() const noexcept {
        return static_cast<uint64_t>(sampleRateHz) * bytesPerFrame();
    }

    [[nodiscard]] constexpr bool isValid() const noexcept {
        if (sampleRateHz < kMinSampleRateHz || sampleRateHz > kMaxSampleRateHz) {
            return false;
        }
        if (channelCount < kMinChannelCount || channelCount > kMaxChannelCount) {
            return false;
        }
        if (!isValidAudioFormat(format)) {
            return false;
        }
        if (channelMask != 0U && std::popcount(channelMask) != channelCount) {
            return false;
        }
        return true;
    }

    [[nodiscard]] constexpr bool operator==(const AudioStreamFormat& other) const noexcept {
        return sampleRateHz == other.sampleRateHz &&
               channelCount == other.channelCount &&
               format == other.format &&
               effectiveChannelMask() == other.effectiveChannelMask();
    }
};

/**
 * @brief Explains how format negotiation selected the active stream format.
 */
enum class FormatMatchKind {
    Exact,               ///< Endpoint natively supports the exact requested format
    ClosestMatch,        ///< Selected WASAPI's IsFormatSupported closest match
    PreferredFallback,   ///< Selected a format from the policy's fallback priority list
    WindowsAutoConvert,  ///< Shared mode: Windows Audio Engine converts client format to mix format
    MixFormatFallback    ///< Selected the endpoint's native default mix format
};

/**
 * @brief Application-defined priorities and constraints for audio format negotiation.
 *
 * Format negotiation and sample-rate conversion are kept architecturally separate:
 * set allowSharedAutoConvert = false to prevent Windows from inserting its own
 * resampler when an external DSP/resampling module owns sample-rate conversion.
 */
struct FormatNegotiationPolicy {
    /// Ordered list of complete preferred formats tried before automatic fallbacks.
    std::vector<AudioStreamFormat> preferredStreamFormats;

    /// Sample format priority order when sample format fallback is permitted.
    std::vector<AudioFormat> preferredFormats = {
        AudioFormat::Float32,
        AudioFormat::Int32,
        AudioFormat::Int24,
        AudioFormat::Int24Packed,
        AudioFormat::Int16
    };

    /// Sample rate fallback priority order (empty = use standard rates + mix rate when enabled).
    std::vector<uint32_t> preferredSampleRates;

    bool allowSampleFormatFallback = true;  ///< Allow negotiating another bit-depth / PCM vs Float
    bool allowSampleRateFallback   = false; ///< Allow falling back to another sample rate
    bool allowChannelCountFallback = false; ///< Allow falling back to endpoint channel count
    bool allowChannelMaskFallback  = true;  ///< Allow adapting speaker channel mask
    bool allowSharedAutoConvert    = true;  ///< Shared mode: allow Windows AUTOCONVERTPCM
    bool useClosestMatch           = true;  ///< Evaluate WASAPI IsFormatSupported closestMatch
    bool fallbackToMixFormat       = true;  ///< Fall back to endpoint mix format if policy permits

    /// Strict preset: fail rather than silently changing rate, channels, or format.
    [[nodiscard]] static FormatNegotiationPolicy strict(bool allowSharedAutoConvert = false) {
        FormatNegotiationPolicy policy;
        policy.allowSampleFormatFallback = false;
        policy.allowSampleRateFallback   = false;
        policy.allowChannelCountFallback = false;
        policy.allowChannelMaskFallback  = false;
        policy.allowSharedAutoConvert    = allowSharedAutoConvert;
        policy.useClosestMatch           = false;
        policy.fallbackToMixFormat       = false;
        return policy;
    }

    /// Flexible preset: prefers exact match, falls back gracefully across format/rate/channels.
    [[nodiscard]] static FormatNegotiationPolicy flexible(bool allowSharedAutoConvert = true) {
        FormatNegotiationPolicy policy;
        policy.allowSampleFormatFallback = true;
        policy.allowSampleRateFallback   = true;
        policy.allowChannelCountFallback = true;
        policy.allowChannelMaskFallback  = true;
        policy.allowSharedAutoConvert    = allowSharedAutoConvert;
        policy.useClosestMatch           = true;
        policy.fallbackToMixFormat       = true;
        return policy;
    }

    [[nodiscard]] bool isValid() const noexcept {
        for (const auto& fmt : preferredStreamFormats) {
            if (!fmt.isValid()) return false;
        }
        for (AudioFormat fmt : preferredFormats) {
            if (!isValidAudioFormat(fmt)) return false;
        }
        for (uint32_t rate : preferredSampleRates) {
            if (rate < kMinSampleRateHz || rate > kMaxSampleRateHz) return false;
        }
        return true;
    }
};

/**
 * @brief Complete, transparent report of the negotiated audio format.
 *
 * The library never alters the format silently: every difference between
 * requested and active stream format is explicitly reported here.
 */
struct NegotiatedFormat {
    AudioStreamFormat requested{};
    AudioStreamFormat stream{};    ///< Active client stream format initialized on IAudioClient
    AudioStreamFormat mixFormat{}; ///< Endpoint native mix format (from GetMixFormat)
    ShareMode         shareMode = ShareMode::Shared;
    FormatMatchKind   matchKind = FormatMatchKind::Exact;

    bool exactMatch                 = false; ///< stream == requested
    bool usesWindowsAutoConvert     = false; ///< Shared-mode AUTOCONVERTPCM active
    bool usesSampleFormatConversion = false; ///< Library converts callback Float32 <-> integer PCM
    bool sampleRateChanged          = false; ///< stream.sampleRateHz != requested.sampleRateHz
    bool channelCountChanged        = false; ///< stream.channelCount != requested.channelCount
    bool channelMaskChanged         = false; ///< stream.effectiveChannelMask() != requested.effectiveChannelMask()
    bool sampleFormatChanged        = false; ///< stream.format != requested.format
};

// ---------------------------------------------------------------------------
// Timing, Clock, Latency, and Stream Diagnostics
// ---------------------------------------------------------------------------

/**
 * @brief Atomic audio stream position snapshot from IAudioClock / IAudioClock2.
 */
struct AudioPosition {
    uint64_t frames           = 0;   ///< Frames played/captured since stream start (at stream sample rate)
    uint64_t devicePosition   = 0;   ///< Raw IAudioClock position ticks
    uint64_t clockFrequency   = 0;   ///< Raw IAudioClock ticks per second
    uint64_t qpcPosition100ns = 0;   ///< Performance counter timestamp in 100-nanosecond units
    double   seconds          = 0.0; ///< Elapsed stream time in seconds
};

/**
 * @brief Per-callback real-time metadata passed to AudioCallback.
 *
 * Plain POD structure — zero allocations on the real-time audio thread.
 */
struct AudioCallbackInfo {
    uint32_t sampleRateHz         = 0;
    uint16_t channelCount         = 0;
    uint64_t devicePositionFrames = 0; ///< Hardware device position (capture) or stream frame cursor (playback)
    uint64_t qpcTimestamp100ns    = 0; ///< Hardware QPC timestamp in 100-ns units (0 if unavailable)
    uint64_t callbackSequence     = 0; ///< Monotonically increasing callback invocation counter
    bool     silent               = false; ///< AUDCLNT_BUFFERFLAGS_SILENT
    bool     discontinuity        = false; ///< AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY
    bool     timestampError       = false; ///< AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR
};

/**
 * @brief Detailed WASAPI latency measurements for a stream.
 */
struct LatencyInfo {
    double   streamLatencyMs         = 0.0; ///< From IAudioClient::GetStreamLatency()
    double   devicePeriodMs          = 0.0; ///< Active engine or device period in ms
    double   bufferDurationMs        = 0.0; ///< Actual endpoint buffer length in ms
    double   currentPaddingMs        = 0.0; ///< Currently queued frames in ms
    double   estimatedTotalLatencyMs = 0.0; ///< Best mode-aware total one-way latency estimate
    uint32_t bufferFrames            = 0;   ///< Actual endpoint buffer capacity in frames
    uint32_t currentPaddingFrames    = 0;   ///< Current padding in frames
    uint32_t enginePeriodFrames      = 0;   ///< Active engine period in frames
    uint32_t sampleRateHz            = 0;   ///< Active stream sample rate
};

/**
 * @brief Real-time stream health & performance statistics (lock-free snapshot).
 */
struct StreamStatistics {
    uint64_t totalFramesProcessed  = 0;
    uint64_t callbackCount         = 0;
    uint32_t underrunCount         = 0;   ///< Playback underruns / wait timeouts
    uint32_t overrunCount          = 0;   ///< Capture discontinuities / dropped packets
    uint32_t timestampErrorCount   = 0;   ///< QPC timestamp errors reported by WASAPI
    uint32_t silentPacketCount     = 0;   ///< Capture packets flagged SILENT
    double   lastCallbackDurationUs = 0.0; ///< Most recent RT callback execution time (microseconds)
    double   maxCallbackDurationUs  = 0.0; ///< Peak RT callback execution time (microseconds)
    double   cpuLoadPercent         = 0.0; ///< Callback duration relative to engine period (%)
};

/**
 * @brief Endpoint hardware/engine capabilities queried prior to opening a stream.
 */
struct DeviceCapabilities {
    AudioStreamFormat mixFormat{};
    uint32_t defaultPeriod100ns            = 0;
    uint32_t minimumPeriod100ns            = 0;
    uint32_t sharedDefaultPeriodFrames     = 0;
    uint32_t sharedFundamentalPeriodFrames = 0;
    uint32_t sharedMinPeriodFrames         = 0;
    uint32_t sharedMaxPeriodFrames         = 0;
    bool     supportsLowLatencyShared      = false;
};

// ---------------------------------------------------------------------------
// Session & Device Events
// ---------------------------------------------------------------------------

/**
 * @brief Reason a WASAPI audio session was disconnected.
 */
enum class DisconnectReason {
    None,
    DeviceRemoval,
    ServerShutdown,
    FormatChanged,
    SessionLogoff,
    SessionDisconnected,
    ExclusiveModeOverride,
    StreamError
};

/**
 * @brief Audio session lifecycle events.
 */
enum class SessionEvent {
    Disconnected,      ///< Device unplugged, exclusive takeover, or session ended
    FormatChanged,     ///< Windows mix format changed (shared mode)
    VolumeChanged,     ///< Session volume or mute state changed externally
    DeviceInvalidated  ///< RT stream observed AUDCLNT_E_DEVICE_INVALIDATED / service stop
};

/**
 * @brief Detailed payload for session lifecycle events.
 */
struct SessionEventInfo {
    SessionEvent     event  = SessionEvent::Disconnected;
    DisconnectReason reason = DisconnectReason::None;
};

/// Callback for session lifecycle events (invoked on COM notification or RT exit path).
/// Thread-Safety: Must be thread-safe and non-blocking.
using SessionEventCallback = std::function<void(const SessionEventInfo& info)>;

/**
 * @brief Audio endpoint metadata.
 */
struct DeviceInfo {
    std::wstring id;                                ///< Resolved unique IMMDevice endpoint ID
    std::wstring name;                              ///< Friendly name (e.g. "Speakers (Realtek HD Audio)")
    bool         isDefault = false;                 ///< True if default endpoint for its role/type
    DeviceType   type      = DeviceType::Playback;  ///< Device type (Playback / Capture / Loopback)
    DeviceRole   role      = DeviceRole::Console;   ///< Associated Windows device role
    DeviceState  state     = DeviceState::Active;   ///< Current Windows endpoint state
};

/**
 * @brief Complete configuration for Device::create().
 */
struct DeviceConfig {
    std::wstring            deviceId               = L"default";
    DeviceRole              deviceRole             = DeviceRole::Console;
    DeviceType              deviceType             = DeviceType::Playback;
    ShareMode               shareMode              = ShareMode::Shared;
    uint32_t                sampleRateHz           = 48000;
    uint16_t                channelCount           = 2;
    AudioFormat             format                 = AudioFormat::Float32;
    uint32_t                channelMask            = 0; ///< 0 = automatic standard mask for channelCount
    uint32_t                bufferSizeMs           = toMs(LatencyMode::Low);
    uint32_t                bufferSizeFrames       = 0; ///< If > 0, overrides bufferSizeMs
    bool                    enableLowLatencyShared = true;  ///< Use IAudioClient3::InitializeSharedAudioStream when eligible
    bool                    enableRateAdjust       = false; ///< Enable AUDCLNT_STREAMFLAGS_RATEADJUST (Shared Playback only)
    FormatNegotiationPolicy formatPolicy{};

    /// Returns the requested AudioStreamFormat view of this configuration.
    [[nodiscard]] AudioStreamFormat requestedFormat() const noexcept {
        return AudioStreamFormat{
            sampleRateHz,
            channelCount,
            format,
            channelMask != 0U ? channelMask : defaultChannelMask(channelCount)
        };
    }

    /// Validates all configuration parameters and WASAPI mode invariants.
    [[nodiscard]] bool isValid() const noexcept {
        const bool validDeviceType =
            deviceType == DeviceType::Playback ||
            deviceType == DeviceType::Capture ||
            deviceType == DeviceType::Loopback;
        const bool validDeviceRole =
            deviceRole == DeviceRole::Console ||
            deviceRole == DeviceRole::Multimedia ||
            deviceRole == DeviceRole::Communications;
        const bool validShareMode =
            shareMode == ShareMode::Shared ||
            shareMode == ShareMode::Exclusive;

        if (!validDeviceType || !validDeviceRole || !validShareMode) {
            return false;
        }
        if (deviceId.empty()) {
            return false;
        }
        if (!requestedFormat().isValid()) {
            return false;
        }
        if (bufferSizeFrames == 0) {
            if (bufferSizeMs < 1 || bufferSizeMs > 1000) {
                return false;
            }
        } else {
            if (bufferSizeFrames > sampleRateHz * 2U) {
                return false;
            }
        }
        // Windows WASAPI does not allow Exclusive mode for Loopback capture.
        if (deviceType == DeviceType::Loopback && shareMode == ShareMode::Exclusive) {
            return false;
        }
        // Windows WASAPI AUDCLNT_STREAMFLAGS_RATEADJUST is valid for Shared Playback only.
        if (enableRateAdjust &&
            (shareMode != ShareMode::Shared || deviceType != DeviceType::Playback)) {
            return false;
        }
        return formatPolicy.isValid();
    }
};

/**
 * @brief Real-time audio callback function type.
 *
 * Interleaved Float32 samples are always presented to the callback regardless
 * of the negotiated stream's PCM format. Sample count = frameCount * info.channelCount.
 *
 * CRITICAL (Real-Time Audio Thread):
 *   - No heap allocation
 *   - No blocking locks, I/O, or sleep
 *   - No exceptions
 */
using AudioCallback = std::function<void(float* buffer, uint32_t frameCount, const AudioCallbackInfo& info)>;

} // namespace wasapi
