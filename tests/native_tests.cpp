#include "audio.h"
#include "engine.h"
#include "reader.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QPainter>
#include <QElapsedTimer>
#include <future>
#include <windows.h>
#include <psapi.h>
#include <iostream>
#include <QtEndian>
using namespace yiban;
void require(bool ok,const char* context){if(!ok) throw std::runtime_error(context);}
int main(int argc,char** argv) try{
    QApplication app(argc,argv);
    QDir::setCurrent(app.applicationDirPath());
    const auto args=app.arguments();
    require(Engine::split("Dr. Smith is here. Welcome!").size()==2,"split");
    require(Engine::split(QString(1000,'x')).join("").size()==1000,"long input");
    require(Engine::trimEcho("I like the new green house. I like the new house.",1.8)=="I like the new green house. I like the new house.","preserve qualifier");
    const QString change="I want to leave at 3. I want to leave at 5.";
    require(Engine::trimEcho(change,1.8)==change,"preserve different numbers");
    Engine engine;
    require(engine.sentence("Sign in")=="登录","glossary");
    require(engine.sentence("https://example.org")=="https://example.org","address");
    auto sentence=engine.sentence("The meeting will start at 9 tomorrow morning.");
    std::cout<<sentence.toStdString()<<std::endl;
    require(sentence.contains("明天") && sentence.contains("会议"),"translation");
    QImage image(590,100,QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter p(&image);
    p.setFont(QFont("Arial",19)); p.drawText(20,55,"This is an English website.");p.end();
    auto text=std::async(std::launch::async,[&]{return Reader{}.read(image);}).get();
    std::cout<<text.toStdString()<<std::endl;
    require(text.contains("English website"),"OCR");
    int final=0;
    bool best=args.contains("--precise");
    Segmenter vad(best,[&](Clip c){if(c.final) ++final;});
    for(int i=0;i<32000;++i) vad.push(0);
    require(!final,"silence");
    engine.prepareSpeech(best);
    std::vector<double> timings;
    for(auto arg:args.mid(1)){
        if(!arg.endsWith(".wav")) continue;
        QFile file(arg);require(file.open(QIODevice::ReadOnly),"WAV");
        auto data=file.readAll();
        auto pos=data.indexOf("data",36);require(pos>0 && pos+8<=data.size() &&
            data.startsWith("RIFF") && data.mid(8,4)=="WAVE" &&
            qFromLittleEndian<quint16>(data.constData()+20)==1 &&
            qFromLittleEndian<quint16>(data.constData()+22)==1 &&
            qFromLittleEndian<quint32>(data.constData()+24)==16000 &&
            qFromLittleEndian<quint16>(data.constData()+34)==16,"Requires PCM 16-bit mono 16kHz WAV");
        auto bytes=qFromLittleEndian<quint32>(data.constData()+pos+4);
        require(bytes>0 && bytes%2==0 && bytes<=data.size()-pos-8,"WAV data length");
        std::vector<float> samples;
        for(qsizetype i=pos+8;i+1<pos+8+bytes;i+=2)
            samples.push_back(short(uchar(data.at(i))+256*uchar(data.at(i+1)))/32768.f);
        int before=final;
        for(float f:samples) vad.push(f);
        for(int j=0;j<16000;++j) vad.push(0);
        require(final>before,"voice activity");
        if(timings.empty()) engine.sentence(engine.recognize(samples,true));
        engine.forget();
        QElapsedTimer clock; clock.start();
        auto en=engine.recognize(samples,true);
        auto zh=engine.sentence(en);
        double ms=clock.nsecsElapsed()/1e6;
        timings.push_back(ms);
        std::cout<<ms<<"ms | "<<en.toStdString()<<" | "<<zh.toStdString()<<std::endl;
        require(!zh.isEmpty(),"speech translation");
    }
    if(!timings.empty()) {
        std::sort(timings.begin(),timings.end());
        PROCESS_MEMORY_COUNTERS stats{};
        GetProcessMemoryInfo(GetCurrentProcess(),&stats,sizeof stats);
        std::cout<<"median "<<timings[timings.size()/2]<<" ms, working set "<<stats.WorkingSetSize/1048576.<<" MiB\n";
    }
    engine.unload();
    std::cout<<"PASS\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
