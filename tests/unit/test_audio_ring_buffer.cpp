/***************************************************************************
 * WASAPI - Lock-Free SPSC AudioRingBuffer Unit & Concurrency Stress Tests
 *
 * License: PolyForm Noncommercial License 1.0.0
 ***************************************************************************/

#include <wasapi/audio_ring_buffer.h>
#include <atomic>
#include <cmath>
#include <iostream>
#include <thread>
#include <vector>

using namespace wasapi;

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
    bool ok = true;

    // 1. Capacity rounds up to power of two & validates parameters
    {
        AudioRingBuffer ring(100, 2);
        ok &= expect(ring.capacityFrames() == 128, "Power-of-two capacity rounding");
        ok &= expect(ring.channelCount() == 2, "Channel count stored");
        ok &= expect(ring.availableReadFrames() == 0, "Initially empty");
        ok &= expect(ring.availableWriteFrames() == 128, "Initially full write space");

        bool threw = false;
        try {
            AudioRingBuffer bad(1, 2);
        } catch (const WasapiException& ex) {
            threw = (ex.code() == ErrorCode::InvalidParameter);
        }
        ok &= expect(threw, "Invalid capacity rejected");
    }

    // 2. Wrap-around read/write integrity, overrun & underrun tracking
    {
        AudioRingBuffer ring(8, 2);
        std::vector<float> in(12, 0.0f);
        for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(i + 1);

        // Write 6 frames (12 samples)
        ok &= expect(ring.write(in.data(), 6) == 6, "Write 6 frames");
        // Write 4 more -> only 2 fit, 2 overrun
        ok &= expect(ring.write(in.data(), 4) == 2, "Partial write on full ring");
        ok &= expect(ring.overrunFrames() == 2, "Overrun counter records 2 dropped frames");

        // Read 5 frames, advancing read pointer into ring
        std::vector<float> out(10, -1.0f);
        ok &= expect(ring.read(out.data(), 5) == 5, "Read 5 frames");
        for (size_t i = 0; i < 10; ++i) {
            ok &= expect(out[i] == static_cast<float>(i + 1), "Exact sample match before wrap");
        }

        // Write 5 frames wrapping across buffer end
        std::vector<float> wrapIn(10, 0.0f);
        for (size_t i = 0; i < 10; ++i) wrapIn[i] = 100.0f + static_cast<float>(i);
        ok &= expect(ring.write(wrapIn.data(), 5) == 5, "Write 5 frames across wrap boundary");

        // Read remaining 3 + 5 = 8 frames, request 10 -> 2 underrun frames zero-filled
        std::vector<float> drain(20, 99.0f);
        ok &= expect(ring.read(drain.data(), 10, true) == 8, "Read 8 real frames");
        ok &= expect(ring.underrunFrames() == 2, "Underrun counter records 2 missing frames");
        // Last 4 samples (2 stereo frames) must be zero-filled
        for (size_t i = 16; i < 20; ++i) {
            ok &= expect(drain[i] == 0.0f, "Underrun tail zero-filled");
        }
        // Verify wrapped samples (frames 3..7 -> indices 6..15)
        for (size_t i = 0; i < 10; ++i) {
            ok &= expect(drain[6 + i] == 100.0f + static_cast<float>(i), "Wrapped sample match");
        }
    }

    // 3. Zero-copy two-segment region API
    {
        AudioRingBuffer ring(8, 1);
        float init[6] = {1, 2, 3, 4, 5, 6};
        ring.write(init, 6);
        ok &= expect(ring.discard(6) == 6, "Discard moves head/tail to index 6");

        auto writeReg = ring.acquireWriteRegions(5);
        ok &= expect(writeReg.frameCount == 5, "Zero-copy write grants 5 frames");
        ok &= expect(writeReg.first.size() == 2 && writeReg.second.size() == 3,
                     "Two-segment wrap split (2 + 3)");
        writeReg.first[0]  = 10.0f;
        writeReg.first[1]  = 20.0f;
        writeReg.second[0] = 30.0f;
        writeReg.second[1] = 40.0f;
        writeReg.second[2] = 50.0f;
        ring.commitWrite(5);

        auto readReg = ring.acquireReadRegions(5);
        ok &= expect(readReg.frameCount == 5, "Zero-copy read grants 5 frames");
        ok &= expect(readReg.first[0] == 10.0f && readReg.first[1] == 20.0f &&
                     readReg.second[0] == 30.0f && readReg.second[1] == 40.0f &&
                     readReg.second[2] == 50.0f,
                     "Zero-copy read data intact");
        ring.commitRead(5);
        ok &= expect(ring.availableReadFrames() == 0, "Empty after commitRead");
    }

    // 4. Multi-threaded lock-free SPSC stress test (1,000,000 stereo frames)
    {
        constexpr size_t totalFrames = 1'000'000;
        constexpr uint16_t channels  = 2;
        AudioRingBuffer ring(4096, channels);

        std::atomic<bool> integrityOk{true};

        std::thread producer([&]() {
            constexpr size_t blockFrames = 192;
            std::vector<float> block(blockFrames * channels);
            size_t sent = 0;
            while (sent < totalFrames) {
                const size_t n = std::min(blockFrames, totalFrames - sent);
                for (size_t i = 0; i < n; ++i) {
                    const float v = static_cast<float>((sent + i) & 0xFFFFU);
                    block[i * 2 + 0] = v;
                    block[i * 2 + 1] = -v;
                }
                size_t offset = 0;
                while (offset < n) {
                    const size_t wrote = ring.write(block.data() + offset * channels, n - offset);
                    offset += wrote;
                    if (wrote == 0) {
                        std::this_thread::yield();
                    }
                }
                sent += n;
            }
        });

        std::thread consumer([&]() {
            constexpr size_t blockFrames = 256;
            std::vector<float> block(blockFrames * channels);
            size_t received = 0;
            while (received < totalFrames) {
                const size_t n = std::min(blockFrames, totalFrames - received);
                const size_t got = ring.read(block.data(), n, false);
                if (got == 0) {
                    std::this_thread::yield();
                    continue;
                }
                for (size_t i = 0; i < got; ++i) {
                    const float expected = static_cast<float>((received + i) & 0xFFFFU);
                    if (block[i * 2 + 0] != expected || block[i * 2 + 1] != -expected) {
                        integrityOk.store(false, std::memory_order_relaxed);
                        return;
                    }
                }
                received += got;
            }
        });

        producer.join();
        consumer.join();
        ok &= expect(integrityOk.load(), "1M-frame concurrent SPSC bit-exact integrity");
        ok &= expect(ring.availableReadFrames() == 0, "Ring drained after stress test");
    }

    std::cout << (ok ? "All AudioRingBuffer tests passed.\n"
                     : "AudioRingBuffer tests FAILED.\n");
    return ok ? 0 : 1;
}
