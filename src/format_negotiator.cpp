/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Win32 WASAPI Format Negotiator Implementation
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "format_negotiator.h"
#include <cstring>

namespace wasapi {
namespace internal {

namespace {

[[nodiscard]] AUDCLNT_SHAREMODE toAudclntShareMode(ShareMode mode) noexcept {
    return (mode == ShareMode::Exclusive)
        ? AUDCLNT_SHAREMODE_EXCLUSIVE
        : AUDCLNT_SHAREMODE_SHARED;
}

} // namespace

WAVEFORMATEXTENSIBLE FormatNegotiator::toWaveFormatExtensible(
    const AudioStreamFormat& format) noexcept
{
    WAVEFORMATEXTENSIBLE wfex{};
    wfex.Format.wFormatTag      = WAVE_FORMAT_EXTENSIBLE;
    wfex.Format.nChannels       = format.channelCount;
    wfex.Format.nSamplesPerSec  = format.sampleRateHz;
    wfex.Format.cbSize          =
        static_cast<WORD>(sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX));
    wfex.dwChannelMask          = static_cast<DWORD>(format.effectiveChannelMask());

    switch (format.format) {
        case AudioFormat::Float32:
            wfex.Format.wBitsPerSample       = 32;
            wfex.Samples.wValidBitsPerSample = 32;
            wfex.SubFormat                   = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
            break;

        case AudioFormat::Int32:
            wfex.Format.wBitsPerSample       = 32;
            wfex.Samples.wValidBitsPerSample = 32;
            wfex.SubFormat                   = KSDATAFORMAT_SUBTYPE_PCM;
            break;

        case AudioFormat::Int24:
            wfex.Format.wBitsPerSample       = 32;
            wfex.Samples.wValidBitsPerSample = 24;
            wfex.SubFormat                   = KSDATAFORMAT_SUBTYPE_PCM;
            break;

        case AudioFormat::Int24Packed:
            wfex.Format.wBitsPerSample       = 24;
            wfex.Samples.wValidBitsPerSample = 24;
            wfex.SubFormat                   = KSDATAFORMAT_SUBTYPE_PCM;
            break;

        case AudioFormat::Int16:
            wfex.Format.wBitsPerSample       = 16;
            wfex.Samples.wValidBitsPerSample = 16;
            wfex.SubFormat                   = KSDATAFORMAT_SUBTYPE_PCM;
            break;
    }

    wfex.Format.nBlockAlign     = static_cast<WORD>((wfex.Format.wBitsPerSample / 8U) * wfex.Format.nChannels);
    wfex.Format.nAvgBytesPerSec = wfex.Format.nSamplesPerSec * wfex.Format.nBlockAlign;
    return wfex;
}

std::optional<WAVEFORMATEX> FormatNegotiator::toLegacyWaveFormatEx(
    const AudioStreamFormat& format) noexcept
{
    if (format.channelCount < 1 || format.channelCount > 2) {
        return std::nullopt;
    }

    WAVEFORMATEX wfx{};
    wfx.nChannels      = format.channelCount;
    wfx.nSamplesPerSec = format.sampleRateHz;
    wfx.cbSize         = 0;

    if (format.format == AudioFormat::Int16) {
        wfx.wFormatTag     = WAVE_FORMAT_PCM;
        wfx.wBitsPerSample = 16;
    } else if (format.format == AudioFormat::Int24Packed) {
        wfx.wFormatTag     = WAVE_FORMAT_PCM;
        wfx.wBitsPerSample = 24;
    } else if (format.format == AudioFormat::Float32) {
        wfx.wFormatTag     = WAVE_FORMAT_IEEE_FLOAT;
        wfx.wBitsPerSample = 32;
    } else {
        return std::nullopt;
    }

    wfx.nBlockAlign     = static_cast<WORD>((wfx.wBitsPerSample / 8U) * wfx.nChannels);
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
    return wfx;
}

std::optional<AudioStreamFormat> FormatNegotiator::fromWaveFormat(
    const WAVEFORMATEX* format) noexcept
{
    if (!format || format->nChannels == 0 || format->nSamplesPerSec == 0) {
        return std::nullopt;
    }

    AudioStreamFormat out;
    out.sampleRateHz = format->nSamplesPerSec;
    out.channelCount = format->nChannels;
    out.channelMask  = defaultChannelMask(format->nChannels);

    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        format->cbSize >= (sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)))
    {
        const auto* wfex = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
        if (wfex->dwChannelMask != 0U &&
            std::popcount(static_cast<uint32_t>(wfex->dwChannelMask)) == format->nChannels)
        {
            out.channelMask = static_cast<uint32_t>(wfex->dwChannelMask);
        }

        if (wfex->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) {
            if (wfex->Format.wBitsPerSample != 32) {
                return std::nullopt;
            }
            out.format = AudioFormat::Float32;
        } else if (wfex->SubFormat == KSDATAFORMAT_SUBTYPE_PCM) {
            if (wfex->Format.wBitsPerSample == 16) {
                out.format = AudioFormat::Int16;
            } else if (wfex->Format.wBitsPerSample == 24) {
                out.format = AudioFormat::Int24Packed;
            } else if (wfex->Format.wBitsPerSample == 32) {
                if (wfex->Samples.wValidBitsPerSample == 24) {
                    out.format = AudioFormat::Int24;
                } else if (wfex->Samples.wValidBitsPerSample == 32 ||
                           wfex->Samples.wValidBitsPerSample == 0) {
                    out.format = AudioFormat::Int32;
                } else {
                    return std::nullopt;
                }
            } else {
                return std::nullopt;
            }
        } else {
            return std::nullopt;
        }
    } else if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        if (format->wBitsPerSample != 32) {
            return std::nullopt;
        }
        out.format = AudioFormat::Float32;
    } else if (format->wFormatTag == WAVE_FORMAT_PCM) {
        if (format->wBitsPerSample == 16) {
            out.format = AudioFormat::Int16;
        } else if (format->wBitsPerSample == 24) {
            out.format = AudioFormat::Int24Packed;
        } else if (format->wBitsPerSample == 32) {
            out.format = AudioFormat::Int32;
        } else {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }

    return out.isValid() ? std::optional<AudioStreamFormat>(out) : std::nullopt;
}

AudioStreamFormat FormatNegotiator::getMixFormat(
    const Microsoft::WRL::ComPtr<IAudioClient3>& audioClient)
{
    if (!audioClient) {
        throw WasapiException(ErrorCode::NotInitialized, "Audio client is null");
    }

    WAVEFORMATEX* rawMix = nullptr;
    const HRESULT hr = audioClient->GetMixFormat(&rawMix);
    WASAPI_CHECK_HR(hr, "Failed to query endpoint mix format");

    const auto parsed = fromWaveFormat(rawMix);
    CoTaskMemFree(rawMix);

    if (!parsed) {
        throw WasapiException(ErrorCode::InvalidFormat,
            "Endpoint mix format uses an unsupported sample representation");
    }
    return *parsed;
}

FormatProbeResult FormatNegotiator::probeFormat(
    const Microsoft::WRL::ComPtr<IAudioClient3>& audioClient,
    const AudioStreamFormat& candidate,
    ShareMode shareMode,
    bool* usedLegacyWaveFormatEx) noexcept
{
    if (usedLegacyWaveFormatEx) {
        *usedLegacyWaveFormatEx = false;
    }
    if (!audioClient || !candidate.isValid()) {
        return {};
    }

    const AUDCLNT_SHAREMODE audMode = toAudclntShareMode(shareMode);
    const WAVEFORMATEXTENSIBLE wfex = toWaveFormatExtensible(candidate);

    WAVEFORMATEX* closestMatch = nullptr;
    WAVEFORMATEX** closestPtr  = (shareMode == ShareMode::Shared) ? &closestMatch : nullptr;

    HRESULT hr = audioClient->IsFormatSupported(audMode, &wfex.Format, closestPtr);
    if (hr == S_OK) {
        if (closestMatch) CoTaskMemFree(closestMatch);
        return FormatProbeResult{FormatSupportStatus::Supported, std::nullopt};
    }

    // Some Windows drivers in Exclusive mode reject WAVEFORMATEXTENSIBLE for
    // 1-2 channel 16-bit/24-bit PCM or Float32 and require legacy WAVEFORMATEX.
    if (shareMode == ShareMode::Exclusive) {
        if (const auto legacy = toLegacyWaveFormatEx(candidate)) {
            const HRESULT legacyHr = audioClient->IsFormatSupported(audMode, &(*legacy), nullptr);
            if (legacyHr == S_OK) {
                if (usedLegacyWaveFormatEx) {
                    *usedLegacyWaveFormatEx = true;
                }
                return FormatProbeResult{FormatSupportStatus::Supported, std::nullopt};
            }
        }
    }

    FormatProbeResult result;
    if (hr == S_FALSE && closestMatch) {
        const auto parsedClosest = fromWaveFormat(closestMatch);
        if (parsedClosest) {
            result.status       = FormatSupportStatus::SupportedWithClosest;
            result.closestMatch = parsedClosest;
        }
    }
    if (closestMatch) {
        CoTaskMemFree(closestMatch);
    }
    return result;
}

FormatNegotiator::Win32NegotiationResult FormatNegotiator::negotiate(
    const Microsoft::WRL::ComPtr<IAudioClient3>& audioClient,
    const DeviceConfig& config)
{
    if (!audioClient) {
        throw WasapiException(ErrorCode::NotInitialized, "Audio client is null");
    }

    std::optional<AudioStreamFormat> mixFormat;
    try {
        mixFormat = getMixFormat(audioClient);
    } catch (const WasapiException&) {
        // In Exclusive mode some endpoints may not report a mix format; continue cleanly.
        if (config.shareMode == ShareMode::Shared) {
            throw;
        }
    }

    bool selectedUsedLegacy = false;
    AudioStreamFormat lastLegacyCandidate{};

    auto probe = [&](const AudioStreamFormat& candidate, ShareMode mode) -> FormatProbeResult {
        bool usedLegacy = false;
        FormatProbeResult res = probeFormat(audioClient, candidate, mode, &usedLegacy);
        if (res.status == FormatSupportStatus::Supported) {
            selectedUsedLegacy  = usedLegacy;
            lastLegacyCandidate = candidate;
        }
        return res;
    };

    NegotiatedFormat negotiated = FormatNegotiationEngine::negotiate(
        config.requestedFormat(),
        config.shareMode,
        config.formatPolicy,
        mixFormat,
        probe);

    Win32NegotiationResult result;
    result.negotiated = negotiated;
    result.waveFormat = toWaveFormatExtensible(negotiated.stream);
    result.useLegacyWaveFormatEx =
        selectedUsedLegacy && (lastLegacyCandidate == negotiated.stream);
    if (result.useLegacyWaveFormatEx) {
        if (const auto legacy = toLegacyWaveFormatEx(negotiated.stream)) {
            result.waveFormat.Format = *legacy;
        } else {
            result.useLegacyWaveFormatEx = false;
        }
    }
    return result;
}

} // namespace internal
} // namespace wasapi
