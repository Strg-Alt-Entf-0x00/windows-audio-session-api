/***************************************************************************
 * WASAPI Example - Real-Time Peak Meter
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/device.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <thread>

static std::atomic<bool> g_running{true};

static void printMeter(float peak) {
    constexpr int barWidth = 50;
    const int filled = std::clamp(static_cast<int>(peak * barWidth), 0, barWidth);

    float dB = (peak > 0.0f) ? 20.0f * std::log10(peak) : -60.0f;
    if (dB < -60.0f) dB = -60.0f;

    std::cout << "\r  [";
    for (int i = 0; i < barWidth; ++i) {
        if (i < filled) {
            if (i >= barWidth - 5)       std::cout << '#';
            else if (i >= barWidth - 15) std::cout << '=';
            else                         std::cout << '-';
        } else {
            std::cout << ' ';
        }
    }
    std::cout << "] " << std::fixed << std::setprecision(1)
              << std::setw(6) << dB << " dB  " << std::flush;
}

int main() {
    std::cout << "WASAPI Peak Meter (Default Playback Device)\n"
              << "Play audio to see the meter. Press Enter to quit.\n\n";

    try {
        wasapi::DeviceConfig config;
        config.deviceType   = wasapi::DeviceType::Playback;
        config.sampleRateHz = 48000;
        config.channelCount = 2;

        auto device = wasapi::Device::create(config);
        device->setCallback([](float* buffer, uint32_t frameCount, const wasapi::AudioCallbackInfo& info) {
            std::fill_n(buffer, static_cast<size_t>(frameCount) * info.channelCount, 0.0f);
        });

        device->start();

        std::thread inputThread([]() {
            std::cin.get();
            g_running.store(false, std::memory_order_release);
        });

        while (g_running.load(std::memory_order_acquire)) {
            printMeter(device->getPeakLevel());
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
        }

        std::cout << "\n";
        device->stop();
        inputThread.join();
        return 0;
    } catch (const wasapi::WasapiException& e) {
        std::cerr << "WASAPI Error: " << e.what() << "\n";
        return 1;
    }
}
