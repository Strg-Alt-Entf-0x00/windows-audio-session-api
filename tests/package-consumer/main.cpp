#include <wasapi/logger.h>
#include <wasapi/types.h>

int main() {
    wasapi::setLogCallback({});

    const wasapi::DeviceConfig config;
    return config.isValid() &&
                   wasapi::getFormatSizeBytes(wasapi::AudioFormat::Float32) == 4
               ? 0
               : 1;
}
