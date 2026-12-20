/***************************************************************************
 * WASAPI - Format Converter Unit Tests
 *
 * Tests Int16, Int24 (S24_32LE), Int24Packed (S24_3LE), and Int32
 * round-trip precision, clamping, saturation, and NaN/Inf safety.
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include "format_converter.h"
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <vector>

using namespace wasapi::internal;

namespace {

void generateTestSignal(std::vector<float>& buffer, float frequency, int sampleRate) {
    const float omega = 2.0f * 3.14159265f * frequency / static_cast<float>(sampleRate);
    for (size_t i = 0; i < buffer.size(); ++i) {
        buffer[i] = std::sin(omega * static_cast<float>(i)) * 0.8f;
    }
}

float calculateRmsError(const float* a, const float* b, size_t count) {
    double sumSquares = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const double diff = static_cast<double>(a[i]) - static_cast<double>(b[i]);
        sumSquares += diff * diff;
    }
    return static_cast<float>(std::sqrt(sumSquares / static_cast<double>(count)));
}

bool testInt16() {
    constexpr size_t n = 48000;
    std::vector<float> original(n), reconstructed(n);
    std::vector<int16_t> pcm(n);
    generateTestSignal(original, 440.0f, 48000);

    AudioFormatConverter::float32ToInt16(original.data(), pcm.data(), n);
    AudioFormatConverter::int16ToFloat32(pcm.data(), reconstructed.data(), n);
    const float rms = calculateRmsError(original.data(), reconstructed.data(), n);
    std::cout << "  Int16 RMS Error:       " << std::fixed << std::setprecision(8) << rms << "\n";
    return rms < 0.0001f;
}

bool testInt24() {
    constexpr size_t n = 48000;
    std::vector<float> original(n), reconstructed(n);
    std::vector<int32_t> pcm(n);
    generateTestSignal(original, 440.0f, 48000);

    AudioFormatConverter::float32ToInt24(original.data(), pcm.data(), n);
    AudioFormatConverter::int24ToFloat32(pcm.data(), reconstructed.data(), n);
    const float rms = calculateRmsError(original.data(), reconstructed.data(), n);
    std::cout << "  Int24 RMS Error:       " << std::fixed << std::setprecision(8) << rms << "\n";
    return rms < 0.000001f;
}

bool testInt24Packed() {
    constexpr size_t n = 48000;
    std::vector<float> original(n), reconstructed(n);
    std::vector<uint8_t> pcm(n * 3U);
    generateTestSignal(original, 440.0f, 48000);

    AudioFormatConverter::float32ToInt24Packed(original.data(), pcm.data(), n);
    AudioFormatConverter::int24PackedToFloat32(pcm.data(), reconstructed.data(), n);
    const float rms = calculateRmsError(original.data(), reconstructed.data(), n);
    std::cout << "  Int24Packed RMS Error: " << std::fixed << std::setprecision(8) << rms << "\n";
    return rms < 0.000001f;
}

bool testInt32() {
    constexpr size_t n = 48000;
    std::vector<float> original(n), reconstructed(n);
    std::vector<int32_t> pcm(n);
    generateTestSignal(original, 440.0f, 48000);

    AudioFormatConverter::float32ToInt32(original.data(), pcm.data(), n);
    AudioFormatConverter::int32ToFloat32(pcm.data(), reconstructed.data(), n);
    const float rms = calculateRmsError(original.data(), reconstructed.data(), n);
    std::cout << "  Int32 RMS Error:       " << std::fixed << std::setprecision(8) << rms << "\n";
    return rms < 0.0000001f;
}

bool testEdgeCases() {
    bool ok = true;

    // Clamping & endpoints for Int16
    {
        const float input[] = {-1.5f, -1.0f, 0.0f, 1.0f, 1.5f};
        int16_t out[5]{};
        AudioFormatConverter::float32ToInt16(input, out, 5);
        ok &= (out[0] == -32768 && out[1] == -32768 && out[2] == 0 && out[3] == 32767 && out[4] == 32767);
    }

    // Full-scale endpoints for Int24 & Int32
    {
        const float input[] = {-1.0f, 0.0f, 1.0f};
        int32_t int24[3]{};
        int32_t int32[3]{};
        AudioFormatConverter::float32ToInt24(input, int24, 3);
        AudioFormatConverter::float32ToInt32(input, int32, 3);

        ok &= (int24[0] == static_cast<int32_t>(0x80000000U) &&
               int24[1] == 0 &&
               int24[2] == static_cast<int32_t>(0x7FFFFF00U));
        ok &= (int32[0] == std::numeric_limits<int32_t>::min() &&
               int32[1] == 0 &&
               int32[2] == std::numeric_limits<int32_t>::max());
    }

    // Packed 24-bit exact byte encoding (S24_3LE)
    {
        const float input[] = {-1.0f, 0.0f, 1.0f};
        uint8_t packed[9]{};
        AudioFormatConverter::float32ToInt24Packed(input, packed, 3);
        // -8388608 = 0x800000 -> LE bytes: 0x00, 0x00, 0x80
        //        0 = 0x000000 -> LE bytes: 0x00, 0x00, 0x00
        // +8388607 = 0x7FFFFF -> LE bytes: 0xFF, 0xFF, 0x7F
        ok &= (packed[0] == 0x00 && packed[1] == 0x00 && packed[2] == 0x80);
        ok &= (packed[3] == 0x00 && packed[4] == 0x00 && packed[5] == 0x00);
        ok &= (packed[6] == 0xFF && packed[7] == 0xFF && packed[8] == 0x7F);

        float decoded[3]{};
        AudioFormatConverter::int24PackedToFloat32(packed, decoded, 3);
        ok &= (decoded[0] == -1.0f && decoded[1] == 0.0f && std::abs(decoded[2] - 1.0f) < 1e-6f);
    }

    // Non-finite inputs (NaN, +Inf, -Inf)
    {
        const float input[] = {
            std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity()
        };
        int16_t out16[3]{};
        int32_t out24[3]{};
        uint8_t out24p[9]{};
        int32_t out32[3]{};
        AudioFormatConverter::float32ToInt16(input, out16, 3);
        AudioFormatConverter::float32ToInt24(input, out24, 3);
        AudioFormatConverter::float32ToInt24Packed(input, out24p, 3);
        AudioFormatConverter::float32ToInt32(input, out32, 3);

        ok &= (out16[0] == 0 && out16[1] == 32767 && out16[2] == -32768);
        ok &= (out24[0] == 0 && out24[1] == static_cast<int32_t>(0x7FFFFF00U) &&
               out24[2] == static_cast<int32_t>(0x80000000U));
        ok &= (out24p[0] == 0 && out24p[1] == 0 && out24p[2] == 0);
        ok &= (out32[0] == 0 && out32[1] == std::numeric_limits<int32_t>::max() &&
               out32[2] == std::numeric_limits<int32_t>::min());
    }

    return ok;
}

} // namespace

int main() {
    bool allPassed = true;
    allPassed &= testInt16();
    allPassed &= testInt24();
    allPassed &= testInt24Packed();
    allPassed &= testInt32();
    allPassed &= testEdgeCases();

    std::cout << (allPassed ? "All format converter tests passed.\n"
                            : "Format converter tests FAILED.\n");
    return allPassed ? 0 : 1;
}
