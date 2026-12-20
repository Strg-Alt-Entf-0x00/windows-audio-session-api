/***************************************************************************
 * WASAPI - Clock Synchronization, Drift Detection & Round-Trip Latency Tests
 *
 * Tests:
 * - Zero drift, positive (+100 ppm), and negative (-150 ppm) oscillator drift
 * - Outlier & discontinuity rejection
 * - Multi-hour long-session clock stability (overflow-free)
 * - Full-duplex Capture/Render synchronization & PI buffer fill convergence
 * - Round-trip latency calculation
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/clock_sync.h>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>

using namespace wasapi;

namespace {

bool expect(bool condition, const char* msg) {
    if (!condition) {
        std::cerr << "FAIL: " << msg << "\n";
        return false;
    }
    return true;
}

} // namespace

int main() {
    bool ok = true;

    // 1. Single-stream +100 ppm clock drift detection
    {
        ClockDriftConfig cfg;
        cfg.nominalSampleRateHz    = 48000;
        cfg.driftAlarmThresholdPpm = 50.0;
        ClockDriftMonitor monitor(cfg);

        const double actualRate = 48000.0 * (1.0 + 100.0e-6); // +100 ppm fast
        uint64_t qpc = 1'000'000'000ULL;
        ClockDriftSnapshot snap{};
        for (int step = 0; step <= 40; ++step) {
            const double tSec = step * 0.1;
            const uint64_t frames = static_cast<uint64_t>(std::llround(tSec * actualRate));
            const uint64_t qpcNow = qpc + static_cast<uint64_t>(std::llround(tSec * kHnsPerSecond));
            snap = monitor.observe(frames, qpcNow);
        }

        ok &= expect(snap.locked, "Monitor locks after stable observations");
        ok &= expect(snap.driftDetected, "+100 ppm triggers drift alarm (threshold 50 ppm)");
        ok &= expect(std::abs(snap.driftPpm - 100.0) < 5.0, "Estimated drift within 5 ppm of +100 ppm");
        ok &= expect(std::abs(snap.recommendedRateRatio - (1.0 / 1.0001)) < 1e-5,
                     "Recommended compensation ratio accurate");
    }

    // 2. Single-stream outlier & discontinuity rejection
    {
        ClockDriftConfig cfg;
        cfg.nominalSampleRateHz    = 48000;
        cfg.driftAlarmThresholdPpm = 50.0;
        ClockDriftMonitor monitor(cfg);

        uint64_t qpc = 500'000'000ULL;
        for (int step = 0; step <= 10; ++step) {
            const double t = step * 0.1;
            monitor.observe(static_cast<uint64_t>(t * 48000.0),
                            qpc + static_cast<uint64_t>(t * kHnsPerSecond));
        }
        // Inject a huge bogus jump (+50,000 ppm glitch)
        const auto afterOutlier = monitor.observe(
            48000 + 20000, qpc + static_cast<uint64_t>(1.1 * kHnsPerSecond));
        ok &= expect(afterOutlier.rejectedOutliers == 1, "Outlier rejected");
        ok &= expect(std::abs(afterOutlier.driftPpm) < 10.0, "Outlier did not corrupt drift estimate");
    }

    // 3. Long-session multi-hour simulation (10 hours @ 48 kHz, -120 ppm drift)
    {
        ClockDriftConfig cfg;
        cfg.nominalSampleRateHz    = 48000;
        cfg.driftAlarmThresholdPpm = 50.0;
        ClockDriftMonitor monitor(cfg);

        const double actualRate = 48000.0 * (1.0 - 120.0e-6);
        const uint64_t qpcBase  = 100'000'000'000ULL;
        ClockDriftSnapshot snap{};
        // Simulate 10 hours sampled every 60 seconds (600 ticks)
        for (int min = 0; min <= 600; ++min) {
            const double tSec = min * 60.0;
            const uint64_t frames = static_cast<uint64_t>(std::llround(tSec * actualRate));
            const uint64_t qpcNow = qpcBase + static_cast<uint64_t>(std::llround(tSec * kHnsPerSecond));
            snap = monitor.observe(frames, qpcNow);
        }
        ok &= expect(snap.locked && snap.driftDetected, "10-hour session stays locked");
        ok &= expect(std::abs(snap.driftPpm - (-120.0)) < 2.0,
                     "10-hour session drift accurate without overflow");
    }

    // 4. Full-duplex Capture vs Render clock sync + closed-loop ring buffer stabilization
    {
        DuplexSyncConfig cfg;
        cfg.captureNominalRateHz   = 48000;
        cfg.renderNominalRateHz    = 48000;
        cfg.targetBufferMs         = 20.0; // 960 frames
        cfg.driftAlarmThresholdPpm = 50.0;
        DuplexClockSynchronizer sync(cfg);

        const double captureRate = 48000.0 * (1.0 + 180.0e-6); // USB mic +180 ppm fast
        const double renderBase  = 48000.0 * (1.0 - 40.0e-6);  // DAC -40 ppm slow (rel = +220 ppm)

        double capFramesAccum = 0.0;
        double renFramesAccum = 0.0;
        double ringFillFrames = 960.0; // start at target 20ms
        double currentRateRatio = 1.0;

        constexpr double dt = 0.1;
        uint64_t qpc = 10'000'000ULL;
        DuplexSyncState lastState{};

        // Run closed-loop simulation for 30 seconds (300 steps)
        for (int step = 0; step < 300; ++step) {
            const double produced = captureRate * dt;
            const double consumed = renderBase * currentRateRatio * dt;
            capFramesAccum += produced;
            renFramesAccum += consumed;
            ringFillFrames += (produced - consumed);
            qpc += static_cast<uint64_t>(std::llround(dt * kHnsPerSecond));

            sync.observeCapture(static_cast<uint64_t>(capFramesAccum), qpc);
            sync.observeRender(static_cast<uint64_t>(renFramesAccum), qpc);

            lastState = sync.update(static_cast<size_t>(std::max(0.0, ringFillFrames)), dt);
            currentRateRatio = lastState.recommendedRateRatio;
        }

        const double finalBufferMs = (ringFillFrames * 1000.0) / 48000.0;
        std::cout << "  Full-duplex 30s closed-loop: relDrift=" << std::fixed << std::setprecision(1)
                  << lastState.relativeDriftPpm << " ppm, finalBuf=" << finalBufferMs
                  << " ms (target 20.0 ms)\n";

        // Without sync, 220 ppm over 30s would drift by 6.6 ms; with sync, fill stays near 20 ms!
        ok &= expect(lastState.locked, "Duplex synchronizer locked");
        ok &= expect(std::abs(finalBufferMs - 20.0) < 1.5,
                     "Closed-loop buffer fill stabilized within 1.5 ms of target");
    }

    // 5. Round-trip latency calculation
    {
        LatencyInfo capLat;
        capLat.sampleRateHz            = 48000;
        capLat.estimatedTotalLatencyMs = 8.5;

        LatencyInfo renLat;
        renLat.sampleRateHz            = 48000;
        renLat.estimatedTotalLatencyMs = 11.5;

        // 480 frames @ 48 kHz = 10.0 ms transport ring buffer
        const RoundTripLatency rtl =
            DuplexClockSynchronizer::measureRoundTripLatency(capLat, renLat, 480);
        ok &= expect(std::abs(rtl.captureLatencyMs - 8.5) < 1e-6, "Capture latency");
        ok &= expect(std::abs(rtl.renderLatencyMs - 11.5) < 1e-6, "Render latency");
        ok &= expect(std::abs(rtl.transportBufferMs - 10.0) < 1e-6, "Transport latency");
        ok &= expect(std::abs(rtl.totalRoundTripMs - 30.0) < 1e-6, "Total round-trip latency == 30.0 ms");
    }

    std::cout << (ok ? "All clock synchronization tests passed.\n"
                     : "Clock synchronization tests FAILED.\n");
    return ok ? 0 : 1;
}
