#pragma once
#include "engine.h"
#include "reader.h"
#include <atomic>
#include <mutex>
#include <functional>
#include <thread>
#include <condition_variable>
#include <deque>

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
private:
    struct Work { int epoch; Kind kind; Task run; };
    std::mutex lock;
    std::condition_variable wake;
    std::deque<Work> queue;
    std::atomic<int> epoch=0;
    bool closing=false;
    Failure error;
    std::jthread thread;
    void process();
public:
    explicit Jobs(Failure failure);
    ~Jobs();
    int cancel();
    int current() const {return epoch.load();}
    bool pendingPage();
    void push(int token,Kind kind,Task task);
};
}
