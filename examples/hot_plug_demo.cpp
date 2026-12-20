/***************************************************************************
 * WASAPI Example: Hot-Plug Device Monitoring
 *
 * Demonstrates DeviceWatcher for real-time audio endpoint change detection
 * with full DeviceChangeInfo metadata (type, role, state, endpoint ID).
 * Run this, then plug/unplug headphones or change the Windows default device.
 ***************************************************************************/

#include <wasapi/device_watcher.h>
#include <atomic>
#include <chrono>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> running{true};
std::mutex queueMutex;
std::vector<wasapi::DeviceChangeInfo> pendingChanges;

const char* eventName(wasapi::DeviceEvent event) noexcept {
    switch (event) {
        case wasapi::DeviceEvent::Added:          return "ADDED";
        case wasapi::DeviceEvent::Removed:        return "REMOVED";
        case wasapi::DeviceEvent::DefaultChanged: return "DEFAULT_CHANGED";
        case wasapi::DeviceEvent::StateChanged:   return "STATE_CHANGED";
        default:                                  return "UNKNOWN";
    }
}

const char* deviceTypeName(wasapi::DeviceType type) noexcept {
    switch (type) {
        case wasapi::DeviceType::Playback: return "Playback";
        case wasapi::DeviceType::Capture:  return "Capture";
        case wasapi::DeviceType::Loopback: return "Loopback";
        default:                           return "Unknown";
    }
}

const char* roleName(wasapi::DeviceRole role) noexcept {
    switch (role) {
        case wasapi::DeviceRole::Console:        return "Console";
        case wasapi::DeviceRole::Multimedia:     return "Multimedia";
        case wasapi::DeviceRole::Communications: return "Communications";
        default:                                 return "Unknown";
    }
}

const char* stateName(wasapi::DeviceState state) noexcept {
    switch (state) {
        case wasapi::DeviceState::Active:     return "Active";
        case wasapi::DeviceState::Disabled:   return "Disabled";
        case wasapi::DeviceState::NotPresent: return "NotPresent";
        case wasapi::DeviceState::Unplugged:  return "Unplugged";
        default:                              return "Unknown";
    }
}

} // namespace

int main() {
    std::cout << "WASAPI Hot-Plug Monitor\n";
    std::cout << "Watching for audio device changes...\n";
    std::cout << "Plug/unplug devices or change Windows default. Press Enter to quit.\n\n";

    try {
        // Keep the Windows notification callback fast and non-blocking: enqueue and print on main thread.
        wasapi::DeviceWatcher watcher([](const wasapi::DeviceChangeInfo& info) {
            std::lock_guard<std::mutex> lock(queueMutex);
            pendingChanges.push_back(info);
        });

        std::thread inputThread([] {
            std::cin.get();
            running.store(false, std::memory_order_release);
        });

        std::vector<wasapi::DeviceChangeInfo> batch;
        while (running.load(std::memory_order_acquire)) {
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                batch.swap(pendingChanges);
            }

            for (const auto& info : batch) {
                std::cout << '[' << eventName(info.event) << "] ";
                if (info.event == wasapi::DeviceEvent::DefaultChanged) {
                    std::cout << "type=" << deviceTypeName(info.affectedType)
                              << " role=" << roleName(info.affectedRole) << ' ';
                } else if (info.event == wasapi::DeviceEvent::StateChanged) {
                    std::cout << "state=" << stateName(info.newState) << ' ';
                }
                std::wcout << L"id=" << info.deviceId << L'\n';
            }
            batch.clear();

            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        inputThread.join();
        watcher.stop();
    } catch (const wasapi::WasapiException& e) {
        std::cerr << "WASAPI Error: " << e.what() << "\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
