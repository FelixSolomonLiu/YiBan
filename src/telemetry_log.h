// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QString>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>

namespace yiban {

inline qint64 steadyMonoMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// Privacy-safe structured performance log: NEVER stores raw audio, subtitle prose, or credentials.
struct PerfEvent {
    qint64 monoMs = 0;
    uint64_t sessionId = 0;
    uint64_t epoch = 0;
    uint64_t unitId = 0;
    uint64_t revision = 0;
    const char* stage = "";   // begin | draft | final | refined | drop | overload | seek | source | error
    const char* detail = "";  // reason or device class (CPU/GPU)
    int queueDepth = 0;
    int durationMs = 0;
};

class PerfEventLog {
    mutable std::mutex mu;
    std::deque<PerfEvent> ring;
    static constexpr size_t maxEvents = 4096;
    uint64_t droppedDrafts = 0;
    uint64_t overloadCount = 0;
    uint64_t lateRejects = 0;
public:
    void record(PerfEvent ev) {
        if (ev.monoMs == 0) ev.monoMs = steadyMonoMs();
        std::lock_guard<std::mutex> lk(mu);
        if (ring.size() >= maxEvents) ring.pop_front();
        ring.push_back(ev);
    }
    void noteDropDraft() { std::lock_guard<std::mutex> lk(mu); ++droppedDrafts; }
    void noteOverload() { std::lock_guard<std::mutex> lk(mu); ++overloadCount; }
    void noteLateReject() { std::lock_guard<std::mutex> lk(mu); ++lateRejects; }
    std::deque<PerfEvent> snapshot() const {
        std::lock_guard<std::mutex> lk(mu);
        return ring;
    }
    uint64_t drops() const { std::lock_guard<std::mutex> lk(mu); return droppedDrafts; }
    uint64_t overloads() const { std::lock_guard<std::mutex> lk(mu); return overloadCount; }
    uint64_t rejects() const { std::lock_guard<std::mutex> lk(mu); return lateRejects; }
    void clear() {
        std::lock_guard<std::mutex> lk(mu);
        ring.clear();
        droppedDrafts = overloadCount = lateRejects = 0;
    }
};

} // namespace yiban
