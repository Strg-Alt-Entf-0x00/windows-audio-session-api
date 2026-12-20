#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Audio Format Converter (Internal)
 *
 * High-performance, zero-allocation sample conversion routines between
 * Float32 callback buffers and native WASAPI integer PCM buffers:
 * - Int16       <-> Float32 (16-bit signed PCM)
 * - Int24       <-> Float32 (24-bit signed PCM left-justified in 32-bit container)
 * - Int24Packed <-> Float32 (24-bit signed PCM packed in 3 bytes, S24_3LE)
 * - Int32       <-> Float32 (32-bit signed PCM)
 *
 * Thread-Safety: All functions are stateless and thread-safe.
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <bit>
#include <cstddef>
#include <cstdint>

namespace wasapi {
namespace internal {

class AudioFormatConverter {
public:
    static void int16ToFloat32(const int16_t* src, float* dst, size_t sampleCount) noexcept;
    static void float32ToInt16(const float* src, int16_t* dst, size_t sampleCount) noexcept;

    /// 24-bit signed PCM left-justified in 32-bit container (S24_32LE).
    static void int24ToFloat32(const int32_t* src, float* dst, size_t sampleCount) noexcept;
    static void float32ToInt24(const float* src, int32_t* dst, size_t sampleCount) noexcept;

    /// 24-bit signed PCM tightly packed in 3 bytes little-endian (S24_3LE).
    static void int24PackedToFloat32(const uint8_t* src, float* dst, size_t sampleCount) noexcept;
    static void float32ToInt24Packed(const float* src, uint8_t* dst, size_t sampleCount) noexcept;

    static void int32ToFloat32(const int32_t* src, float* dst, size_t sampleCount) noexcept;
    static void float32ToInt32(const float* src, int32_t* dst, size_t sampleCount) noexcept;

    /// Clamp finite samples to [-1.0f, 1.0f], map NaN to 0.0f, and saturate infinities.
    [[nodiscard]] static constexpr float clamp(float value) noexcept {
        const uint32_t bits = std::bit_cast<uint32_t>(value);
        const uint32_t magnitude = bits & 0x7FFFFFFFU;
        if (magnitude > 0x7F800000U) {
            return 0.0f; // NaN -> silence
        }
        if (magnitude >= 0x3F800000U) {
            return (bits & 0x80000000U) != 0U ? -1.0f : 1.0f;
        }
        return value;
    }

private:
    static constexpr float kInt16Scale    = 32768.0f;      // 2^15
    static constexpr float kInt24Scale    = 8388608.0f;    // 2^23
    static constexpr float kInt32Scale    = 2147483648.0f; // 2^31

    static constexpr float kInt16ScaleInv = 1.0f / kInt16Scale;
    static constexpr float kInt24ScaleInv = 1.0f / kInt24Scale;
    static constexpr float kInt32ScaleInv = 1.0f / kInt32Scale;
};

} // namespace internal
} // namespace wasapi
