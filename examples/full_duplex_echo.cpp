/***************************************************************************
 * WASAPI - Windows Audio Library
 * 
 * Full-Duplex Echo Test Example
 * 
 * Demonstrates:
 * - Simultaneous playback and capture
 * - Real-time audio routing
 * - Low-latency echo test
 * 
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 * Date: 2026-06-09
 ***************************************************************************/

#include <wasapi/device.h>
#include <wasapi/device_enumerator.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <iostream>
#include <iomanip>
#include <cmath>
#include <vector>

using namespace wasapi;

int main() {
    std::cout << "==================================================" << std::endl;
    std::cout << "    WASAPI Full-Duplex Echo Test" << std::endl;
    std::cout << "==================================================" << std::endl;
    
    try {
        // Enumerate devices
        DeviceEnumerator enumerator;
        
        auto defaultMic = enumerator.getDefaultDevice(DeviceType::Capture);
        auto defaultSpeaker = enumerator.getDefaultDevice(DeviceType::Playback);
        
        std::wcout << L"\nMicrophone: " << defaultMic.name << std::endl;
        std::wcout << L"Speaker: " << defaultSpeaker.name << std::endl;
        
        // Configure capture (microphone)
        DeviceConfig captureConfig;
        captureConfig.deviceId = L"default";
        captureConfig.sampleRateHz = 48000;
        captureConfig.channelCount = 1;  // Mono microphone
        captureConfig.format = AudioFormat::Float32;
        captureConfig.bufferSizeMs = 10;
        captureConfig.deviceType = DeviceType::Capture;
        
        // Configure playback (speakers)
        DeviceConfig playbackConfig;
        playbackConfig.deviceId = L"default";
        playbackConfig.sampleRateHz = 48000;
        playbackConfig.channelCount = 2;  // Stereo speakers
        playbackConfig.format = AudioFormat::Float32;
        playbackConfig.bufferSizeMs = 10;
        playbackConfig.deviceType = DeviceType::Playback;
        
        std::cout << "\nConfiguration:" << std::endl;
        std::cout << "  Microphone: 48kHz, Mono" << std::endl;
        std::cout << "  Speakers: 48kHz, Stereo" << std::endl;
        std::cout << "  Buffer Size: 10ms (low latency)" << std::endl;
        
        // Create devices
        std::cout << "\nCreating devices..." << std::endl;
        auto capture = Device::create(captureConfig);
        auto playback = Device::create(playbackConfig);
        
        // Single-producer/single-consumer ring buffer between audio threads.
        constexpr size_t bufferCapacity = 1U << 17;
        constexpr size_t bufferMask = bufferCapacity - 1;
        std::vector<float> audioBuffer(bufferCapacity, 0.0f);
        std::atomic<uint64_t> writeIndex{0};
        std::atomic<uint64_t> readIndex{0};
        
        // Statistics
        size_t framesCapture = 0;
        size_t framesPlayback = 0;
        size_t droppedCaptureSamples = 0;
        
        // Capture callback writes without blocking the real-time thread.
        capture->setCallback([&](float* data, uint32_t frames) {
            const uint64_t write = writeIndex.load(std::memory_order_relaxed);
            const uint64_t read = readIndex.load(std::memory_order_acquire);
            const size_t bufferedSamples = static_cast<size_t>(write - read);
            const size_t availableSamples = bufferCapacity - bufferedSamples;
            const size_t copiedSamples = std::min<size_t>(frames, availableSamples);

            for (size_t i = 0; i < copiedSamples; ++i) {
                audioBuffer[(write + i) & bufferMask] = data[i];
            }
            writeIndex.store(write + copiedSamples, std::memory_order_release);
            droppedCaptureSamples += static_cast<size_t>(frames) - copiedSamples;
            framesCapture += frames;
        });
        
        // Playback callback consumes available samples and fills underruns with silence.
        playback->setCallback([&](float* data, uint32_t frames) {
            const uint64_t read = readIndex.load(std::memory_order_relaxed);
            const uint64_t write = writeIndex.load(std::memory_order_acquire);
            const size_t availableSamples = static_cast<size_t>(write - read);
            const size_t copiedSamples = std::min<size_t>(frames, availableSamples);

            for (size_t i = 0; i < frames; ++i) {
                const float sample = i < copiedSamples
                    ? audioBuffer[(read + i) & bufferMask]
                    : 0.0f;
                data[i * 2] = sample;
                data[i * 2 + 1] = sample;
            }
            readIndex.store(read + copiedSamples, std::memory_order_release);
            framesPlayback += frames;
        });
        
        // Start both devices
        std::cout << "Starting capture..." << std::endl;
        capture->start();
        
        std::cout << "Starting playback..." << std::endl;
        playback->start();
        
        std::cout << "\n🎤 ECHO TEST ACTIVE 🔊" << std::endl;
        std::cout << "Speak into your microphone and hear yourself!" << std::endl;
        std::cout << "\nNote: If you hear feedback/squealing:" << std::endl;
        std::cout << "  - Use headphones" << std::endl;
        std::cout << "  - Reduce speaker volume" << std::endl;
        std::cout << "  - Move microphone away from speakers" << std::endl;
        std::cout << "\nPress Enter to stop..." << std::endl;
        std::cin.get();
        
        // Stop devices
        capture->stop();
        playback->stop();
        
        // Show statistics
        std::cout << "\n==================================================" << std::endl;
        std::cout << "Echo Test Statistics:" << std::endl;
        std::cout << "==================================================" << std::endl;
        std::cout << "  Frames Captured: " << framesCapture << std::endl;
        std::cout << "  Frames Played: " << framesPlayback << std::endl;
        
        double durationCapture = static_cast<double>(framesCapture) / captureConfig.sampleRateHz;
        double durationPlayback = static_cast<double>(framesPlayback) / playbackConfig.sampleRateHz;
        
        std::cout << "  Duration (Capture): " << std::fixed << std::setprecision(2)
                  << durationCapture << " seconds" << std::endl;
        std::cout << "  Duration (Playback): " << std::fixed << std::setprecision(2)
                  << durationPlayback << " seconds" << std::endl;
        
        const size_t bufferFill = static_cast<size_t>(
            writeIndex.load(std::memory_order_acquire) -
            readIndex.load(std::memory_order_acquire));
        
        std::cout << "  Buffer Fill: " << bufferFill << " samples ("
                  << std::fixed << std::setprecision(1)
                  << (bufferFill * 1000.0 / captureConfig.sampleRateHz) << " ms)" << std::endl;
        std::cout << "  Dropped Capture Samples: " << droppedCaptureSamples << std::endl;
        
        std::cout << "\n✅ Echo test completed successfully!" << std::endl;
        std::cout << "\nUse Cases for Full-Duplex:" << std::endl;
        std::cout << "  - VoIP/Video calling applications" << std::endl;
        std::cout << "  - Voice chat in games" << std::endl;
        std::cout << "  - Audio effects processing" << std::endl;
        std::cout << "  - Karaoke applications" << std::endl;
        std::cout << "  - Real-time audio analysis" << std::endl;
        
    } catch (const WasapiException& e) {
        std::cout << "\n❌ Error: " << e.what() << std::endl;
        return 1;
    }
    
    return 0;
}

