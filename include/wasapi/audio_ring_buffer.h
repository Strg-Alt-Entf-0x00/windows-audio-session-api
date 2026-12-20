#pragma once
/***************************************************************************
 * WASAPI - Windows Audio Library
 *
 * Lock-Free Single-Producer / Single-Consumer Audio Ring Buffer
 *
 * Designed for deterministic, zero-allocation real-time audio transport
 * between capture/render threads or between an audio thread and an
 * application/DSP worker thread.
 *
 * Properties:
 * - Wait-free / lock-free SPSC (acquire/release atomics, zero mutexes)
 * - Cache-line separated producer/consumer indices (no false sharing)
 * - Power-of-two frame capacity for branchless wraparound indexing
 * - Zero dynamic allocation after construction
 * - Zero-copy two-segment span access plus memcpy fast-path read/write
 * - Atomic underrun and overrun frame counters
 *
 * License: PolyForm Noncommercial License 1.0.0
 * Author: Strg-Alt-Entf-0x00
 ***************************************************************************/

#include "error.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace wasapi {

/**
 * @brief Two-segment zero-copy buffer view (handles ring wrap-around).
 */
template <typename SampleT>
struct RingBufferRegions {
    std::span<SampleT> first;
    std::span<SampleT> second;
    size_t             frameCount = 0;
};

/**
 * @brief Lock-free SPSC interleaved Float32 audio frame ring buffer.
 */
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // Structure intentionally padded for cache-line alignment
#endif
class AudioRingBuffer {
public:
    static constexpr size_t kCacheLineBytes = 64;

    /**
     * @brief Construct a ring buffer with at least minCapacityFrames capacity.
     *
     * The actual frame capacity is rounded up to the next power of two.
     *
     * @param minCapacityFrames Minimum capacity in audio frames (>= 2).
     * @param channelCount      Number of interleaved channels per frame (1..32).
     * @throws WasapiException(ErrorCode::InvalidParameter) if parameters are invalid.
     */
    AudioRingBuffer(size_t minCapacityFrames, uint16_t channelCount)
        : channelCount_(channelCount)
    {
        if (minCapacityFrames < 2 || channelCount == 0 || channelCount > 32) {
            throw WasapiException(ErrorCode::InvalidParameter,
                "AudioRingBuffer requires capacity >= 2 frames and 1..32 channels");
        }
        capacityFrames_ = std::bit_ceil(minCapacityFrames);
        frameMask_      = capacityFrames_ - 1U;
        storage_.assign(capacityFrames_ * channelCount_, 0.0f);
    }

    AudioRingBuffer(const AudioRingBuffer&) = delete;
    AudioRingBuffer& operator=(const AudioRingBuffer&) = delete;

    [[nodiscard]] size_t   capacityFrames() const noexcept { return capacityFrames_; }
    [[nodiscard]] uint16_t channelCount()   const noexcept { return channelCount_; }

    /// Returns the number of complete frames currently available to read.
    [[nodiscard]] size_t availableReadFrames() const noexcept {
        const uint64_t write = writeFrame_.load(std::memory_order_acquire);
        const uint64_t read  = readFrame_.load(std::memory_order_acquire);
        return static_cast<size_t>(write - read);
    }

    /// Returns the number of free frames currently available to write.
    [[nodiscard]] size_t availableWriteFrames() const noexcept {
        return capacityFrames_ - availableReadFrames();
    }

    /// Returns fill level in [0.0, 1.0].
    [[nodiscard]] double fillRatio() const noexcept {
        return static_cast<double>(availableReadFrames()) /
               static_cast<double>(capacityFrames_);
    }

    /// Total frames dropped on write due to insufficient free space (overruns).
    [[nodiscard]] uint64_t overrunFrames() const noexcept {
        return overrunFrames_.load(std::memory_order_relaxed);
    }

    /// Total frames missing on read due to insufficient buffered data (underruns).
    [[nodiscard]] uint64_t underrunFrames() const noexcept {
        return underrunFrames_.load(std::memory_order_relaxed);
    }

    /// Resets unread data and XRun counters. Call only when producer & consumer are stopped.
    void reset() noexcept {
        writeFrame_.store(0, std::memory_order_relaxed);
        readFrame_.store(0, std::memory_order_relaxed);
        overrunFrames_.store(0, std::memory_order_relaxed);
        underrunFrames_.store(0, std::memory_order_relaxed);
    }

    /**
     * @brief Write interleaved frames into the ring buffer (Producer thread only).
     *
     * Never blocks or allocates. If fewer than frameCount frames fit, writes as
     * many frames as fit and records the remainder as overrunFrames().
     *
     * @return Number of frames actually written.
     */
    size_t write(const float* src, size_t frameCount) noexcept {
        if (!src || frameCount == 0) {
            return 0;
        }

        const uint64_t writeIdx = writeFrame_.load(std::memory_order_relaxed);
        const uint64_t readIdx  = readFrame_.load(std::memory_order_acquire);
        const size_t   used     = static_cast<size_t>(writeIdx - readIdx);
        const size_t   free     = capacityFrames_ - used;
        const size_t   toWrite  = std::min(frameCount, free);

        if (toWrite < frameCount) {
            overrunFrames_.fetch_add(frameCount - toWrite, std::memory_order_relaxed);
        }
        if (toWrite == 0) {
            return 0;
        }

        const size_t startFrame = static_cast<size_t>(writeIdx & frameMask_);
        const size_t firstPart  = std::min(toWrite, capacityFrames_ - startFrame);
        const size_t secondPart = toWrite - firstPart;

        const size_t ch = channelCount_;
        std::memcpy(storage_.data() + startFrame * ch,
                    src,
                    firstPart * ch * sizeof(float));
        if (secondPart > 0) {
            std::memcpy(storage_.data(),
                        src + firstPart * ch,
                        secondPart * ch * sizeof(float));
        }

        writeFrame_.store(writeIdx + toWrite, std::memory_order_release);
        return toWrite;
    }

    /**
     * @brief Read interleaved frames from the ring buffer (Consumer thread only).
     *
     * Never blocks or allocates. If fewer than frameCount frames are available:
     * - copies available frames,
     * - optionally zero-fills the remaining frames if zeroFillUnderrun is true,
     * - records the missing frame count in underrunFrames().
     *
     * @return Number of real frames read from the ring buffer.
     */
    size_t read(float* dst, size_t frameCount, bool zeroFillUnderrun = true) noexcept {
        if (!dst || frameCount == 0) {
            return 0;
        }

        const uint64_t readIdx   = readFrame_.load(std::memory_order_relaxed);
        const uint64_t writeIdx  = writeFrame_.load(std::memory_order_acquire);
        const size_t   available = static_cast<size_t>(writeIdx - readIdx);
        const size_t   toRead    = std::min(frameCount, available);

        if (toRead < frameCount) {
            underrunFrames_.fetch_add(frameCount - toRead, std::memory_order_relaxed);
        }

        const size_t ch = channelCount_;
        if (toRead > 0) {
            const size_t startFrame = static_cast<size_t>(readIdx & frameMask_);
            const size_t firstPart  = std::min(toRead, capacityFrames_ - startFrame);
            const size_t secondPart = toRead - firstPart;

            std::memcpy(dst,
                        storage_.data() + startFrame * ch,
                        firstPart * ch * sizeof(float));
            if (secondPart > 0) {
                std::memcpy(dst + firstPart * ch,
                            storage_.data(),
                            secondPart * ch * sizeof(float));
            }
            readFrame_.store(readIdx + toRead, std::memory_order_release);
        }

        if (zeroFillUnderrun && toRead < frameCount) {
            std::memset(dst + toRead * ch,
                        0,
                        (frameCount - toRead) * ch * sizeof(float));
        }
        return toRead;
    }

    /**
     * @brief Discard up to frameCount unread frames (Consumer thread only).
     * @return Number of frames discarded.
     */
    size_t discard(size_t frameCount) noexcept {
        const uint64_t readIdx   = readFrame_.load(std::memory_order_relaxed);
        const uint64_t writeIdx  = writeFrame_.load(std::memory_order_acquire);
        const size_t   available = static_cast<size_t>(writeIdx - readIdx);
        const size_t   toDrop    = std::min(frameCount, available);
        if (toDrop > 0) {
            readFrame_.store(readIdx + toDrop, std::memory_order_release);
        }
        return toDrop;
    }

    /**
     * @brief Acquire zero-copy writable regions (Producer thread only).
     *        Follow with commitWrite(framesWritten).
     */
    [[nodiscard]] RingBufferRegions<float> acquireWriteRegions(size_t maxFrames) noexcept {
        const uint64_t writeIdx = writeFrame_.load(std::memory_order_relaxed);
        const uint64_t readIdx  = readFrame_.load(std::memory_order_acquire);
        const size_t   free     = capacityFrames_ - static_cast<size_t>(writeIdx - readIdx);
        const size_t   granted  = std::min(maxFrames, free);
        if (granted == 0) {
            return {};
        }

        const size_t startFrame = static_cast<size_t>(writeIdx & frameMask_);
        const size_t firstPart  = std::min(granted, capacityFrames_ - startFrame);
        const size_t secondPart = granted - firstPart;
        const size_t ch         = channelCount_;

        RingBufferRegions<float> regions;
        regions.first      = std::span<float>(storage_.data() + startFrame * ch, firstPart * ch);
        regions.second     = std::span<float>(storage_.data(), secondPart * ch);
        regions.frameCount = granted;
        return regions;
    }

    /// Commit frames written into spans returned by acquireWriteRegions().
    void commitWrite(size_t framesWritten) noexcept {
        const uint64_t writeIdx = writeFrame_.load(std::memory_order_relaxed);
        writeFrame_.store(writeIdx + framesWritten, std::memory_order_release);
    }

    /**
     * @brief Acquire zero-copy readable regions (Consumer thread only).
     *        Follow with commitRead(framesRead).
     */
    [[nodiscard]] RingBufferRegions<const float> acquireReadRegions(size_t maxFrames) const noexcept {
        const uint64_t readIdx   = readFrame_.load(std::memory_order_relaxed);
        const uint64_t writeIdx  = writeFrame_.load(std::memory_order_acquire);
        const size_t   available = static_cast<size_t>(writeIdx - readIdx);
        const size_t   granted   = std::min(maxFrames, available);
        if (granted == 0) {
            return {};
        }

        const size_t startFrame = static_cast<size_t>(readIdx & frameMask_);
        const size_t firstPart  = std::min(granted, capacityFrames_ - startFrame);
        const size_t secondPart = granted - firstPart;
        const size_t ch         = channelCount_;

        RingBufferRegions<const float> regions;
        regions.first      = std::span<const float>(storage_.data() + startFrame * ch, firstPart * ch);
        regions.second     = std::span<const float>(storage_.data(), secondPart * ch);
        regions.frameCount = granted;
        return regions;
    }

    /// Commit frames consumed from spans returned by acquireReadRegions().
    void commitRead(size_t framesRead) noexcept {
        const uint64_t readIdx = readFrame_.load(std::memory_order_relaxed);
        readFrame_.store(readIdx + framesRead, std::memory_order_release);
    }

private:
    size_t             capacityFrames_ = 0;
    size_t             frameMask_      = 0;
    uint16_t           channelCount_   = 0;
    std::vector<float> storage_;

    alignas(kCacheLineBytes) std::atomic<uint64_t> writeFrame_{0};
    alignas(kCacheLineBytes) std::atomic<uint64_t> readFrame_{0};
    alignas(kCacheLineBytes) std::atomic<uint64_t> overrunFrames_{0};
    alignas(kCacheLineBytes) std::atomic<uint64_t> underrunFrames_{0};
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

} // namespace wasapi
