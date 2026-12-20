/***************************************************************************
 * WASAPI - Reproducible CPU & Latency Microbenchmarks
 *
 * Measures deterministic, hardware-independent infrastructure overhead:
 * 1. Format conversion throughput (Int16, Int24, Int24Packed, Int32 <-> Float32)
 * 2. Lock-free SPSC AudioRingBuffer throughput and per-block p50/p99 latency
 * 3. ClockDriftMonitor & DuplexClockSynchronizer per-call CPU overhead
 * 4. FormatNegotiationEngine policy evaluation latency
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include "format_converter.h"
#include <wasapi/audio_ring_buffer.h>
#include <wasapi/clock_sync.h>
#include <wasapi/format_negotiation.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <vector>

using namespace wasapi;
using namespace wasapi::internal;

namespace {

using SteadyClock = std::chrono::steady_clock;

template <typename Fn>
double measureAverageNs(size_t warmupIters, size_t measureIters, Fn&& fn) {
    for (size_t i = 0; i < warmupIters; ++i) {
        fn();
    }
    const auto t0 = SteadyClock::now();
    for (size_t i = 0; i < measureIters; ++i) {
        fn();
    }
    const auto t1 = SteadyClock::now();
    const double totalNs =
        static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    return totalNs / static_cast<double>(measureIters);
}

} // namespace

int main() {
    std::cout << "================================================================\n"
              << "  WASAPI Infrastructure Microbenchmarks (C++20, Reproducible)\n"
              << "================================================================\n\n";

    constexpr size_t blockFrames  = 480; // 10 ms @ 48 kHz
    constexpr uint16_t channels   = 2;
    constexpr size_t blockSamples = blockFrames * channels;

    std::vector<float> srcFloat(blockSamples);
    std::vector<float> dstFloat(blockSamples);
    std::vector<int16_t> buf16(blockSamples);
    std::vector<int32_t> buf24(blockSamples);
    std::vector<uint8_t> buf24p(blockSamples * 3U);
    std::vector<int32_t> buf32(blockSamples);

    for (size_t i = 0; i < blockSamples; ++i) {
        srcFloat[i] = std::sin(static_cast<float>(i) * 0.05f) * 0.8f;
    }

    // 1. Format conversion benchmarks (10 ms stereo block = 960 samples)
    volatile float sink = 0.0f;
    auto benchConv = [&](const char* label, auto&& fn) {
        const double blockNs  = measureAverageNs(200, 5000, fn);
        const double nsPerSmp = blockNs / static_cast<double>(blockSamples);
        const double cpuPct   = (blockNs / 10'000'000.0) * 100.0; // vs 10ms real-time budget
        std::cout << "  " << std::left << std::setw(26) << label
                  << std::right << std::fixed << std::setprecision(1)
                  << std::setw(8) << blockNs << " ns/block  ("
                  << std::setprecision(2) << std::setw(5) << nsPerSmp << " ns/sample, "
                  << std::setprecision(4) << cpuPct << "% of 10ms RT budget)\n";
    };

    std::cout << "[1] Format Conversion (480 frames x 2 ch = 960 samples)\n";
    benchConv("Float32 -> Int16", [&]() {
        AudioFormatConverter::float32ToInt16(srcFloat.data(), buf16.data(), blockSamples);
        sink = static_cast<float>(buf16[0]);
    });
    benchConv("Int16   -> Float32", [&]() {
        AudioFormatConverter::int16ToFloat32(buf16.data(), dstFloat.data(), blockSamples);
        sink = dstFloat[0];
    });
    benchConv("Float32 -> Int24", [&]() {
        AudioFormatConverter::float32ToInt24(srcFloat.data(), buf24.data(), blockSamples);
        sink = static_cast<float>(buf24[0]);
    });
    benchConv("Int24   -> Float32", [&]() {
        AudioFormatConverter::int24ToFloat32(buf24.data(), dstFloat.data(), blockSamples);
        sink = dstFloat[0];
    });
    benchConv("Float32 -> Int24Packed", [&]() {
        AudioFormatConverter::float32ToInt24Packed(srcFloat.data(), buf24p.data(), blockSamples);
        sink = static_cast<float>(buf24p[0]);
    });
    benchConv("Int24Packed -> Float32", [&]() {
        AudioFormatConverter::int24PackedToFloat32(buf24p.data(), dstFloat.data(), blockSamples);
        sink = dstFloat[0];
    });
    benchConv("Float32 -> Int32", [&]() {
        AudioFormatConverter::float32ToInt32(srcFloat.data(), buf32.data(), blockSamples);
        sink = static_cast<float>(buf32[0]);
    });
    benchConv("Int32   -> Float32", [&]() {
        AudioFormatConverter::int32ToFloat32(buf32.data(), dstFloat.data(), blockSamples);
        sink = dstFloat[0];
    });

    // 2. AudioRingBuffer p50/p99 block write+read latency
    std::cout << "\n[2] AudioRingBuffer SPSC Write+Read (480 stereo frames)\n";
    {
        AudioRingBuffer ring(4096, channels);
        constexpr size_t iters = 10000;
        std::vector<double> samplesNs;
        samplesNs.reserve(iters);

        for (size_t i = 0; i < 200; ++i) {
            ring.write(srcFloat.data(), blockFrames);
            ring.read(dstFloat.data(), blockFrames, false);
        }
        for (size_t i = 0; i < iters; ++i) {
            const auto t0 = SteadyClock::now();
            ring.write(srcFloat.data(), blockFrames);
            ring.read(dstFloat.data(), blockFrames, false);
            const auto t1 = SteadyClock::now();
            samplesNs.push_back(static_cast<double>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
            sink = dstFloat[0];
        }
        std::sort(samplesNs.begin(), samplesNs.end());
        const double p50 = samplesNs[iters / 2];
        const double p99 = samplesNs[(iters * 99) / 100];
        std::cout << "  Write+Read latency: p50=" << std::fixed << std::setprecision(1)
                  << p50 << " ns, p99=" << p99 << " ns\n";
    }

    // 3. DuplexClockSynchronizer update overhead
    std::cout << "\n[3] DuplexClockSynchronizer Update Overhead\n";
    {
        DuplexClockSynchronizer sync;
        uint64_t frames = 0;
        uint64_t qpc    = 10'000'000ULL;
        const double updateNs = measureAverageNs(100, 10000, [&]() {
            frames += 4800;
            qpc    += 1'000'000ULL;
            sync.observeCapture(frames, qpc);
            sync.observeRender(frames, qpc);
            const auto st = sync.update(960, 0.1);
            sink = static_cast<float>(st.recommendedRateRatio);
        });
        std::cout << "  observe(cap+ren) + update: " << std::fixed << std::setprecision(1)
                  << updateNs << " ns/call\n";
    }

    // 4. FormatNegotiationEngine latency
    std::cout << "\n[4] FormatNegotiationEngine Exclusive Fallback Latency\n";
    {
        const AudioStreamFormat req{48000, 2, AudioFormat::Float32, ChannelMask::Stereo};
        const AudioStreamFormat hw{48000, 2, AudioFormat::Int24Packed, ChannelMask::Stereo};
        const FormatNegotiationPolicy policy;
        auto probe = [&](const AudioStreamFormat& cand, ShareMode) -> FormatProbeResult {
            return (cand == hw)
                ? FormatProbeResult{FormatSupportStatus::Supported, std::nullopt}
                : FormatProbeResult{FormatSupportStatus::Unsupported, std::nullopt};
        };
        const double negNs = measureAverageNs(50, 2000, [&]() {
            const auto res = FormatNegotiationEngine::negotiate(
                req, ShareMode::Exclusive, policy, req, probe);
            sink = static_cast<float>(res.stream.sampleRateHz);
        });
        std::cout << "  Exclusive fallback negotiation: " << std::fixed << std::setprecision(1)
                  << negNs << " ns/call\n";
    }

    (void)sink;
    std::cout << "\nBenchmarks completed.\n";
    return 0;
}
