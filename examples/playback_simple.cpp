/***************************************************************************
 * WASAPI Example - Simple Sine Wave Playback
 *
 * Demonstrates:
 * - Device creation with transparent format negotiation reporting
 * - Real-time AudioCallback with AudioCallbackInfo
 * - LatencyInfo and StreamStatistics reporting
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/device.h>
#include <wasapi/device_enumerator.h>
#include <cmath>
#include <iomanip>
#include <iostream>

constexpr float kPi = 3.14159265358979323846f;

int main() {
    try {
        using namespace wasapi;

        std::wcout << L"=== WASAPI Simple Playback Example ===\n\n";

        DeviceEnumerator enumerator;
        const auto defaultDevice = enumerator.getDefaultDevice(DeviceType::Playback);
        std::wcout << L"Using device: " << defaultDevice.name << L"\n\n";

        DeviceConfig config;
        config.deviceId     = L"default";
        config.sampleRateHz = 48000;
        config.channelCount = 2;
        config.format       = AudioFormat::Float32;
        config.shareMode    = ShareMode::Shared;
        config.bufferSizeMs = toMs(LatencyMode::Low);

        auto device = Device::create(config);
        const auto neg = device->negotiatedFormat();

        float phase = 0.0f;
        const float frequency = 440.0f;
        const float phaseIncrement =
            (2.0f * kPi * frequency) / static_cast<float>(neg.stream.sampleRateHz);

        device->setCallback([&](float* buffer, uint32_t frameCount, const AudioCallbackInfo& info) {
            const uint16_t ch = info.channelCount;
            for (uint32_t i = 0; i < frameCount; ++i) {
                const float sample = std::sin(phase) * 0.25f;
                for (uint16_t c = 0; c < ch; ++c) {
                    buffer[static_cast<size_t>(i) * ch + c] = sample;
                }
                phase += phaseIncrement;
                if (phase >= 2.0f * kPi) {
                    phase -= 2.0f * kPi;
                }
            }
        });

        device->start();

        const auto lat = device->getLatencyInfo();
        std::cout << "Playing 440 Hz tone (A4)\n"
                  << "  Negotiated: " << neg.stream.sampleRateHz << " Hz, "
                  << neg.stream.channelCount << " ch, "
                  << getFormatName(neg.stream.format)
                  << " (autoConvert=" << (neg.usesWindowsAutoConvert ? "yes" : "no") << ")\n"
                  << "  Buffer:     " << lat.bufferFrames << " frames ("
                  << std::fixed << std::setprecision(2) << lat.bufferDurationMs << " ms)\n"
                  << "  Latency:    " << lat.estimatedTotalLatencyMs << " ms estimated\n"
                  << "\nPress Enter to stop...\n";

        std::cin.get();
        device->stop();

        const auto stats = device->getStatistics();
        std::cout << "\nStatistics:\n"
                  << "  Frames:        " << stats.totalFramesProcessed << "\n"
                  << "  Underruns:     " << stats.underrunCount << "\n"
                  << "  Peak Callback: " << std::setprecision(1) << stats.maxCallbackDurationUs
                  << " us\n";
        return 0;
    } catch (const wasapi::WasapiException& e) {
        std::cerr << "WASAPI Error: " << e.what()
                  << " (" << wasapi::getErrorCodeName(e.code()) << ")\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
}
