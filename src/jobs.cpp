#include "jobs.h"
#include <algorithm>
#include <chrono>

namespace yiban {
Jobs::Jobs(Failure failure, int idleUnloadSeconds)
    : idleUnloadSec(std::max(10, idleUnloadSeconds)), error(std::move(failure)), thread([this]{process();}){}
Jobs::~Jobs(){
    {
        std::lock_guard guard(lock);
        closing=true;
        ++epoch;
        queue.clear();
    }
    wake.notify_one();
    thread.join();
}
int Jobs::cancel() {
    std::lock_guard guard(lock);
    queue.clear();
    lastQueueWaitMs.store(0);
    return ++epoch;
}
bool Jobs::pendingPage(){
    std::lock_guard guard(lock);
    return !queue.empty() && queue.back().kind==Page;
}
Jobs::Stats Jobs::stats() const {
    std::lock_guard guard(lock);
    return {droppedDrafts.load(), overloadEvents.load(), int(queue.size()), lastQueueWaitMs.load()};
}
void Jobs::push(int token,Kind kind,Task task,quint64 segment) {
    {
        std::lock_guard guard(lock);
        if(closing || token!=current()) return;
        const auto now=std::chrono::steady_clock::now();
        // Coalesce scrolling page updates.
        if(kind==Page && !queue.empty() && queue.back().kind==Page){
            queue.pop_back();
        }
        // Per-segment single pending draft rule: newer draft replaces older draft for the same segment.
        if(kind==Draft){
            if(segment>0){
                auto it=std::remove_if(queue.begin(),queue.end(),[&](const Work& w){
                    return w.kind==Draft && w.segment==segment;
                });
                if(it!=queue.end()){
                    droppedDrafts.fetch_add(std::distance(it,queue.end()));
                    queue.erase(it,queue.end());
                }
            }else if(!queue.empty() && queue.back().kind==Draft){
                queue.pop_back();
                droppedDrafts.fetch_add(1);
            }
            // Also drop stale drafts from earlier segments when a newer segment arrives.
            if(segment>0){
                auto it=std::remove_if(queue.begin(),queue.end(),[&](const Work& w){
                    return w.kind==Draft && w.segment>0 && w.segment<segment;
                });
                if(it!=queue.end()){
                    droppedDrafts.fetch_add(std::distance(it,queue.end()));
                    queue.erase(it,queue.end());
                }
            }
            // When queue already carries >= 2 pending finals or wait > 500ms, skip speculative draft cleanly.
            auto finals=std::count_if(queue.begin(),queue.end(),[](const Work& w){return w.kind==Final;});
            if(finals>=2 || lastQueueWaitMs.load()>500){
                droppedDrafts.fetch_add(1);
                overloadEvents.fetch_add(1);
                return;
            }
        }
        // Final cancels any unstarted Draft of <= segment (never drop a whole Final silently when drafts can yield!).
        if(kind==Final){
            auto it=std::remove_if(queue.begin(),queue.end(),[&](const Work& w){
                return w.kind==Draft && (segment==0 || w.segment<=segment);
            });
            if(it!=queue.end()){
                droppedDrafts.fetch_add(std::distance(it,queue.end()));
                queue.erase(it,queue.end());
            }
            // Hard safety cap so memory remains strictly bounded even during prolonged CPU stall.
            auto finals=std::count_if(queue.begin(),queue.end(),[](const Work& w){return w.kind==Final;});
            if(finals>=8){
                overloadEvents.fetch_add(1);
                auto oldest=std::find_if(queue.begin(),queue.end(),[](const Work& w){return w.kind==Final;});
                if(oldest!=queue.end()) queue.erase(oldest);
            }
        }
        queue.push_back({token,kind,segment,now,std::move(task)});
    }
    wake.notify_one();
}

void Jobs::process(){
    std::unique_ptr<Context> context;
    int generation=-1;
    for(;;){
        Work work;
        {
            std::unique_lock guard(lock);
            auto ready=[&]{return closing || !queue.empty();};
            if(!context) wake.wait(guard,ready);
            else if(!wake.wait_for(guard,std::chrono::seconds(idleUnloadSec),ready)){
                guard.unlock();
                context.reset();
                continue;
            }
            if(closing) return;
            work=std::move(queue.front());
            queue.pop_front();
        }
        if(work.epoch!=current()) continue;
        const auto waitMs=std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now()-work.enqueuedAt).count();
        lastQueueWaitMs.store(waitMs);
        if(waitMs>500) overloadEvents.fetch_add(1);
        try {
            if(!context) context=std::make_unique<Context>();
            if(generation!=work.epoch) {
                context->lastPage=QString();
                context->lastFinalEn.clear();
                context->lastFinalZh.clear();
                context->lastDraftEn.clear();
                context->lastDraftSeg=0;
                generation=work.epoch;
            }
            work.run(*context);
        } catch(const std::exception& e) {
            error(work.epoch,QString::fromUtf8(e.what()));
        } catch(...) {error(work.epoch,"无法运行本地模型，请检查程序文件是否完整。");}
    }
}

// --- RefineLane ---

RefineLane::RefineLane():worker([this]{loop();}){}
RefineLane::~RefineLane(){
    {
        std::lock_guard<std::mutex> lk(mu);
        closing=true;
        hasPending=false;
        ++epoch;
    }
    cv.notify_one();
    if(worker.joinable()) worker.join();
}
int RefineLane::cancel(){
    std::lock_guard<std::mutex> lk(mu);
    hasPending=false;
    return ++epoch;
}
bool RefineLane::submit(int token, quint64 unitId, std::function<QString()> run, std::function<void(QString)> done){
    std::lock_guard<std::mutex> lk(mu);
    if(closing || token!=epoch.load() || circuitOpen()){
        skippedCount.fetch_add(1);
        return false;
    }
    if(hasPending) skippedCount.fetch_add(1);
    pending={token, unitId, std::move(run), std::move(done)};
    hasPending=true;
    cv.notify_one();
    return true;
}
void RefineLane::loop(){
    for(;;){
        Item item;
        {
            std::unique_lock<std::mutex> lk(mu);
            cv.wait(lk,[&]{return closing || hasPending;});
            if(closing) return;
            item=std::move(pending);
            hasPending=false;
        }
        if(item.epoch!=epoch.load()) continue;
        QString result;
        try {
            result=item.run();
        } catch(...) {
            result.clear();
        }
        if(result.trimmed().isEmpty()){
            consecutiveFailures.fetch_add(1);
            continue;
        }
        consecutiveFailures.store(0);
        if(item.epoch==epoch.load() && item.done){
            item.done(std::move(result));
        }
    }
}
}
