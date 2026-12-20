#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Main Audio Device Interface
 *
 * Features:
 * - IAudioClient3 low-latency shared mode (InitializeSharedAudioStream)
 * - Exclusive mode with hardware buffer alignment handling
 * - Event-driven real-time audio thread with COM & MMCSS Pro Audio priority
 * - Full Audio Format Negotiation (Shared & Exclusive) with zero silent changes
 * - Zero-allocation, lock-free real-time audio callback path
 * - Per-callback hardware QPC timestamps & discontinuity flags
 * - Accurate latency measurement (IAudioClient::GetStreamLatency / periods)
 * - Underrun / overrun / callback CPU load diagnostics
 * - Stream position (IAudioClock) & dynamic rate adjustment (IAudioClockAdjustment)
 * - Session lifecycle events (IAudioSessionEvents) & clean device recovery
 * - Per-session volume, per-channel volume, and endpoint peak metering
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "error.h"
#include "types.h"
#include <memory>

namespace wasapi {

/**
 * @brief Native Windows WASAPI audio device (playback, capture, or loopback).
 *
 * Lifecycle:
 *   1. Device::create(config)     - Acquire endpoint, negotiate format, init stream
 *   2. setCallback(callback)      - Register real-time audio callback
 *   3. setSessionEventCallback()  - Optionally handle disconnects / format changes
 *   4. start()                    - Prime buffer and start real-time audio thread
 *   5. stop()                     - Stop audio thread and WASAPI stream
 *
 * Threading:
 *   - Create, control, and destroy the Device on one application-owned thread.
 *   - AudioCallback runs on the MMCSS real-time audio thread.
 *   - SessionEventCallback runs on a COM notification thread (or RT exit path).
 */
class Device {
public:
    /// Create and initialize an audio device according to config.
    [[nodiscard]] static std::unique_ptr<Device> create(const DeviceConfig& config);

    ~Device();

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    Device(Device&&) noexcept;
    Device& operator=(Device&&) noexcept;

    // -----------------------------------------------------------------------
    // Streaming control & recovery
    // -----------------------------------------------------------------------

    /// Start audio streaming. Throws WasapiException if callback is unset or Start() fails.
    bool start();

    /// Stop audio streaming and join the real-time audio thread. Safe to call repeatedly.
    void stop() noexcept;

    /// Fast stream reset (Stop -> Reset -> Start if previously running).
    void reset();

    /**
     * @brief Reopen and renegotiate the stream on the configured endpoint.
     *
     * Useful after SessionEvent::FormatChanged, SessionEvent::Disconnected,
     * or DeviceInvalidated. Preserves registered callbacks and restarts
     * streaming if the device was active (or requested via restartIfStopped).
     */
    void reopen(bool autoStart = true);

    /**
     * @brief Switch this Device instance to a new endpoint ID (or L"default")
     *        and renegotiate the stream format cleanly.
     */
    void switchDevice(const std::wstring& newDeviceId, bool autoStart = true);

    // -----------------------------------------------------------------------
    // Callbacks
    // -----------------------------------------------------------------------

    /// Set the real-time audio data callback (must be called while stopped).
    void setCallback(AudioCallback callback);

    /// Set the session lifecycle event callback (must be called while stopped).
    void setSessionEventCallback(SessionEventCallback callback);

    // -----------------------------------------------------------------------
    // Format, status, latency, and diagnostics
    // -----------------------------------------------------------------------

    /// Returns true if the audio stream is currently active and running.
    [[nodiscard]] bool isRunning() const noexcept;

    /// Returns false if the RT loop observed a fatal device invalidation/service stop.
    [[nodiscard]] bool isStreamHealthy() const noexcept;

    /// Returns the resolved endpoint metadata (id is always the real IMMDevice endpoint ID).
    [[nodiscard]] DeviceInfo deviceInfo() const;

    /// Returns the complete, transparent format negotiation report.
    [[nodiscard]] NegotiatedFormat negotiatedFormat() const noexcept;

    /// Convenience accessor for the active client stream format (negotiatedFormat().stream).
    [[nodiscard]] AudioStreamFormat streamFormat() const noexcept;

    /// Returns the requested configuration used to create/reopen the device.
    [[nodiscard]] const DeviceConfig& config() const noexcept;

    /// Returns the active negotiated channel count.
    [[nodiscard]] uint16_t channelCount() const noexcept;

    /// Returns the active negotiated sample rate in Hz.
    [[nodiscard]] uint32_t sampleRateHz() const noexcept;

    /// Returns the actual endpoint buffer capacity in frames.
    [[nodiscard]] uint32_t bufferFrames() const noexcept;

    /// Returns detailed WASAPI latency measurements (stream latency, period, buffer, padding).
    [[nodiscard]] LatencyInfo getLatencyInfo() const noexcept;

    /// Returns a lock-free snapshot of XRun, packet, and callback CPU statistics.
    [[nodiscard]] StreamStatistics getStatistics() const noexcept;

    /// Resets diagnostic counters (underruns, overruns, peak callback duration).
    void resetStatistics() noexcept;

    // -----------------------------------------------------------------------
    // Clock & dynamic sample-rate adjustment
    // -----------------------------------------------------------------------

    /// Returns an atomic stream position and 100-ns QPC snapshot via IAudioClock.
    [[nodiscard]] AudioPosition getPosition() const noexcept;

    /// Returns true if IAudioClockAdjustment is active (Shared Playback with enableRateAdjust).
    [[nodiscard]] bool supportsRateAdjustment() const noexcept;

    /**
     * @brief Dynamically adjust the playback clock rate via IAudioClockAdjustment::SetSampleRate().
     *
     * Use with DuplexClockSynchronizer::update().recommendedRenderRateHz for
     * drift-free full-duplex synchronization without external resampling.
     *
     * @throws WasapiException(ErrorCode::RateAdjustmentUnsupported) if unavailable.
     */
    void setSampleRate(float sampleRateHz);

    // -----------------------------------------------------------------------
    // Volume control (Playback only)
    // -----------------------------------------------------------------------

    void setVolume(float level);
    [[nodiscard]] float getVolume() const;
    void setMuted(bool muted);
    [[nodiscard]] bool isMuted() const;

    void setChannelVolume(uint16_t channel, float level);
    [[nodiscard]] float getChannelVolume(uint16_t channel) const;

    // -----------------------------------------------------------------------
    // Peak metering
    // -----------------------------------------------------------------------

    /// Returns the endpoint peak level [0.0, 1.0] via IAudioMeterInformation (0.0f if unavailable).
    [[nodiscard]] float getPeakLevel() const noexcept;

private:
    explicit Device(const DeviceConfig& config);

    struct Impl;
    std::unique_ptr<Impl> pimpl_;
};

} // namespace wasapi
