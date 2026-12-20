#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Platform-Independent Audio Format Negotiation Engine
 *
 * Decouples format selection, Shared vs. Exclusive rules, fallback
 * prioritization, and constraint validation from Win32 COM calls so that
 * negotiation behavior is deterministic, transparent, and fully unit-testable.
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "error.h"
#include "types.h"
#include <optional>

namespace wasapi {

/**
 * @brief Result of probing a single candidate format on an endpoint.
 */
enum class FormatSupportStatus {
    Supported,              ///< Endpoint supports the exact candidate (S_OK)
    SupportedWithClosest,   ///< Endpoint rejected candidate but proposed a closest match (S_FALSE)
    Unsupported             ///< Endpoint rejected candidate with no match (AUDCLNT_E_UNSUPPORTED_FORMAT)
};

struct FormatProbeResult {
    FormatSupportStatus              status = FormatSupportStatus::Unsupported;
    std::optional<AudioStreamFormat> closestMatch;
};

/**
 * @brief Abstract format probe callback (bridged to IAudioClient::IsFormatSupported on Windows).
 */
using FormatProbeFn = std::function<FormatProbeResult(const AudioStreamFormat& candidate, ShareMode shareMode)>;

/**
 * @brief Deterministic format negotiation engine for Shared and Exclusive modes.
 *
 * Guarantees:
 * - Shared Mode and Exclusive Mode follow separate, spec-compliant strategies.
 * - No silent format changes: every deviation from the requested format is
 *   explicitly flagged in the returned NegotiatedFormat.
 * - Throws WasapiException(ErrorCode::InvalidFormat, ...) if no policy-compliant
 *   format is supported by the endpoint.
 */
class FormatNegotiationEngine {
public:
    /**
     * @brief Negotiate a compatible stream format against an endpoint probe.
     *
     * @param requested   Primary desired format.
     * @param shareMode   Shared or Exclusive.
     * @param policy      Application fallback and auto-conversion constraints.
     * @param mixFormat   Endpoint default mix format (optional; always present in Shared mode).
     * @param probe       Callback that tests candidate formats on the endpoint.
     * @return            Explicitly documented NegotiatedFormat.
     * @throws WasapiException(ErrorCode::InvalidParameter) if inputs are invalid.
     * @throws WasapiException(ErrorCode::InvalidFormat) if no permitted format is supported.
     */
    [[nodiscard]] static NegotiatedFormat negotiate(
        const AudioStreamFormat& requested,
        ShareMode shareMode,
        const FormatNegotiationPolicy& policy,
        const std::optional<AudioStreamFormat>& mixFormat,
        const FormatProbeFn& probe);

    /**
     * @brief Checks whether a candidate format complies with policy constraints
     *        relative to the originally requested format.
     */
    [[nodiscard]] static bool isCandidateAllowedByPolicy(
        const AudioStreamFormat& requested,
        const AudioStreamFormat& candidate,
        const FormatNegotiationPolicy& policy) noexcept;

    /**
     * @brief Builds a complete NegotiatedFormat report comparing requested vs selected stream format.
     */
    [[nodiscard]] static NegotiatedFormat buildResult(
        const AudioStreamFormat& requested,
        const AudioStreamFormat& selected,
        const std::optional<AudioStreamFormat>& mixFormat,
        ShareMode shareMode,
        FormatMatchKind matchKind,
        bool usesWindowsAutoConvert) noexcept;
};

} // namespace wasapi
