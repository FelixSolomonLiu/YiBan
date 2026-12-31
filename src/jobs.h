#pragma once
#include "engine.h"
#include "reader.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace yiban {
class Jobs {
public:
    struct Context {
        Engine engine;
        std::unique_ptr<Reader> reader;
        QString lastPage;
        QString lastFinalEn;
        QString lastFinalZh;
        QString lastDraftEn;
        quint64 lastDraftSeg=0;
    };
    using Task=std::function<void(Context&)>;
    using Failure=std::function<void(int,QString)>;
    enum Kind {Control, Page, Draft, Final};
    struct Stats {
        uint64_t droppedDrafts=0;
        uint64_t overloadEvents=0;
        int queueDepth=0;
        qint64 lastQueueWaitMs=0;
    };
private:
    struct Work {
        int epoch;
        Kind kind;
        quint64 segment;
        std::chrono::steady_clock::time_point enqueuedAt;
        Task run;
    };
    mutable std::mutex lock;
    std::condition_variable wake;
    std::deque<Work> queue;
    std::atomic<int> epoch=0;
    std::atomic<uint64_t> droppedDrafts=0;
    std::atomic<uint64_t> overloadEvents=0;
    std::atomic<qint64> lastQueueWaitMs=0;
    int idleUnloadSec=300;
    bool closing=false;
    Failure error;
    std::jthread thread;
    void process();
public:
    explicit Jobs(Failure failure, int idleUnloadSeconds=300);
    ~Jobs();
    int cancel();
    int current() const {return epoch.load();}
    bool pendingPage();
    bool isOverloaded() const { return lastQueueWaitMs.load() > 500; }
    Stats stats() const;
    void push(int token,Kind kind,Task task,quint64 segment=0);
};

// Bounded single-inflight background refinement lane so slow LLM calls NEVER block live captions.
class RefineLane {
    struct Item {
        int epoch=0;
        quint64 unitId=0;
        std::function<QString()> run;
        std::function<void(QString)> done;
    };
    mutable std::mutex mu;
    std::condition_variable cv;
    Item pending;
    bool hasPending=false;
    bool closing=false;
    std::atomic<int> epoch{0};
    std::atomic<int> consecutiveFailures{0};
    std::atomic<uint64_t> skippedCount{0};
    std::jthread worker;
    void loop();
public:
    RefineLane();
    ~RefineLane();
    int cancel();
    int current() const { return epoch.load(); }
    void resetCircuit() { consecutiveFailures.store(0); }
    bool circuitOpen() const { return consecutiveFailures.load() >= 3; }
    uint64_t skipped() const { return skippedCount.load(); }
    // Replaces any unstarted pending refine job (max 1 queued, never piles up).
    bool submit(int token, quint64 unitId, std::function<QString()> run, std::function<void(QString)> done);
};
}
