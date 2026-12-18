#include <wasapi/types.h>

int main() {
    wasapi::DeviceConfig config;
    if (!config.isValid()) {
        return 1;
    }

    config.deviceId.clear();
    if (config.isValid()) {
        return 1;
    }

    config.deviceId = L"default";
    config.format = static_cast<wasapi::AudioFormat>(255);
    if (config.isValid()) {
        return 1;
    }
    if (wasapi::getFormatSizeBytes(config.format) != 0) {
        return 1;
    }

    config.format = wasapi::AudioFormat::Float32;
    config.deviceType = static_cast<wasapi::DeviceType>(255);
    if (config.isValid()) {
        return 1;
    }

    config.deviceType = wasapi::DeviceType::Playback;
    config.shareMode = static_cast<wasapi::ShareMode>(255);
    if (config.isValid()) {
        return 1;
    }

    return 0;
}
