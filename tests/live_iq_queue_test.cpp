// SPDX-License-Identifier: GPL-3.0-only
#include "live_iq_queue.h"
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
using ewaib::LiveIqQueue;
using namespace std::chrono_literals;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
std::vector<LiveIqQueue::Sample> samples(std::size_t count, float first = 0) {
    std::vector<LiveIqQueue::Sample> result;
    for (std::size_t i = 0; i < count; ++i)
        result.emplace_back(first + static_cast<float>(i), -1.0f);
    return result;
}
void capacity_and_gap() {
    LiveIqQueue queue(7);
    LiveIqQueue::Block block;
    require(queue.push(samples(3), 100), "initial push");
    require(queue.pop(block) && block.absolute_sample_offset == 100, "first offset");
    const auto expected = block.absolute_sample_offset + block.samples.size();
    queue.push(samples(3), 103);
    queue.push(samples(3), 106);
    queue.push(samples(3), 109);
    auto state = queue.snapshot();
    require(state.queued_samples == 6 && state.queued_blocks == 2, "sample bound / whole-block eviction");
    require(state.dropped_samples == 3 && state.overruns == 1, "eviction accounting");
    require(queue.pop(block) && block.absolute_sample_offset == 106, "oldest retained block");
    require(block.absolute_sample_offset != expected, "loss must remain an explicit absolute-offset gap");
    require(queue.pop(block) && block.absolute_sample_offset == 109, "FIFO order");
    queue.push(samples(2), 1000);
    require(queue.pop(block) && block.absolute_sample_offset == 1000, "source gap preserved");
    queue.close();
    require(!queue.pop(block), "closed empty queue");
}
void oversized_and_close() {
    LiveIqQueue queue(4);
    queue.push(samples(2), 40);
    queue.push(samples(10, 10), 42);
    const auto state = queue.snapshot();
    require(state.queued_samples == 4 && state.queued_blocks == 1, "oversize bounded");
    require(state.dropped_samples == 8 && state.overruns == 1, "trim and eviction count in one overrun");
    queue.close();
    queue.close();
    require(!queue.push(samples(3), 100), "closed push rejected");
    const auto closed = queue.snapshot();
    require(closed.closed && closed.dropped_samples == 8 && closed.overruns == 1,
            "rejected pushes do not change counters");
    LiveIqQueue::Block block;
    require(queue.pop(block), "closed queue drains");
    require(block.absolute_sample_offset == 48 && block.samples.size() == 4,
            "oversize offset follows retained tail");
    require(block.samples.front().real() == 16 && block.samples.back().real() == 19,
            "oversize retains newest samples");
    require(!queue.pop(block) && block.absolute_sample_offset == 48,
            "closed drained pop leaves output unchanged");
}
void wake_on_push_and_close() {
    LiveIqQueue queue(4);
    auto waiting = std::async(std::launch::async, [&] {
        LiveIqQueue::Block block;
        return queue.pop(block) && block.absolute_sample_offset == 9;
    });
    const bool initially_blocked = waiting.wait_for(25ms) == std::future_status::timeout;
    queue.push(samples(1), 9);
    const bool push_woke = waiting.wait_for(2s) == std::future_status::ready;
    if (!push_woke) queue.close();
    const bool received = waiting.get();
    require(initially_blocked && push_woke && received, "pop blocks and push wakes");
    std::vector<std::future<bool>> consumers;
    for (int i = 0; i < 3; ++i) consumers.push_back(std::async(std::launch::async, [&] {
        LiveIqQueue::Block block;
        return queue.pop(block);
    }));
    queue.close();
    for (auto& consumer : consumers)
        require(consumer.wait_for(2s) == std::future_status::ready && !consumer.get(),
                "close wakes all consumers");
}
void producer_does_not_wait_for_slow_consumer() {
    LiveIqQueue queue(64);
    queue.push(samples(8), 0);
    std::promise<void> popped, release;
    auto allow_consumer = release.get_future().share();
    auto consumer = std::async(std::launch::async, [&] {
        LiveIqQueue::Block block;
        if (!queue.pop(block)) return std::uint64_t{0};
        std::uint64_t consumed = block.samples.size();
        popped.set_value();
        // Deterministically pause decoding while acquisition fills the queue.
        allow_consumer.wait();
        while (queue.pop(block)) consumed += block.samples.size();
        return consumed;
    });
    popped.get_future().wait();
    std::atomic<bool> capacity_ok{true};
    auto producer = std::async(std::launch::async, [&] {
        for (std::uint64_t i = 1; i <= 10000; ++i) {
            if (!queue.push(samples(8), i * 8)) return false;
            if (queue.snapshot().queued_samples > 64) capacity_ok = false;
        }
        return true;
    });
    const bool finished_while_consumer_paused = producer.wait_for(3s) == std::future_status::ready;
    const auto paused = queue.snapshot();
    // Release even on failure, so an accidentally blocking implementation
    // cannot deadlock the test's future destructors.
    release.set_value();
    const bool pushed = producer.get();
    queue.close();
    const auto consumed = consumer.get();
    const auto final_state = queue.snapshot();
    require(finished_while_consumer_paused && pushed, "producer must not wait for slow decoder");
    require(capacity_ok && paused.queued_samples == 64, "capacity holds during acquisition");
    require(paused.dropped_samples == 79936 && paused.overruns == 9992, "exact overload counters");
    require(consumed + final_state.dropped_samples == 80008, "all accepted samples consumed or dropped");
    require(final_state.closed && final_state.queued_samples == 0, "consumer drains after close");
}
void recycled_acquisition_blocks() {
    LiveIqQueue queue(16);
    auto block = queue.acquire(8);
    auto* allocation = block.data();
    for (std::size_t i = 0; i < block.size(); ++i) block[i] = {float(i), -float(i)};
    require(queue.push(std::move(block), 123), "pooled push");
    LiveIqQueue::Block received;
    require(queue.pop(received) && received.absolute_sample_offset == 123, "pooled absolute offset");
    require(received.samples[7] == LiveIqQueue::Sample(7, -7), "pooled samples intact");
    queue.recycle(std::move(received.samples));
    auto reused = queue.acquire(8);
    require(reused.data() == allocation, "consumer allocation recycled to receiver");
    require(reused.size() == 8, "receiver retains source block length");
    queue.recycle(std::move(reused));
    auto resized = queue.acquire(4);
    require(resized.size() == 4 && resized.data() == allocation, "pool handles changed USB block length");
    queue.close();
    require(!queue.push(std::move(resized), 131), "pool does not bypass close");
}
void empty_and_invalid_capacity() {
    bool rejected = false;
    try { LiveIqQueue invalid(0); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "zero capacity rejected");
    LiveIqQueue queue(1);
    require(queue.push({}, 22), "empty push accepted");
    const auto state = queue.snapshot();
    require(state.queued_samples == 0 && state.queued_blocks == 0 && state.overruns == 0,
            "empty push does not create a block");
    queue.close();
    require(!queue.push({}, 22), "closed empty push rejected");
}
} // namespace
int main() {
    try {
        capacity_and_gap();
        oversized_and_close();
        wake_on_push_and_close();
        producer_does_not_wait_for_slow_consumer();
        empty_and_invalid_capacity();
        recycled_acquisition_blocks();
        std::cout << "live IQ queue: sample bound, absolute gaps, oversize tail, close/drain/wake, nonwaiting producer passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
