#include <wasapi/types.h>
#include <iostream>

namespace {

bool expect(bool condition, const char* msg) {
    if (!condition) {
        std::cerr << "FAIL: " << msg << "\n";
        return false;
    }
    return true;
}

} // namespace

int main() {
    using namespace wasapi;
    bool ok = true;

    DeviceConfig config;
    ok &= expect(config.isValid(), "Default DeviceConfig must be valid");
    ok &= expect(config.requestedFormat().effectiveChannelMask() == ChannelMask::Stereo,
                 "Default stereo channel mask");

    // Empty deviceId rejected
    config.deviceId.clear();
    ok &= expect(!config.isValid(), "Empty deviceId must be invalid");
    config.deviceId = L"default";

    // Invalid format enum rejected
    config.format = static_cast<AudioFormat>(255);
    ok &= expect(!config.isValid(), "Unknown AudioFormat must be invalid");
    ok &= expect(getFormatSizeBytes(config.format) == 0, "Unknown format size == 0");
    ok &= expect(getFormatValidBits(config.format) == 0, "Unknown format valid bits == 0");

    // All 5 valid formats report exact sizes & bit depths
    ok &= expect(getFormatSizeBytes(AudioFormat::Float32) == 4 && getFormatValidBits(AudioFormat::Float32) == 32, "Float32");
    ok &= expect(getFormatSizeBytes(AudioFormat::Int16) == 2 && getFormatValidBits(AudioFormat::Int16) == 16, "Int16");
    ok &= expect(getFormatSizeBytes(AudioFormat::Int24) == 4 && getFormatValidBits(AudioFormat::Int24) == 24, "Int24");
    ok &= expect(getFormatSizeBytes(AudioFormat::Int24Packed) == 3 && getFormatValidBits(AudioFormat::Int24Packed) == 24, "Int24Packed");
    ok &= expect(getFormatSizeBytes(AudioFormat::Int32) == 4 && getFormatValidBits(AudioFormat::Int32) == 32, "Int32");

    // Invalid DeviceType / ShareMode / DeviceRole rejected
    config.format = AudioFormat::Float32;
    config.deviceType = static_cast<DeviceType>(255);
    ok &= expect(!config.isValid(), "Invalid DeviceType rejected");
    config.deviceType = DeviceType::Playback;

    config.shareMode = static_cast<ShareMode>(255);
    ok &= expect(!config.isValid(), "Invalid ShareMode rejected");
    config.shareMode = ShareMode::Shared;

    config.deviceRole = static_cast<DeviceRole>(255);
    ok &= expect(!config.isValid(), "Invalid DeviceRole rejected");
    config.deviceRole = DeviceRole::Console;

    // Loopback + Exclusive must be rejected (WASAPI invariant)
    config.deviceType = DeviceType::Loopback;
    config.shareMode  = ShareMode::Exclusive;
    ok &= expect(!config.isValid(), "Loopback + Exclusive must be rejected");
    config.shareMode = ShareMode::Shared;
    ok &= expect(config.isValid(), "Loopback + Shared must be valid");

    // RateAdjust only allowed for Shared Playback
    config.deviceType       = DeviceType::Capture;
    config.enableRateAdjust = true;
    ok &= expect(!config.isValid(), "RateAdjust on Capture must be rejected");
    config.deviceType = DeviceType::Playback;
    config.shareMode  = ShareMode::Exclusive;
    ok &= expect(!config.isValid(), "RateAdjust on Exclusive must be rejected");
    config.shareMode = ShareMode::Shared;
    ok &= expect(config.isValid(), "RateAdjust on Shared Playback must be valid");
    config.enableRateAdjust = false;

    // Channel mask popcount must match channelCount when non-zero
    config.channelCount = 2;
    config.channelMask  = ChannelMask::Mono;
    ok &= expect(!config.isValid(), "Mismatched channelMask popcount must be rejected");
    config.channelMask = ChannelMask::Stereo;
    ok &= expect(config.isValid(), "Matching stereo channelMask must be valid");

    // Channel mask edge case: 32 channels (no UB shift)
    ok &= expect(defaultChannelMask(32) == 0xFFFFFFFFU, "32-channel mask == 0xFFFFFFFF");
    ok &= expect(defaultChannelMask(6) == ChannelMask::Surround51, "5.1 channel mask");
    ok &= expect(defaultChannelMask(8) == ChannelMask::Surround71, "7.1 channel mask");

    // High-res sample rates up to 384 kHz supported
    config.channelMask  = 0;
    config.sampleRateHz = 384000;
    ok &= expect(config.isValid(), "384 kHz sample rate valid");
    config.sampleRateHz = 400000;
    ok &= expect(!config.isValid(), "400 kHz sample rate invalid");
    config.sampleRateHz = 48000;

    // Exact bufferSizeFrames validation
    config.bufferSizeFrames = 256;
    ok &= expect(config.isValid(), "256 exact buffer frames valid");
    config.bufferSizeFrames = 48000 * 3;
    ok &= expect(!config.isValid(), "Excessive exact buffer frames invalid");

    if (!ok) {
        return 1;
    }
    std::cout << "All public type validation tests passed.\n";
    return 0;
}
