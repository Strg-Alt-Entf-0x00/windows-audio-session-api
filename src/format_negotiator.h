#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Win32 WASAPI Format Negotiator (Internal Adapter)
 *
 * Bridges IAudioClient3::IsFormatSupported / GetMixFormat and Windows
 * WAVEFORMATEXTENSIBLE / WAVEFORMATEX structures to the platform-independent
 * FormatNegotiationEngine.
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/error.h>
#include <wasapi/format_negotiation.h>
#include <wasapi/types.h>

#include <windows.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <optional>

namespace wasapi {
namespace internal {

class FormatNegotiator {
public:
    struct Win32NegotiationResult {
        NegotiatedFormat     negotiated{};
        WAVEFORMATEXTENSIBLE waveFormat{};
        bool                 useLegacyWaveFormatEx = false;
    };

    /// Negotiate stream format with an activated IAudioClient3 using DeviceConfig's policy.
    [[nodiscard]] static Win32NegotiationResult negotiate(
        const Microsoft::WRL::ComPtr<IAudioClient3>& audioClient,
        const DeviceConfig& config);

    /// Probe a single AudioStreamFormat against IAudioClient3::IsFormatSupported.
    [[nodiscard]] static FormatProbeResult probeFormat(
        const Microsoft::WRL::ComPtr<IAudioClient3>& audioClient,
        const AudioStreamFormat& candidate,
        ShareMode shareMode,
        bool* usedLegacyWaveFormatEx = nullptr) noexcept;

    /// Query the endpoint's native Shared-mode mix format.
    [[nodiscard]] static AudioStreamFormat getMixFormat(
        const Microsoft::WRL::ComPtr<IAudioClient3>& audioClient);

    /// Convert an AudioStreamFormat into a Windows WAVEFORMATEXTENSIBLE.
    [[nodiscard]] static WAVEFORMATEXTENSIBLE toWaveFormatExtensible(
        const AudioStreamFormat& format) noexcept;

    /// Convert an AudioStreamFormat into a legacy WAVEFORMATEX (1-2 ch, 16-bit PCM or Float32).
    [[nodiscard]] static std::optional<WAVEFORMATEX> toLegacyWaveFormatEx(
        const AudioStreamFormat& format) noexcept;

    /// Parse a Windows WAVEFORMATEX / WAVEFORMATEXTENSIBLE into an AudioStreamFormat.
    [[nodiscard]] static std::optional<AudioStreamFormat> fromWaveFormat(
        const WAVEFORMATEX* format) noexcept;
};

} // namespace internal
} // namespace wasapi
