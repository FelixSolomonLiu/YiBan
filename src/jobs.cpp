#include "jobs.h"
#include <algorithm>
#include <chrono>
namespace yiban {
Jobs::Jobs(Failure failure):error(std::move(failure)),thread([this]{process();}){}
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
    return ++epoch;
}
bool Jobs::pendingPage(){
    std::lock_guard guard(lock);
    return !queue.empty() && queue.back().kind==Page;
}
void Jobs::push(int token,Kind kind,Task task) {
    {
        std::lock_guard guard(lock);
        if(closing || token!=current()) return;
        // Coalesce scrolling and speculative captions. Limit backlog on a busy CPU.
        if(!queue.empty() && ((kind==Page && queue.back().kind==Page) ||
           ((kind==Draft || kind==Final) && queue.back().kind==Draft))) queue.pop_back();
        if(kind==Draft && queue.size()>=2) return;
        if(kind==Final) {
            auto finals=std::count_if(queue.begin(),queue.end(),[](auto& w){return w.kind==Final;});
            if(finals>=3) {
                auto draft=std::find_if(queue.begin(),queue.end(),[](auto& w){return w.kind==Draft;});
                if(draft!=queue.end()) queue.erase(draft);
                else {
                    auto it=std::find_if(queue.begin(),queue.end(),[](auto& w){return w.kind==Final;});
                    if(it!=queue.end()) queue.erase(it);
                }
            }
        }
        queue.push_back({token,kind,std::move(task)});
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
            else if(!wake.wait_for(guard,std::chrono::seconds(300),ready)){
                guard.unlock();
                context.reset();
                continue;
            }
            if(closing) return;
            work=std::move(queue.front());
            queue.pop_front();
        }
        if(work.epoch!=current()) continue;
        try {
            if(!context) context=std::make_unique<Context>();
            if(generation!=work.epoch) {
                context->lastPage=QString();
                context->lastFinalEn.clear();
                context->lastFinalZh.clear();
                generation=work.epoch;
            }
            work.run(*context);
        } catch(const std::exception& e) {
            error(work.epoch,QString::fromUtf8(e.what()));
        } catch(...) {error(work.epoch,"无法运行本地模型，请检查程序文件是否完整。");}
    }
}
}
