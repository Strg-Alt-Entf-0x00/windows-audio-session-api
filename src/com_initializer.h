#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * COM Initialization RAII Wrapper
 *
 * Ensures balanced CoInitializeEx / CoUninitialize per thread.
 * Per Microsoft COM rules, CoUninitialize() must be called when
 * CoInitializeEx() returns S_OK or S_FALSE, and must NOT be called when it
 * returns RPC_E_CHANGED_MODE or another failure HRESULT.
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include <wasapi/error.h>
#include <windows.h>

namespace wasapi {
namespace internal {

class ComInitializer {
public:
    ComInitializer() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (hr == S_OK || hr == S_FALSE) {
            shouldUninitialize_ = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            // Thread already initialized with STA; keep existing apartment.
            shouldUninitialize_ = false;
        } else {
            throw WasapiException(hr, "COM initialization failed");
        }
    }

    ~ComInitializer() noexcept {
        if (shouldUninitialize_) {
            CoUninitialize();
        }
    }

    ComInitializer(const ComInitializer&) = delete;
    ComInitializer& operator=(const ComInitializer&) = delete;
    ComInitializer(ComInitializer&&) = delete;
    ComInitializer& operator=(ComInitializer&&) = delete;

    [[nodiscard]] bool didInitialize() const noexcept {
        return shouldUninitialize_;
    }

private:
    bool shouldUninitialize_ = false;
};

} // namespace internal
} // namespace wasapi
