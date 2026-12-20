/***************************************************************************
 * WASAPI Example - Session Events & Automatic Device Recovery
 *
 * Demonstrates:
 * - IAudioSessionEvents + DeviceWatcher integration
 * - StreamRecoveryPlanner deciding between reopen and default-device switch
 * - Device::reopen() / Device::switchDevice() live recovery
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/device.h>
#include <wasapi/device_watcher.h>
#include <wasapi/stream_recovery.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <queue>
#include <thread>

using namespace wasapi;

int main() {
    std::cout << "WASAPI Session Event & Recovery Monitor\n"
              << "Streaming silence on default playback device.\n"
              << "Unplug the device or change Windows default to test live recovery.\n"
              << "Press Enter to quit.\n\n";

    try {
        DeviceConfig config;
        config.deviceId     = L"default";
        config.deviceType   = DeviceType::Playback;
        config.sampleRateHz = 48000;
        config.channelCount = 2;
        config.bufferSizeMs = toMs(LatencyMode::Normal);

        auto device = Device::create(config);
        StreamRecoveryPlanner planner(
            config.deviceId,
            device->deviceInfo().id,
            config.deviceType,
            config.deviceRole);

        std::mutex eventMutex;
        std::queue<SessionEventInfo> sessionEvents;
        std::queue<DeviceChangeInfo> deviceEvents;

        device->setSessionEventCallback([&](const SessionEventInfo& info) {
            std::lock_guard<std::mutex> lock(eventMutex);
            sessionEvents.push(info);
        });

        DeviceWatcher watcher([&](const DeviceChangeInfo& info) {
            std::lock_guard<std::mutex> lock(eventMutex);
            deviceEvents.push(info);
        });

        device->setCallback([](float* buffer, uint32_t frameCount, const AudioCallbackInfo& info) {
            std::fill_n(buffer, static_cast<size_t>(frameCount) * info.channelCount, 0.0f);
        });

        device->start();

        std::atomic<bool> running{true};
        std::thread inputThread([&]() {
            std::cin.get();
            running.store(false, std::memory_order_release);
        });

        auto executeRecovery = [&](const RecoveryDecision& decision) {
            if (decision.action == RecoveryAction::None ||
                decision.action == RecoveryAction::GiveUp)
            {
                return;
            }
            if (decision.delayMs > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(decision.delayMs));
            }
            try {
                if (decision.action == RecoveryAction::SwitchToDefaultDevice) {
                    std::cout << "\n  [RECOVERY] Switching to default endpoint...\n";
                    device->switchDevice(L"default", true);
                } else if (decision.action == RecoveryAction::ReopenSameDevice) {
                    std::cout << "\n  [RECOVERY] Reopening endpoint...\n";
                    device->reopen(true);
                } else if (decision.action == RecoveryAction::ResetStream) {
                    device->reset();
                }
                planner.onStreamRecovered(device->deviceInfo().id);
                std::wcout << L"  [RECOVERY] Active on: " << device->deviceInfo().name << L"\n";
            } catch (const WasapiException& err) {
                std::cerr << "\n  [RECOVERY] Attempt failed: " << err.what() << "\n";
                (void)planner.onRecoveryFailed(decision.action, decision.targetDeviceId);
            }
        };

        while (running.load(std::memory_order_acquire)) {
            std::queue<SessionEventInfo> localSessions;
            std::queue<DeviceChangeInfo> localDevices;
            {
                std::lock_guard<std::mutex> lock(eventMutex);
                std::swap(localSessions, sessionEvents);
                std::swap(localDevices, deviceEvents);
            }

            while (!localSessions.empty()) {
                const auto evt = localSessions.front();
                localSessions.pop();
                executeRecovery(planner.onSessionEvent(evt));
            }
            while (!localDevices.empty()) {
                const auto chg = localDevices.front();
                localDevices.pop();
                executeRecovery(planner.onDeviceChange(chg));
            }

            const auto pos   = device->getPosition();
            const auto stats = device->getStatistics();
            std::cout << "\r  Pos: " << std::fixed << std::setprecision(2) << pos.seconds
                      << " s | Underruns: " << stats.underrunCount
                      << " | Healthy: " << (device->isStreamHealthy() ? "yes" : "no")
                      << "   " << std::flush;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }

        std::cout << "\n";
        watcher.stop();
        device->stop();
        inputThread.join();
        return 0;
    } catch (const WasapiException& e) {
        std::cerr << "WASAPI Error: " << e.what() << "\n";
        return 1;
    }
}
