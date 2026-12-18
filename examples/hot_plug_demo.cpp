/***************************************************************************
 * WASAPI Example: Hot-Plug Device Monitoring
 *
 * Demonstrates DeviceWatcher for real-time audio endpoint change detection.
 * Run this, then plug/unplug headphones or change the Windows default device.
 ***************************************************************************/

#include <wasapi/device_watcher.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>

namespace {

std::atomic<bool> running{true};
std::atomic<uint32_t> pendingEvents{0};

} // namespace

static const char* eventName(wasapi::DeviceEvent event) {
    switch (event) {
        case wasapi::DeviceEvent::Added:          return "ADDED";
        case wasapi::DeviceEvent::Removed:        return "REMOVED";
        case wasapi::DeviceEvent::DefaultChanged: return "DEFAULT_CHANGED";
        case wasapi::DeviceEvent::StateChanged:   return "STATE_CHANGED";
        default:                                  return "UNKNOWN";
    }
}

int main() {
    std::cout << "WASAPI Hot-Plug Monitor\n";
    std::cout << "Watching for audio device changes...\n";
    std::cout << "Plug/unplug devices or change Windows default. Press Enter to quit.\n\n";

    try {
        wasapi::DeviceWatcher watcher([](const wasapi::DeviceChangeInfo& info) {
            const auto eventIndex = static_cast<unsigned int>(info.event);
            if (eventIndex < 32) {
                pendingEvents.fetch_or(1U << eventIndex, std::memory_order_release);
            }
        });

        std::thread inputThread([] {
            std::cin.get();
            running.store(false, std::memory_order_release);
        });

        while (running.load(std::memory_order_acquire)) {
            const uint32_t events =
                pendingEvents.exchange(0, std::memory_order_acq_rel);
            for (unsigned int index = 0; index < 32; ++index) {
                if ((events & (1U << index)) != 0) {
                    std::cout << '['
                              << eventName(static_cast<wasapi::DeviceEvent>(index))
                              << "] Device change received\n";
                }
            }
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
