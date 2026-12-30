#include "audio.h"
#include <onnxruntime_cxx_api.h>
#include <deque>
#include <array>
#include <cmath>
#include <algorithm>
#include <numeric>

namespace yiban {
namespace {
constexpr size_t step=512;
constexpr size_t context=64;
using Frame=std::array<float,step>;

// All three inputs and all three outputs are preallocated and reused at 32 ms intervals.
class Vad {
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR,"YiBan"};
    Ort::SessionOptions opts;
    Ort::Session session{nullptr};
    Ort::MemoryInfo mem=Ort::MemoryInfo::CreateCpu(OrtArenaAllocator,OrtMemTypeDefault);
    std::array<float,step+context> input{};
    std::array<float,128> h{}, c{}, nextH{}, nextC{};
    float probability=0;
    std::vector<Ort::Value> in,out;
public:
    Vad() {
        env.DisableTelemetryEvents();
        opts.SetIntraOpNumThreads(1).SetInterOpNumThreads(1).DisableCpuMemArena();
        session=Ort::Session(env,L"models/silero_vad_v6.onnx",opts);
        const int64_t audioDims[]{1,step+context};
        const int64_t stateDims[]{1,1,128};
        in.push_back(Ort::Value::CreateTensor<float>(mem,input.data(),input.size(),audioDims,2));
        for(auto* v:{&h,&c})
            in.push_back(Ort::Value::CreateTensor<float>(mem,v->data(),v->size(),stateDims,3));
        auto shape=session.GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        for(auto& d:shape) if(d<1) d=1;
        out.push_back(Ort::Value::CreateTensor<float>(mem,&probability,1,shape.data(),shape.size()));
        for(auto* v:{&nextH,&nextC})
            out.push_back(Ort::Value::CreateTensor<float>(mem,v->data(),v->size(),stateDims,3));
    }
    float detect(const Frame& frame,float gain) {
        constexpr const char* inputNames[]={"input","h","c"};
        for(size_t i=0;i<step;++i) input[i+context]=frame[i]*gain;
        session.Run(Ort::RunOptions{nullptr},inputNames,in.data(),3,outputNames.data(),out.data(),3);
        std::copy_n(input.begin()+step,context,input.begin());
        h=nextH; c=nextC;
        return probability;
    }
    void names() {
        Ort::AllocatorWithDefaultOptions allocator;
        for(size_t i=0;i<3;++i) {
            namesStorage[i]=session.GetOutputNameAllocated(i,allocator).get();
            outputNames[i]=namesStorage[i].c_str();
        }
    }
private:
    std::array<std::string,3> namesStorage;
    std::array<const char*,3> outputNames{};
};
}

struct Segmenter::State {
    Vad vad;
    Submit submit;
    std::deque<Frame> pre;
    std::vector<Frame> speech;
    std::vector<float> probs;
    size_t used=0, quiet=0, voiced=0, draftAt=0;
    quint64 segment=0;
    const size_t firstDraft, stride;
    Frame frame{};
    float peak=.02f;
    State(bool precise, Submit send):submit(std::move(send)),
        firstDraft(precise?14:12),stride(precise?14:12) {
        vad.names();
        speech.reserve(180);
        probs.reserve(180);
    }
    void send(size_t count,bool final) {
        Clip clip{{},final,segment};
        clip.pcm.reserve(count*step);
        for(size_t i=0;i<count;++i)
            clip.pcm.insert(clip.pcm.end(),speech[i].begin(),speech[i].end());
        submit(std::move(clip));
    }
    void process() {
        peak=std::max(.004f,peak*.965f);
        for(float f:frame) peak=std::max(peak,std::abs(f));
        const float prob=vad.detect(frame,std::min(100.f,.75f/peak));
        const bool active=prob>(speech.empty()?.52f:.32f);
        if(speech.empty()) {
            if(!active) {
                if(pre.size()==8) pre.pop_front();
                pre.push_back(frame);
                return;
            }
            ++segment;
            speech.assign(pre.begin(),pre.end());
            probs.assign(pre.size(),0.f);
            pre.clear();
            voiced=quiet=0;
            draftAt=speech.size()+firstDraft;
        }
        speech.push_back(frame);
        probs.push_back(prob);
        if(active){++voiced;quiet=0;} else ++quiet;
        size_t n=speech.size();
        // Low-latency real-time cuts (~3.84 s max, quick drafts every ~0.4 s) with valley overlap to keep phrases intact.
        const bool pauseCut=quiet>=(n>60?5:7);
        const bool softPauseCut=n>=90 && quiet>=3;
        const bool hardCut=n>=120;
        if(pauseCut || softPauseCut || hardCut) {
            size_t cut=n;
            size_t keepOverlap=0;
            if(hardCut && quiet<3 && n>45) {
                // Search last 1.44 s preferring true quiet/low-probability frames so phrases stay intact.
                float bestScore=1.e20f;
                const size_t start=n>45?n-45:1;
                for(size_t i=start;i+1<n;++i) {
                    float vp=(probs[i-1]+probs[i]+probs[i+1])/3.f;
                    auto& b=speech[i];
                    float e=std::inner_product(b.begin(),b.end(),b.begin(),0.f)/float(step);
                    float score=vp*2.f+std::min(0.5f,e*4.f);
                    if(score<bestScore) {bestScore=score;cut=i;}
                }
                // Adaptive overlap: 0 frames at true quiet pauses to prevent duplicates, 0.35 s mid-speech.
                float cutEnergy=std::inner_product(speech[cut].begin(),speech[cut].end(),speech[cut].begin(),0.f)/float(step);
                if(probs[cut]<0.25f && cutEnergy<0.002f) keepOverlap=0;
                else keepOverlap=std::min<size_t>(11,cut);
            }
            if(voiced>=8 || (pauseCut && voiced>=6)) send(cut,true);
            const size_t eraseCount=cut-keepOverlap;
            speech.erase(speech.begin(),speech.begin()+eraseCount);
            probs.erase(probs.begin(),probs.begin()+eraseCount);
            if(!speech.empty()) ++segment;
            quiet=0; voiced=speech.size()>keepOverlap?speech.size()-keepOverlap:0;
            draftAt=speech.size()+(speech.size()<=keepOverlap+2?firstDraft:stride);
        } else if(n>=draftAt && voiced>=6 && quiet<4) {
            send(n,false);
            draftAt=n+stride;
        }
    }
};
Segmenter::Segmenter(bool precise,Submit submit):s(std::make_unique<State>(precise,std::move(submit))){}
Segmenter::~Segmenter()=default;
void Segmenter::push(float sample) {
    s->frame[s->used++]=sample;
    if(s->used==step) {s->used=0;s->process();}
}
}
