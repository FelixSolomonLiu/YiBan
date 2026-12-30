#include "audio.h"
#include "engine.h"
#include "reader.h"
#include "secrets.h"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QPainter>
#include <QRegularExpression>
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
    // Ensure repeated-clause input does not trigger runaway Hanzi loop output.
    auto loopCheck=engine.sentence("Sometimes, atoms act like solid particles, or a lot like billiard balls bouncing off each other, or bouncing off each other.");
    static const QRegularExpression hanLoop("([\\x{3400}-\\x{9fff}]{2,6})(?:[\\x{3400}-\\x{9fff}]{0,2}\\1){2,}");
    require(!loopCheck.contains(hanLoop),"no Hanzi loop");
    // Dogfood 2.2 regressions: curly quotes, unit pass-through, code skip, overlap merge, numeric false positives.
    auto curly=engine.sentence(QString::fromUtf8("\u201cI can\u2019t recommend this architecture enough,\u201d Dr. Reed said at 9:30 a.m."));
    require(curly.contains("推荐") && !curly.contains("：。"),"curly quotes & punctuation");
    require(engine.sentence("1.2 s")=="1.2 s" && engine.sentence("0.8 s")=="0.8 s","metric unit passthrough");
    require(engine.sentence("curl -X POST https://api.example.org/v2/translate").startsWith("curl -X POST"),"code passthrough");
    require(!engine.sentence("1 cold atom at a time",false,true).contains("〔请核对原文〕"),"spoken single digit");
    require(!engine.sentence("Salute zero.",false,true).contains("〔请核对原文〕"),"spoken zero");
    require(!engine.sentence("Left Column: Departure time is 09:30 a.m. from Platform 17.").contains("〔请核对原文〕"),"leading zero time");
    require(!engine.sentence("- Plan fee: $19.99/mo (refund: -$10.20, discount: 15%)").contains("〔请核对原文〕"),"currency plan fee");
    require(!engine.sentence("Use Ctrl+F8 for video, Ctrl+F9 for web, Ctrl+F10 to pause, Ctrl+F11 to stop.").contains("〔请核对原文〕"),"hotkey help text");
    require(Engine::mergeOverlap("gravity makes it tough to","to study these little atoms")=="study these little atoms","overlap merge");
    // 2.6.0 checks: DPAPI round-trip + legacy plaintext pass-through, hotkey parser, shared glossary matcher.
    const QString secret="sk-yiban-test-123456";
    const QString enc=protectSecret(secret);
    require(enc.startsWith("dpapi:") && !enc.contains("yiban-test") && unprotectSecret(enc)==secret,"DPAPI round-trip");
    require(unprotectSecret("legacy-plain")=="legacy-plain","DPAPI legacy pass-through");
    unsigned mods=0,vk=0;
    require(parseHotkey("Ctrl+F8",mods,vk) && (mods&MOD_CONTROL) && vk==VK_F8,"parseHotkey Ctrl+F8");
    require(parseHotkey("Alt+Shift+V",mods,vk) && (mods&MOD_ALT) && (mods&MOD_SHIFT) && vk=='V',"parseHotkey Alt+Shift+V");
    require(!parseHotkey("A",mods,vk),"parseHotkey rejects bare letter");
    const auto hits=Engine::matchingTerms("The Dragon capsule docks at the Cold Atom Lab.");
    require(hits.size()>=2,"shared matchingTerms");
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
