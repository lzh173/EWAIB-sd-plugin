// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <complex>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ewaib {
// A bounded, latest-data queue. push never waits for a consumer: a slow
// decoder loses the oldest whole blocks. Absolute offsets deliberately retain
// those holes; consumers must reset overlap and dedup state on a discontinuity.
class LiveIqQueue {
public:
    using Sample = std::complex<float>;
    struct Block {
        std::vector<Sample> samples;
        std::uint64_t absolute_sample_offset = 0;
    };
    struct Snapshot {
        std::size_t capacity_samples = 0;
        std::size_t queued_samples = 0;
        std::size_t queued_blocks = 0;
        std::uint64_t dropped_samples = 0;
        // Number of accepted pushes that discarded any samples, including
        // truncating an oversized incoming block (not number of lost blocks).
        std::uint64_t overruns = 0;
        bool closed = false;
    };

    explicit LiveIqQueue(std::size_t capacity_samples)
        : capacity_samples_(capacity_samples) {
        if (capacity_samples == 0)
            throw std::invalid_argument("LiveIqQueue capacity must be positive");
        // Reserve before accepting any input: recycling during eviction must
        // not allocate after queue accounting has already changed.
        recycled_.reserve(8);
    }
    LiveIqQueue(const LiveIqQueue&) = delete;
    LiveIqQueue& operator=(const LiveIqQueue&) = delete;

    // Recycle acquisition blocks after the consumer has copied them. Keep a
    // small bounded pool so ordinary USB blocks stop allocating in steady state.
    std::vector<Sample> acquire(std::size_t count) {
        std::vector<Sample> samples;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!recycled_.empty()) {
                samples = std::move(recycled_.back());
                recycled_.pop_back();
            }
        }
        samples.resize(count);
        return samples;
    }
    void recycle(std::vector<Sample> samples) {
        // Oversized source blocks must not make the pool retain huge allocations.
        if (samples.capacity() > 1048576) return;
        std::lock_guard<std::mutex> lock(mutex_);
        if (recycled_.size() < 8) recycled_.push_back(std::move(samples));
    }

    // true means accepted (an empty vector is a no-op); false means closed.
    // No condition-variable wait or decoding work occurs in this method.
    bool push(std::vector<Sample> samples, std::uint64_t absolute_sample_offset) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_) return false;
            if (samples.empty()) return true;
            std::size_t trimmed = 0;
            if (samples.size() > capacity_samples_) {
                trimmed = samples.size() - capacity_samples_;
                // Allocate just the retained tail; do not queue an allocation
                // sized to the original, potentially very large input block.
                std::vector<Sample> tail(samples.end() - capacity_samples_, samples.end());
                samples.swap(tail);
                absolute_sample_offset += trimmed;
            }
            // Append before evicting so allocation failure does not destroy
            // buffered data or change accounting.
            blocks_.push_back(Block{std::move(samples), absolute_sample_offset});
            const auto incoming = blocks_.back().samples.size();
            std::uint64_t dropped = trimmed;
            while (queued_samples_ > capacity_samples_ - incoming) {
                const auto count = blocks_.front().samples.size();
                dropped += count;
                queued_samples_ -= count;
                if (recycled_.size() < 8 && blocks_.front().samples.capacity() <= 1048576) {
                    recycled_.push_back(std::move(blocks_.front().samples));
                }
                blocks_.pop_front();
            }
            queued_samples_ += incoming;
            dropped_samples_ += dropped;
            if (dropped != 0) ++overruns_;
        }
        ready_.notify_one();
        return true;
    }

    // Blocks until data or close. Closed queues drain buffered data first.
    // On false, out is unchanged. Join all users before destroying the queue.
    bool pop(Block& out) {
        std::unique_lock<std::mutex> lock(mutex_);
        ready_.wait(lock, [this] { return closed_ || !blocks_.empty(); });
        if (blocks_.empty()) return false;
        out = std::move(blocks_.front());
        queued_samples_ -= out.samples.size();
        blocks_.pop_front();
        return true;
    }

    void close() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
        }
        ready_.notify_all();
    }

    Snapshot snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return Snapshot{capacity_samples_, queued_samples_, blocks_.size(),
                        dropped_samples_, overruns_, closed_};
    }

private:
    const std::size_t capacity_samples_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Block> blocks_;
    std::vector<std::vector<Sample>> recycled_;
    std::size_t queued_samples_ = 0;
    std::uint64_t dropped_samples_ = 0;
    std::uint64_t overruns_ = 0;
    bool closed_ = false;
};
} // namespace ewaib
