#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Audio Clock Synchronization, Drift Detection, and Round-Trip Latency
 *
 * Pure C++20 timing infrastructure built directly on WASAPI's 100-ns QPC
 * timestamps and IAudioClock frame positions.
 *
 * Architectural Note:
 * This module computes clock drift, skew, and rate-adjustment ratios.
 * Applications can feed the resulting ratio either to:
 *   1. Device::setSampleRate() (native WASAPI IAudioClockAdjustment in Shared Playback), or
 *   2. An external resampling module (e.g. a dedicated audio-dsp library).
 * No resampling DSP is embedded here.
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "types.h"
#include <cstddef>
#include <cstdint>

namespace wasapi {

/// 100-nanosecond ticks per second (Windows REFERENCE_TIME / WASAPI QPC unit).
inline constexpr double kHnsPerSecond = 10'000'000.0;

/**
 * @brief Configuration for ClockDriftMonitor.
 */
struct ClockDriftConfig {
    uint32_t nominalSampleRateHz   = 48000;
    double   smoothingAlpha        = 0.12;   ///< EMA smoothing factor in (0, 1]
    double   driftAlarmThresholdPpm = 50.0;  ///< Flag driftDetected when |driftPpm| exceeds this
    double   maxPlausibleDriftPpm  = 2500.0; ///< Reject transient QPC/clock glitch outliers above this
    double   minWindowSeconds      = 0.05;   ///< Minimum elapsed time before estimating drift
    double   maxCorrectionPpm      = 5000.0; ///< Clamp recommended rate correction ratio
};

/**
 * @brief Snapshot of single-stream clock health and drift metrics.
 */
struct ClockDriftSnapshot {
    bool     locked               = false; ///< True once enough stable samples have been observed
    bool     driftDetected        = false; ///< True when |driftPpm| > driftAlarmThresholdPpm
    double   driftPpm             = 0.0;   ///< Positive = hardware clock runs faster than QPC
    double   effectiveSampleRateHz = 0.0;  ///< Measured hardware rate in Hz
    double   recommendedRateRatio = 1.0;   ///< Ratio (nominal / effective) to compensate drift
    uint64_t observationCount     = 0;
    uint64_t rejectedOutliers     = 0;
};

/**
 * @brief Tracks a single audio stream's clock against the Windows QPC 100-ns timeline.
 *
 * Feed AudioPosition snapshots from Device::getPosition() or (frames, qpc100ns)
 * pairs from AudioCallbackInfo. Zero allocations after construction.
 */
class ClockDriftMonitor {
public:
    explicit ClockDriftMonitor(const ClockDriftConfig& config = {}) noexcept;

    /// Reset all accumulated timing state (e.g. after stream reset or device switch).
    void reset() noexcept;

    /// Observe an atomic AudioPosition snapshot.
    ClockDriftSnapshot observe(const AudioPosition& position) noexcept;

    /// Observe a raw (streamFrames, qpcPosition100ns) measurement.
    ClockDriftSnapshot observe(uint64_t streamFrames, uint64_t qpcPosition100ns,
                               bool discontinuity = false) noexcept;

    /// Predict the stream's frame position at an arbitrary future/past QPC 100-ns timestamp.
    [[nodiscard]] double predictFrameAtQpc(uint64_t qpcPosition100ns) const noexcept;

    /// Returns the most recent drift snapshot.
    [[nodiscard]] ClockDriftSnapshot snapshot() const noexcept { return current_; }

    [[nodiscard]] const ClockDriftConfig& config() const noexcept { return config_; }

private:
    ClockDriftConfig   config_{};
    ClockDriftSnapshot current_{};

    bool     hasAnchor_    = false;
    uint64_t anchorFrames_ = 0;
    uint64_t anchorQpc_    = 0;

    uint64_t lastFrames_   = 0;
    uint64_t lastQpc_      = 0;
    bool     hasEstimate_  = false;
};

/**
 * @brief Configuration for full-duplex Capture/Render clock synchronization.
 */
struct DuplexSyncConfig {
    uint32_t captureNominalRateHz   = 48000;
    uint32_t renderNominalRateHz    = 48000;
    double   targetBufferMs         = 20.0;   ///< Desired transport ring-buffer fill level
    double   proportionalGain       = 0.002;  ///< Gentle P-term (ppm per ms of buffer error * 1000)
    double   integralGain           = 0.0002; ///< Gentle I-term to eliminate steady-state offset
    double   maxRateAdjustmentPpm   = 5000.0; ///< Clamp total correction (+/- 0.5% default)
    double   driftAlarmThresholdPpm = 50.0;
};

/**
 * @brief Snapshot of Capture-to-Render synchronization state.
 */
struct DuplexSyncState {
    bool   locked                  = false;
    bool   driftDetected           = false;
    double captureDriftPpm         = 0.0; ///< Capture clock drift vs QPC
    double renderDriftPpm          = 0.0; ///< Render clock drift vs QPC
    double relativeDriftPpm        = 0.0; ///< Capture clock minus Render clock (ppm)
    double bufferErrorMs           = 0.0; ///< Actual ring fill minus targetBufferMs
    double recommendedRateRatio    = 1.0; ///< Render-to-capture ratio (feed to resampler or rate adjust)
    double recommendedRenderRateHz = 0.0; ///< Target sample rate for Device::setSampleRate()
};

/**
 * @brief Structured round-trip latency breakdown for full-duplex pipelines.
 */
struct RoundTripLatency {
    double captureLatencyMs   = 0.0;
    double renderLatencyMs    = 0.0;
    double transportBufferMs  = 0.0; ///< Intermediate ring buffer delay between capture and render
    double totalRoundTripMs   = 0.0;
};

/**
 * @brief Synchronizes Capture and Render clocks on the shared QPC 100-ns reference.
 *
 * Detects clock drift between independent hardware oscillators (e.g., USB mic vs
 * PCIe/HDMI DAC) and computes a smooth, bounded rate-correction target suitable
 * for WASAPI's IAudioClockAdjustment::SetSampleRate() or an external resampler.
 */
class DuplexClockSynchronizer {
public:
    explicit DuplexClockSynchronizer(const DuplexSyncConfig& config = {}) noexcept;

    void reset() noexcept;

    /// Update capture clock observation (from capture Device::getPosition() or callback).
    void observeCapture(const AudioPosition& position) noexcept;
    void observeCapture(uint64_t captureFrames, uint64_t qpcPosition100ns,
                        bool discontinuity = false) noexcept;

    /// Update render clock observation (from render Device::getPosition()).
    void observeRender(const AudioPosition& position) noexcept;
    void observeRender(uint64_t renderFrames, uint64_t qpcPosition100ns,
                       bool discontinuity = false) noexcept;

    /**
     * @brief Compute synchronized drift state and rate correction target.
     *
     * @param bufferedFrames Current unread frames in the capture->render transport buffer.
     * @param dtSeconds      Time elapsed since last update() call (used for integral term).
     */
    [[nodiscard]] DuplexSyncState update(size_t bufferedFrames, double dtSeconds) noexcept;

    [[nodiscard]] DuplexSyncState state() const noexcept { return state_; }

    /**
     * @brief Compute full-duplex round-trip latency from capture/render LatencyInfo
     *        and the intermediate transport ring buffer fill.
     */
    [[nodiscard]] static RoundTripLatency measureRoundTripLatency(
        const LatencyInfo& captureLatency,
        const LatencyInfo& renderLatency,
        size_t transportBufferedFrames = 0) noexcept;

private:
    DuplexSyncConfig  config_{};
    ClockDriftMonitor captureMonitor_;
    ClockDriftMonitor renderMonitor_;
    DuplexSyncState   state_{};
    double            integralErrorMs_ = 0.0;
};

} // namespace wasapi
