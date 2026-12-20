/***************************************************************************
 * WASAPI Example - Device Enumeration & Capability Inspection
 *
 * Lists all active playback and capture endpoints along with their native
 * mix format and IAudioClient3 shared-mode period capabilities.
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/device_enumerator.h>
#include <iomanip>
#include <iostream>

int main() {
    try {
        using namespace wasapi;

        std::wcout << L"=== WASAPI Device Enumeration & Capabilities ===\n\n";
        DeviceEnumerator enumerator;

        auto printSection = [&](const wchar_t* title, DeviceType type) {
            std::wcout << title << L":\n";
            std::wcout << L"-----------------------------------------\n";
            const auto devices = enumerator.enumerateDevices(type);
            if (devices.empty()) {
                std::wcout << L"  No devices found.\n\n";
                return;
            }
            for (size_t i = 0; i < devices.size(); ++i) {
                const auto& device = devices[i];
                std::wcout << L"  [" << i << L"] " << device.name
                           << (device.isDefault ? L" (DEFAULT)" : L"") << L"\n"
                           << L"      ID: " << device.id << L"\n";
                try {
                    const auto caps = enumerator.getDeviceCapabilities(device.id, type);
                    std::cout << "      Mix Format: " << caps.mixFormat.sampleRateHz << " Hz, "
                              << caps.mixFormat.channelCount << " ch, "
                              << getFormatName(caps.mixFormat.format)
                              << " (mask=0x" << std::hex << caps.mixFormat.effectiveChannelMask()
                              << std::dec << ")\n";
                    if (caps.sharedDefaultPeriodFrames > 0) {
                        std::cout << "      Shared Period: default=" << caps.sharedDefaultPeriodFrames
                                  << " fr, min=" << caps.sharedMinPeriodFrames
                                  << " fr, max=" << caps.sharedMaxPeriodFrames
                                  << " fr, lowLatency="
                                  << (caps.supportsLowLatencyShared ? "yes" : "no") << "\n";
                    }
                } catch (const WasapiException&) {
                    std::cout << "      Capabilities: unavailable\n";
                }
            }
            std::wcout << L"\n";
        };

        printSection(L"PLAYBACK DEVICES", DeviceType::Playback);
        printSection(L"CAPTURE DEVICES", DeviceType::Capture);

        return 0;
    } catch (const wasapi::WasapiException& e) {
        std::cerr << "WASAPI Error: " << e.what() << "\n";
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
}
