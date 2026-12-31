#include "audio.h"
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#include <wrl/client.h>
#include <cmath>
#include <array>
#include <algorithm>
#include <numbers>
#include <stdexcept>
#include <cstring>

namespace yiban {
using Microsoft::WRL::ComPtr;
namespace {
void check(HRESULT hr) {
    if(FAILED(hr)) throw std::runtime_error("Playback device unavailable (0x"+
        QString::number(unsigned(hr),16).toStdString()+")");
}
struct ComScope {
    HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    ~ComScope(){ if(SUCCEEDED(hr)) CoUninitialize(); }
};
ComPtr<IMMDeviceEnumerator> enumerator() {
    ComPtr<IMMDeviceEnumerator> p;
    check(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&p)));
    return p;
}
Endpoint describe(IMMDevice* device) {
    LPWSTR id=nullptr;
    check(device->GetId(&id));
    QString key=QString::fromWCharArray(id);
    CoTaskMemFree(id);
    ComPtr<IPropertyStore> props;
    check(device->OpenPropertyStore(STGM_READ,&props));
    PROPVARIANT v{};
    check(props->GetValue(PKEY_Device_FriendlyName,&v));
    QString label=v.vt==VT_LPWSTR ? QString::fromWCharArray(v.pwszVal) : key;
    PropVariantClear(&v);
    return {key,label};
}

// Polyphase windowed-sinc filter. Preserve fractional phase across WASAPI packets.
class Resampler {
    static constexpr int taps=32, phases=128;
    float table[phases][taps]{}, buffer[taps*2]{};
    int rate, cursor=0, phase=0;
    Segmenter& stream;
public:
    Resampler(int hz,Segmenter& dest):rate(hz),stream(dest) {
        const double cutoff=std::min(1.,16000./rate)*.94;
        for(int p=0;p<phases;++p) {
            double total=0;
            for(int i=0;i<taps;++i) {
                double x=(i-16)+double(p)/phases;
                double a=x*cutoff*std::numbers::pi;
                double w=.5+.5*std::cos(std::numbers::pi*x/16.);
                double v=(std::abs(a)<1.e-9?1.:std::sin(a)/a)*w;
                table[p][i]=float(v); total+=v;
            }
            for(float& x:table[p]) x/=float(total);
        }
    }
    void push(float x) {
        if(rate==16000){stream.push(x);return;}
        buffer[cursor]=buffer[cursor+taps]=x;
        cursor=(cursor+1)%taps;
        phase+=16000;
        while(phase>=rate) {
            phase-=rate;
            const auto& filter=table[phase*phases/16000];
            float val=0;
            for(int i=0;i<taps;++i) val+=buffer[cursor+i]*filter[i];
            stream.push(val);
        }
    }
};

class Downmix {
    bool fp;
    int bits,channels;
public:
    explicit Downmix(WAVEFORMATEX* fmt):bits(fmt->wBitsPerSample),channels(fmt->nChannels) {
        bool pcm=fmt->wFormatTag==WAVE_FORMAT_PCM;
        fp=fmt->wFormatTag==WAVE_FORMAT_IEEE_FLOAT;
        if(fmt->wFormatTag==WAVE_FORMAT_EXTENSIBLE && fmt->cbSize>=22) {
            auto ext=reinterpret_cast<WAVEFORMATEXTENSIBLE*>(fmt);
            fp=ext->SubFormat==KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
            pcm=ext->SubFormat==KSDATAFORMAT_SUBTYPE_PCM;
        }
        if(!channels || !(fp && bits==32) && !(pcm && (bits==16||bits==24||bits==32)))
            throw std::runtime_error("Unsupported playback sample format");
    }
    float read(const BYTE* bytes) const {
        float value=0;
        for(int c=0;c<channels;++c) {
            if(fp) { float v; std::memcpy(&v,bytes,4); value+=v; }
            else {
                int32_t v=0;
                std::memcpy(reinterpret_cast<BYTE*>(&v)+4-bits/8,bytes,bits/8);
                value+=float(v)/2147483648.f;
            }
            bytes+=bits/8;
        }
        return value/channels;
    }
};
}

std::vector<Endpoint> speakers() {
    ComScope com;
    auto api=enumerator();
    ComPtr<IMMDeviceCollection> devices;
    check(api->EnumAudioEndpoints(eRender,DEVICE_STATE_ACTIVE,&devices));
    UINT count=0;
    check(devices->GetCount(&count));
    std::vector<Endpoint> list;
    for(UINT i=0;i<count;++i) {
        ComPtr<IMMDevice> d;
        if(SUCCEEDED(devices->Item(i,&d))) list.push_back(describe(d.Get()));
    }
    return list;
}

void loopback(std::stop_token stop,QString id,bool precise,const AudioCallbacks& cb,int draftIntervalMs) {
    ComScope com;
    check(com.hr);
    if(stop.stop_requested())return;
    auto api=enumerator();
    ComPtr<IMMDevice> endpoint;
    if(id.isEmpty()) check(api->GetDefaultAudioEndpoint(eRender,eConsole,&endpoint));
    else check(api->GetDevice(id.toStdWString().c_str(),&endpoint));
    ComPtr<IAudioClient> client;
    check(endpoint->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,
                              reinterpret_cast<void**>(client.GetAddressOf())));
    WAVEFORMATEX* format=nullptr;
    check(client->GetMixFormat(&format));
    std::unique_ptr<WAVEFORMATEX,decltype(&CoTaskMemFree)> fmt(format,CoTaskMemFree);
    Downmix mix(format);
    if(stop.stop_requested())return;
    Segmenter segment(precise,cb.submit,draftIntervalMs);
    if(stop.stop_requested())return;
    Resampler resample(int(format->nSamplesPerSec),segment);
    std::unique_ptr<void,decltype(&CloseHandle)> event(CreateEventW(nullptr,FALSE,FALSE,nullptr),CloseHandle);
    if(!event) throw std::runtime_error("No WASAPI event handle");
    check(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_LOOPBACK|AUDCLNT_STREAMFLAGS_EVENTCALLBACK,1000000,0,format,nullptr));
    check(client->SetEventHandle(event.get()));
    ComPtr<IAudioCaptureClient> capture;
    check(client->GetService(IID_PPV_ARGS(&capture)));
    if(stop.stop_requested()) return;
    check(client->Start());
    cb.ready(describe(endpoint.Get()).label);
    auto lastSound=GetTickCount64(),lastMeter=lastSound;
    float peak=0;
    std::vector<float> mono;
    mono.reserve(format->nSamplesPerSec/8);
    while(!stop.stop_requested()) {
        auto status=WaitForSingleObject(event.get(),65);
        if(status==WAIT_FAILED) throw std::runtime_error("WASAPI wait failed");
        UINT32 frames=0;
        check(capture->GetNextPacketSize(&frames));
        if(!frames && status==WAIT_TIMEOUT && GetTickCount64()-lastSound<850) {
            for(int i=0;i<1040;++i) segment.push(0);
        }
        while(frames && !stop.stop_requested()) {
            BYTE* data=nullptr;
            DWORD flags=0;
            check(capture->GetBuffer(&data,&frames,&flags,nullptr,nullptr));
            mono.resize(frames);
            bool silent=(flags&AUDCLNT_BUFFERFLAGS_SILENT)!=0 || !data;
            for(UINT32 i=0;i<frames;++i)
                mono[i]=silent?0.f:mix.read(data+i*format->nBlockAlign);
            check(capture->ReleaseBuffer(frames));
            for(float sample:mono) {
                peak=std::max(peak,std::abs(sample));
                resample.push(sample);
            }
            lastSound=GetTickCount64();
            check(capture->GetNextPacketSize(&frames));
        }
        if(GetTickCount64()-lastMeter>=90) {
            cb.meter(peak);peak=0;lastMeter=GetTickCount64();
        }
    }
    client->Stop();
}
}
