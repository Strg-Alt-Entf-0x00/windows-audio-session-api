/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Audio Format Converter Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "format_converter.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace wasapi {
namespace internal {

void AudioFormatConverter::int16ToFloat32(
    const int16_t* src, float* dst, size_t sampleCount) noexcept
{
    for (size_t i = 0; i < sampleCount; ++i) {
        dst[i] = static_cast<float>(src[i]) * kInt16ScaleInv;
    }
}

void AudioFormatConverter::float32ToInt16(
    const float* src, int16_t* dst, size_t sampleCount) noexcept
{
    for (size_t i = 0; i < sampleCount; ++i) {
        const float clamped = clamp(src[i]);
        const float scaled = clamped * (clamped < 0.0f ? 32768.0f : 32767.0f);
        dst[i] = static_cast<int16_t>(std::round(scaled));
    }
}

void AudioFormatConverter::int24ToFloat32(
    const int32_t* src, float* dst, size_t sampleCount) noexcept
{
    // C++20 guarantees two's-complement arithmetic right shift for signed int32_t.
    for (size_t i = 0; i < sampleCount; ++i) {
        const int32_t value = src[i] >> 8;
        dst[i] = static_cast<float>(value) * kInt24ScaleInv;
    }
}

void AudioFormatConverter::float32ToInt24(
    const float* src, int32_t* dst, size_t sampleCount) noexcept
{
    for (size_t i = 0; i < sampleCount; ++i) {
        const float clamped = clamp(src[i]);
        const double scaled = static_cast<double>(clamped) *
            (clamped < 0.0f ? 8388608.0 : 8388607.0);
        const int32_t value = std::clamp(
            static_cast<int32_t>(std::round(scaled)), -8388608, 8388607);
        dst[i] = static_cast<int32_t>(static_cast<uint32_t>(value) << 8);
    }
}

void AudioFormatConverter::int24PackedToFloat32(
    const uint8_t* src, float* dst, size_t sampleCount) noexcept
{
    for (size_t i = 0; i < sampleCount; ++i) {
        const size_t offset = i * 3U;
        const uint32_t packed =
            (static_cast<uint32_t>(src[offset + 0U]) << 8) |
            (static_cast<uint32_t>(src[offset + 1U]) << 16) |
            (static_cast<uint32_t>(src[offset + 2U]) << 24);
        const int32_t value = static_cast<int32_t>(packed) >> 8;
        dst[i] = static_cast<float>(value) * kInt24ScaleInv;
    }
}

void AudioFormatConverter::float32ToInt24Packed(
    const float* src, uint8_t* dst, size_t sampleCount) noexcept
{
    for (size_t i = 0; i < sampleCount; ++i) {
        const float clamped = clamp(src[i]);
        const double scaled = static_cast<double>(clamped) *
            (clamped < 0.0f ? 8388608.0 : 8388607.0);
        const int32_t value = std::clamp(
            static_cast<int32_t>(std::round(scaled)), -8388608, 8388607);
        const uint32_t u = static_cast<uint32_t>(value);
        const size_t offset = i * 3U;
        dst[offset + 0U] = static_cast<uint8_t>(u & 0xFFU);
        dst[offset + 1U] = static_cast<uint8_t>((u >> 8) & 0xFFU);
        dst[offset + 2U] = static_cast<uint8_t>((u >> 16) & 0xFFU);
    }
}

void AudioFormatConverter::int32ToFloat32(
    const int32_t* src, float* dst, size_t sampleCount) noexcept
{
    for (size_t i = 0; i < sampleCount; ++i) {
        dst[i] = static_cast<float>(src[i]) * kInt32ScaleInv;
    }
}

void AudioFormatConverter::float32ToInt32(
    const float* src, int32_t* dst, size_t sampleCount) noexcept
{
    constexpr double kMinInt32 = static_cast<double>(std::numeric_limits<int32_t>::min());
    constexpr double kMaxInt32 = static_cast<double>(std::numeric_limits<int32_t>::max());

    for (size_t i = 0; i < sampleCount; ++i) {
        const float clamped = clamp(src[i]);
        const double scaled = static_cast<double>(clamped) *
            (clamped < 0.0f ? 2147483648.0 : 2147483647.0);

        if (scaled <= kMinInt32) {
            dst[i] = std::numeric_limits<int32_t>::min();
        } else if (scaled >= kMaxInt32) {
            dst[i] = std::numeric_limits<int32_t>::max();
        } else {
            dst[i] = static_cast<int32_t>(std::round(scaled));
        }
    }
}

} // namespace internal
} // namespace wasapi
