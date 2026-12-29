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
    size_t used=0, quiet=0, voiced=0, draftAt=0;
    quint64 segment=0;
    const size_t stride;
    Frame frame{};
    float peak=.02f;
    State(bool precise, Submit send):submit(std::move(send)),stride(precise?49:34) {
        vad.names();
        speech.reserve(220);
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
        const bool active=vad.detect(frame,std::min(100.f,.75f/peak))>(speech.empty()?.52f:.32f);
        if(speech.empty()) {
            if(!active) {
                if(pre.size()==13) pre.pop_front();
                pre.push_back(frame);
                return;
            }
            ++segment;
            speech.assign(pre.begin(),pre.end());
            pre.clear();
            voiced=quiet=0;
            draftAt=stride+speech.size();
        }
        speech.push_back(frame);
        if(active){++voiced;quiet=0;} else ++quiet;
        size_t n=speech.size();
        if(quiet>=(n>135?6:11) || n>=220) {
            size_t cut=n;
            if(n>=220 && quiet<4) {
                float low=1.e20f;
                for(size_t i=n-30;i<n;++i) {
                    auto& b=speech[i];
                    float e=std::inner_product(b.begin(),b.end(),b.begin(),0.f);
                    if(e<low) {low=e;cut=i;}
                }
            }
            if(voiced>=5) send(cut,true);
            speech.erase(speech.begin(),speech.begin()+cut);
            quiet=0; voiced=speech.size(); draftAt=stride;
        } else if(n>=draftAt && voiced>=8 && quiet<4) {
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
