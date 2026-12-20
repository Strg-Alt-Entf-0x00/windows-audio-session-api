/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Full-Duplex Echo Example with Lock-Free Ring Buffer & Clock Synchronization
 *
 * Demonstrates:
 * - Simultaneous capture and playback using AudioRingBuffer
 * - DuplexClockSynchronizer drift monitoring & round-trip latency measurement
 * - Optional native IAudioClockAdjustment rate tracking
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/audio_ring_buffer.h>
#include <wasapi/clock_sync.h>
#include <wasapi/device.h>
#include <wasapi/device_enumerator.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <thread>

using namespace wasapi;

int main() {
    std::cout << "==================================================\n"
              << "    WASAPI Full-Duplex Echo + Clock Sync Example\n"
              << "==================================================\n";

    try {
        DeviceEnumerator enumerator;
        const auto defaultMic     = enumerator.getDefaultDevice(DeviceType::Capture);
        const auto defaultSpeaker = enumerator.getDefaultDevice(DeviceType::Playback);

        std::wcout << L"\nMicrophone: " << defaultMic.name << L"\n";
        std::wcout << L"Speaker:    " << defaultSpeaker.name << L"\n";

        DeviceConfig captureConfig;
        captureConfig.deviceId     = L"default";
        captureConfig.sampleRateHz = 48000;
        captureConfig.channelCount = 1;
        captureConfig.format       = AudioFormat::Float32;
        captureConfig.bufferSizeMs = toMs(LatencyMode::Low);
        captureConfig.deviceType   = DeviceType::Capture;

        DeviceConfig playbackConfig;
        playbackConfig.deviceId         = L"default";
        playbackConfig.sampleRateHz     = 48000;
        playbackConfig.channelCount     = 2;
        playbackConfig.format           = AudioFormat::Float32;
        playbackConfig.bufferSizeMs     = toMs(LatencyMode::Low);
        playbackConfig.deviceType       = DeviceType::Playback;
        playbackConfig.enableRateAdjust = true;

        auto capture  = Device::create(captureConfig);
        auto playback = Device::create(playbackConfig);

        // Lock-free mono SPSC transport buffer (1 second capacity).
        AudioRingBuffer ringBuffer(48000, 1);

        // Pre-allocated scratch buffer for playback callback (zero RT allocation).
        std::vector<float> monoScratch(playback->bufferFrames() * 2U, 0.0f);

        capture->setCallback([&](float* data, uint32_t frames, const AudioCallbackInfo& /*info*/) {
            ringBuffer.write(data, frames);
        });

        playback->setCallback([&](float* data, uint32_t frames, const AudioCallbackInfo& info) {
            const size_t chunk = std::min<size_t>(frames, monoScratch.size());
            ringBuffer.read(monoScratch.data(), chunk, true);
            const uint16_t ch = info.channelCount;
            for (size_t i = 0; i < chunk; ++i) {
                for (uint16_t c = 0; c < ch; ++c) {
                    data[i * ch + c] = monoScratch[i];
                }
            }
            for (size_t i = chunk; i < frames; ++i) {
                for (uint16_t c = 0; c < ch; ++c) {
                    data[i * ch + c] = 0.0f;
                }
            }
        });

        DuplexSyncConfig syncCfg;
        syncCfg.captureNominalRateHz = capture->sampleRateHz();
        syncCfg.renderNominalRateHz  = playback->sampleRateHz();
        syncCfg.targetBufferMs       = 20.0;
        DuplexClockSynchronizer synchronizer(syncCfg);

        capture->start();
        playback->start();

        std::atomic<bool> active{true};
        std::thread inputThread([&]() {
            std::cin.get();
            active.store(false, std::memory_order_release);
        });

        std::cout << "\nFull-duplex echo active. Press Enter to stop...\n\n";

        while (active.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));

            synchronizer.observeCapture(capture->getPosition());
            synchronizer.observeRender(playback->getPosition());

            const size_t buffered = ringBuffer.availableReadFrames();
            const DuplexSyncState syncState = synchronizer.update(buffered, 0.2);

            if (playback->supportsRateAdjustment() && syncState.locked) {
                playback->setSampleRate(static_cast<float>(syncState.recommendedRenderRateHz));
            }

            const RoundTripLatency rtl = DuplexClockSynchronizer::measureRoundTripLatency(
                capture->getLatencyInfo(), playback->getLatencyInfo(), buffered);

            std::cout << "\r  RTL: " << std::fixed << std::setprecision(1)
                      << rtl.totalRoundTripMs << " ms"
                      << " | Drift: " << std::setprecision(1) << syncState.relativeDriftPpm << " ppm"
                      << " | Buf: " << buffered << " fr"
                      << " | XRuns(O/U): " << ringBuffer.overrunFrames() << "/"
                      << ringBuffer.underrunFrames() << "   " << std::flush;
        }

        std::cout << "\n";
        inputThread.join();
        capture->stop();
        playback->stop();

        const auto capStats = capture->getStatistics();
        const auto renStats = playback->getStatistics();
        std::cout << "\nCapture frames:  " << capStats.totalFramesProcessed
                  << " (overruns=" << capStats.overrunCount << ")\n"
                  << "Playback frames: " << renStats.totalFramesProcessed
                  << " (underruns=" << renStats.underrunCount << ")\n";
        return 0;
    } catch (const WasapiException& e) {
        std::cerr << "\nWASAPI Error: " << e.what() << "\n";
        return 1;
    }
}
