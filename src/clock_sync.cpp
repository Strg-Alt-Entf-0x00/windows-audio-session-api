/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Audio Clock Synchronization & Drift Monitor Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/clock_sync.h>

#include <algorithm>
#include <cmath>

namespace wasapi {

namespace {

double clampCorrectionRatio(double ratio, double maxPpm) noexcept {
    const double maxDelta = std::max(0.0, maxPpm) * 1e-6;
    return std::clamp(ratio, 1.0 - maxDelta, 1.0 + maxDelta);
}

} // namespace

// ===========================================================================
// ClockDriftMonitor
// ===========================================================================

ClockDriftMonitor::ClockDriftMonitor(const ClockDriftConfig& config) noexcept
    : config_(config)
{
    if (config_.nominalSampleRateHz == 0) {
        config_.nominalSampleRateHz = 48000;
    }
    config_.smoothingAlpha = std::clamp(config_.smoothingAlpha, 0.001, 1.0);
    if (config_.minWindowSeconds <= 0.0) {
        config_.minWindowSeconds = 0.05;
    }
    reset();
}

void ClockDriftMonitor::reset() noexcept {
    current_ = ClockDriftSnapshot{};
    current_.effectiveSampleRateHz = static_cast<double>(config_.nominalSampleRateHz);
    current_.recommendedRateRatio  = 1.0;

    hasAnchor_    = false;
    anchorFrames_ = 0;
    anchorQpc_    = 0;
    lastFrames_   = 0;
    lastQpc_      = 0;
    hasEstimate_  = false;
}

ClockDriftSnapshot ClockDriftMonitor::observe(const AudioPosition& position) noexcept {
    return observe(position.frames, position.qpcPosition100ns, false);
}

ClockDriftSnapshot ClockDriftMonitor::observe(
    uint64_t streamFrames, uint64_t qpcPosition100ns, bool discontinuity) noexcept
{
    if (qpcPosition100ns == 0) {
        return current_;
    }

    if (discontinuity || !hasAnchor_ ||
        streamFrames < lastFrames_ || qpcPosition100ns <= lastQpc_)
    {
        // Re-anchor cleanly on startup, reset, clock wrap, or hardware discontinuity.
        anchorFrames_ = streamFrames;
        anchorQpc_    = qpcPosition100ns;
        lastFrames_   = streamFrames;
        lastQpc_      = qpcPosition100ns;
        hasAnchor_    = true;
        return current_;
    }

    const uint64_t deltaFrames = streamFrames - lastFrames_;
    const uint64_t deltaQpc    = qpcPosition100ns - lastQpc_;
    const double   dtSeconds   = static_cast<double>(deltaQpc) / kHnsPerSecond;

    if (dtSeconds < config_.minWindowSeconds || deltaFrames == 0) {
        return current_;
    }

    const double nominalRate = static_cast<double>(config_.nominalSampleRateHz);
    const double instantRate = static_cast<double>(deltaFrames) / dtSeconds;
    const double instantPpm  = ((instantRate - nominalRate) / nominalRate) * 1e6;

    // Reject single-interval QPC glitches or sleep pauses.
    if (std::abs(instantPpm) > config_.maxPlausibleDriftPpm) {
        ++current_.rejectedOutliers;
        // Re-anchor after an outlier so the next interval is clean.
        lastFrames_ = streamFrames;
        lastQpc_    = qpcPosition100ns;
        return current_;
    }

    // Also evaluate long-term cumulative drift from anchor for high accuracy.
    const double totalDtSeconds =
        static_cast<double>(qpcPosition100ns - anchorQpc_) / kHnsPerSecond;
    const double totalDeltaFrames = static_cast<double>(streamFrames - anchorFrames_);
    double blendedPpm = instantPpm;
    if (totalDtSeconds >= 1.0 && totalDeltaFrames > 0.0) {
        const double cumulativeRate = totalDeltaFrames / totalDtSeconds;
        const double cumulativePpm  = ((cumulativeRate - nominalRate) / nominalRate) * 1e6;
        if (std::abs(cumulativePpm) <= config_.maxPlausibleDriftPpm) {
            blendedPpm = 0.7 * cumulativePpm + 0.3 * instantPpm;
        }
    }

    if (!hasEstimate_) {
        current_.driftPpm = blendedPpm;
        hasEstimate_      = true;
    } else {
        current_.driftPpm =
            config_.smoothingAlpha * blendedPpm +
            (1.0 - config_.smoothingAlpha) * current_.driftPpm;
    }

    ++current_.observationCount;
    current_.locked                = (current_.observationCount >= 3);
    current_.driftDetected         =
        current_.locked && (std::abs(current_.driftPpm) > config_.driftAlarmThresholdPpm);
    current_.effectiveSampleRateHz = nominalRate * (1.0 + current_.driftPpm * 1e-6);

    const double rawRatio = nominalRate / current_.effectiveSampleRateHz;
    current_.recommendedRateRatio = clampCorrectionRatio(rawRatio, config_.maxCorrectionPpm);

    lastFrames_ = streamFrames;
    lastQpc_    = qpcPosition100ns;
    return current_;
}

double ClockDriftMonitor::predictFrameAtQpc(uint64_t qpcPosition100ns) const noexcept {
    if (!hasAnchor_) {
        return 0.0;
    }
    const double rate = current_.effectiveSampleRateHz > 0.0
        ? current_.effectiveSampleRateHz
        : static_cast<double>(config_.nominalSampleRateHz);
    const int64_t deltaQpc = (qpcPosition100ns >= lastQpc_)
        ? static_cast<int64_t>(qpcPosition100ns - lastQpc_)
        : -static_cast<int64_t>(lastQpc_ - qpcPosition100ns);
    const double dtSeconds = static_cast<double>(deltaQpc) / kHnsPerSecond;
    return static_cast<double>(lastFrames_) + dtSeconds * rate;
}

// ===========================================================================
// DuplexClockSynchronizer
// ===========================================================================

namespace {

ClockDriftConfig makeMonitorConfig(uint32_t rateHz, double alarmPpm, double maxCorrPpm) noexcept {
    ClockDriftConfig cfg;
    cfg.nominalSampleRateHz    = rateHz != 0 ? rateHz : 48000;
    cfg.driftAlarmThresholdPpm = alarmPpm;
    cfg.maxCorrectionPpm       = maxCorrPpm;
    return cfg;
}

} // namespace

DuplexClockSynchronizer::DuplexClockSynchronizer(const DuplexSyncConfig& config) noexcept
    : config_(config)
    , captureMonitor_(makeMonitorConfig(config.captureNominalRateHz,
                                        config.driftAlarmThresholdPpm,
                                        config.maxRateAdjustmentPpm))
    , renderMonitor_(makeMonitorConfig(config.renderNominalRateHz,
                                       config.driftAlarmThresholdPpm,
                                       config.maxRateAdjustmentPpm))
{
    if (config_.captureNominalRateHz == 0) config_.captureNominalRateHz = 48000;
    if (config_.renderNominalRateHz == 0)  config_.renderNominalRateHz  = 48000;
    reset();
}

void DuplexClockSynchronizer::reset() noexcept {
    captureMonitor_.reset();
    renderMonitor_.reset();
    integralErrorMs_ = 0.0;
    state_ = DuplexSyncState{};
    state_.recommendedRateRatio    = 1.0;
    state_.recommendedRenderRateHz = static_cast<double>(config_.renderNominalRateHz);
}

void DuplexClockSynchronizer::observeCapture(const AudioPosition& position) noexcept {
    captureMonitor_.observe(position);
}

void DuplexClockSynchronizer::observeCapture(
    uint64_t captureFrames, uint64_t qpcPosition100ns, bool discontinuity) noexcept
{
    captureMonitor_.observe(captureFrames, qpcPosition100ns, discontinuity);
}

void DuplexClockSynchronizer::observeRender(const AudioPosition& position) noexcept {
    renderMonitor_.observe(position);
}

void DuplexClockSynchronizer::observeRender(
    uint64_t renderFrames, uint64_t qpcPosition100ns, bool discontinuity) noexcept
{
    renderMonitor_.observe(renderFrames, qpcPosition100ns, discontinuity);
}

DuplexSyncState DuplexClockSynchronizer::update(
    size_t bufferedFrames, double dtSeconds) noexcept
{
    const ClockDriftSnapshot cap = captureMonitor_.snapshot();
    const ClockDriftSnapshot ren = renderMonitor_.snapshot();

    state_.captureDriftPpm  = cap.driftPpm;
    state_.renderDriftPpm   = ren.driftPpm;
    state_.relativeDriftPpm = cap.driftPpm - ren.driftPpm;
    state_.locked           = cap.locked && ren.locked;
    state_.driftDetected    =
        state_.locked &&
        (std::abs(state_.relativeDriftPpm) > config_.driftAlarmThresholdPpm);

    // Compute transport buffer fill error in milliseconds (at capture sample rate).
    const double actualBufferMs =
        (static_cast<double>(bufferedFrames) * 1000.0) /
        static_cast<double>(config_.captureNominalRateHz);
    state_.bufferErrorMs = actualBufferMs - config_.targetBufferMs;

    // Clamped PI controller over buffer error to keep fill level centered on targetBufferMs.
    const double safeDt = std::clamp(dtSeconds, 0.0, 1.0);
    integralErrorMs_ = std::clamp(
        integralErrorMs_ + state_.bufferErrorMs * safeDt,
        -200.0, 200.0);

    // Feed-forward relative hardware drift + PI buffer-level servo:
    // If capture runs faster than render (relativeDriftPpm > 0) OR buffer is filling up
    // (bufferErrorMs > 0), render must consume slightly faster (ratio > 1.0).
    const double feedforwardRatio = 1.0 + (state_.relativeDriftPpm * 1e-6);
    const double servoDelta =
        config_.proportionalGain * state_.bufferErrorMs +
        config_.integralGain * integralErrorMs_;

    const double totalRatio = clampCorrectionRatio(
        feedforwardRatio + servoDelta, config_.maxRateAdjustmentPpm);

    state_.recommendedRateRatio    = totalRatio;
    state_.recommendedRenderRateHz =
        static_cast<double>(config_.renderNominalRateHz) * totalRatio;

    return state_;
}

RoundTripLatency DuplexClockSynchronizer::measureRoundTripLatency(
    const LatencyInfo& captureLatency,
    const LatencyInfo& renderLatency,
    size_t transportBufferedFrames) noexcept
{
    RoundTripLatency rtl;
    rtl.captureLatencyMs = captureLatency.estimatedTotalLatencyMs;
    rtl.renderLatencyMs  = renderLatency.estimatedTotalLatencyMs;

    const uint32_t transportRate = captureLatency.sampleRateHz != 0
        ? captureLatency.sampleRateHz
        : renderLatency.sampleRateHz;

    if (transportRate != 0 && transportBufferedFrames > 0) {
        rtl.transportBufferMs =
            (static_cast<double>(transportBufferedFrames) * 1000.0) /
            static_cast<double>(transportRate);
    }

    rtl.totalRoundTripMs =
        rtl.captureLatencyMs + rtl.transportBufferMs + rtl.renderLatencyMs;
    return rtl;
}

} // namespace wasapi
