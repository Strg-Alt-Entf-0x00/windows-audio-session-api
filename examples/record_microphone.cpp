/***************************************************************************
 * WASAPI Example - Microphone Recording
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/device.h>
#include <wasapi/device_enumerator.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <vector>

using namespace wasapi;

int main() {
    try {
        DeviceEnumerator enumerator;
        const auto captureDevices = enumerator.enumerateDevices(DeviceType::Capture);
        if (captureDevices.empty()) {
            std::cout << "No microphones found.\n";
            return 1;
        }

        const auto defaultMic = enumerator.getDefaultDevice(DeviceType::Capture);
        std::wcout << L"Recording from: " << defaultMic.name << L"\n";

        DeviceConfig config;
        config.deviceId     = L"default";
        config.sampleRateHz = 48000;
        config.channelCount = 1;
        config.format       = AudioFormat::Float32;
        config.shareMode    = ShareMode::Shared;
        config.bufferSizeMs = toMs(LatencyMode::Low);
        config.deviceType   = DeviceType::Capture;

        auto device = Device::create(config);
        const auto fmt = device->streamFormat();

        constexpr size_t maxRecordingSeconds = 60;
        const size_t maxSamples =
            static_cast<size_t>(fmt.sampleRateHz) * fmt.channelCount * maxRecordingSeconds;
        std::vector<float> recording(maxSamples);
        size_t samplesRecorded = 0;
        size_t framesRecorded  = 0;

        device->setCallback([&](float* buffer, uint32_t frames, const AudioCallbackInfo& info) {
            const size_t incoming  = static_cast<size_t>(frames) * info.channelCount;
            const size_t available = recording.size() - samplesRecorded;
            const size_t copied    = std::min(incoming, available);
            std::copy_n(buffer, copied, recording.data() + samplesRecorded);
            samplesRecorded += copied;
            framesRecorded  += copied / info.channelCount;
        });

        device->start();
        std::cout << "Recording up to " << maxRecordingSeconds
                  << " s. Press Enter to stop...\n";
        std::cin.get();
        device->stop();

        float peak = 0.0f;
        double sumSq = 0.0;
        for (size_t i = 0; i < samplesRecorded; ++i) {
            const float s = recording[i];
            peak = std::max(peak, std::abs(s));
            sumSq += static_cast<double>(s) * static_cast<double>(s);
        }
        const float rms = samplesRecorded == 0
            ? 0.0f
            : static_cast<float>(std::sqrt(sumSq / static_cast<double>(samplesRecorded)));

        const auto stats = device->getStatistics();
        std::cout << "Recorded:  " << std::fixed << std::setprecision(2)
                  << (static_cast<double>(framesRecorded) / fmt.sampleRateHz) << " s\n"
                  << "Peak:      " << std::setprecision(4) << peak << "\n"
                  << "RMS:       " << rms << "\n"
                  << "Overruns:  " << stats.overrunCount << "\n";
        return 0;
    } catch (const WasapiException& e) {
        std::cerr << "WASAPI Error: " << e.what() << "\n";
        return 1;
    }
}
