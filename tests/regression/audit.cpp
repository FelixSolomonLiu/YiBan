// Black-box and component probes for YiBan. Synthetic inputs only.
// Link to the product objects from a matching CMake Release build.
#include "panel.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>
#include <QStandardPaths>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QScrollBar>
#include <QFile>
#include <QTextDocument>
#include <QPointer>
#include <QTimer>
#include <iostream>
#include <windows.h>
#include <psapi.h>
#include <functional>
using namespace yiban;
static int failures=0;
static QString dir;
static void out(QString s){std::cout<<s.toStdString()<<std::endl;}
static void check(QString id,bool ok,QString s){
    out((ok?"PASS ":"FAIL ")+id+" | "+s);
    if(!ok)++failures;
}
static void shot(QWidget* w,QString file){
    if(!w || !w->grab().save(dir+"/"+file+".png"))throw std::runtime_error("cannot grab own widget");
}
static void spin(int ms){
    QElapsedTimer t;t.start();
    do {QApplication::processEvents(); QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QThread::msleep(5);}while(t.elapsed()<ms);
}
template<typename F> bool until(F pred,int ms=8000){
    QElapsedTimer t;t.start();while(!pred() && t.elapsed()<ms)spin(10);return pred();
}
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static QPushButton* btn(QWidget* w,QString key){
    for(auto b:w->findChildren<QPushButton*>()){
        if(b->isVisibleTo(w) && (b->toolTip().startsWith(key) || b->text().trimmed()==key))return b;
    }
    throw std::runtime_error(("button missing "+key).toStdString());
}
static QString state(QWidget* w){
    QStringList t;
    for(auto l:w->findChildren<QLabel*>())
        if(l->isVisibleTo(w)&&!l->text().isEmpty())t<<l->text();
    return t.join(" / ");
}
template<class T> T* window(QString title){
    for(auto w:qApp->topLevelWidgets())if(w->isVisible() && w->windowTitle()==title)return dynamic_cast<T*>(w);
    return nullptr;
}
static QWidget* records(Panel& p){
    btn(&p,"本次记录")->click();spin(70);
    auto hist=window<QWidget>("译伴 · 本次记录");require(hist,"no history");return hist;
}
static void hot(Panel& p,int k){
    PostMessageW(reinterpret_cast<HWND>(p.winId()),WM_HOTKEY,430+k,0);
}
static QStringList numbered(int count,int first=1){
    QStringList lines;for(int i=0;i<count;++i)lines<<QString::number(first+i).rightJustified(3,'0');
    return lines;
}
static void echoCases(){
    QStringList samples={
        "We should not leave right now. We should leave right now.",
        "The price was 20 dollars today. The price was dollars today.",
        "Please send me the final report. Please send me the final report.",
        "We will arrive at 7 tomorrow. We will arrive at 8 tomorrow.",
        "We should never ignore this issue. We should ignore this issue."
    };
    for(auto s:samples){
        out("echo input | "+s);
        out("echo 2s | "+Engine::trimEcho(s,2));
    }
    check("ECHO-NEG",Engine::trimEcho(samples[0],2)==samples[0],"keep both clauses when negation changes");
    check("ECHO-NUM",Engine::trimEcho(samples[3],2)==samples[3],"distinguish 7 and 8");
    check("ECHO-LONG",Engine::trimEcho(samples[0],4)==samples[0],"longer duration control");
    check("ECHO-DUP",Engine::trimEcho(samples[2],2)==Engine::split(samples[2]).front(),"exact repetition");
}
struct TextUI {
    Panel panel;
    QPlainTextEdit *input=nullptr,*target=nullptr;
    TextUI(){
        panel.show();spin(90);btn(&panel,"文本翻译")->click();spin(40);
        for(auto e:panel.findChildren<QPlainTextEdit*>())
            if(e->isReadOnly())target=e;else input=e;
        require(input && target && input->isVisible(),"text widgets");
    }
    void start(QString s){
        input->setPlainText(s);btn(&panel,"翻译文本")->click();
    }
    bool done(){return state(&panel).contains("翻译完成");}
};
static void textCases(){
    echoCases();
    TextUI t;
    auto& w=t.panel;
    t.input->setPlainText("Outdated text.");
    spin(60);t.input->setPlainText("Sign in");
    check("DEBOUNCE",until([&]{return t.target->toPlainText()=="登录";}),"new input wins");
    t.input->setPlainText("Sign out");
    spin(65);hot(w,3);spin(950);
    check("TEXT-STOP",t.target->toPlainText()=="退出登录","after Ctrl+F11 text="+t.target->toPlainText()+" status="+state(&w));
    shot(&w,"text-stop");
    t.start("Sign out");require(until([&]{return t.done();}),"complete manual retry");
    check("TEXT-RETRY",t.target->toPlainText()=="退出登录","manual retry");
    auto rows=numbered(130);
    t.start(rows.join('\n'));require(until([&]{return t.done();}),"130 lines");
    check("TEXT-ALL",t.target->toPlainText()==rows.join('\n'),"130 numbers delivered");
    auto h=records(w);auto log=h->findChild<QTextBrowser*>();
    auto got=log->toPlainText().split('\n',Qt::SkipEmptyParts);
    check("HISTORY-120",got.size()==120 && got.contains("130") && !got.contains("001"),
        QString("rows=%1 first=%2 last=%3 contains130=%4").arg(got.size()).arg(got.value(0),got.value(got.size()-1)).arg(got.contains("130")));
    shot(h,"history-top");log->verticalScrollBar()->setValue(log->verticalScrollBar()->maximum());spin(60);shot(h,"history-bottom");
    btn(h,"清空")->click();spin(50);check("HISTORY-CLEAR",log->toPlainText().isEmpty(),"clear visible log");
    h->close();spin(60);
    QString paragraph="Sign in\nHome\nThe city wakes up at sunrise.\nNew students can borrow books from the library.\nThe next train will leave in ten minutes.\nPlease bring your ticket.\nThe meeting will start at nine tomorrow morning.\nAll students can borrow books for free.\nSign out";
    t.start(paragraph);
    require(until([&]{return !t.target->toPlainText().isEmpty();}),"first batch");
    auto before=t.target->toPlainText().count('\n')+1;
    btn(&w,"网页框选")->click();spin(300);btn(&w,"文本翻译")->click();
    until([&]{return t.target->toPlainText().endsWith("退出登录");},5000);
    auto current=t.target->toPlainText();
    check("TEXT-SWITCH",current.endsWith("退出登录"),QString("input=9 before=%1 after=%2 last=%3 status=%4")
        .arg(before).arg(current.count('\n')+1).arg(current.section('\n',-1),state(&w)));
    shot(&w,"text-after-switch");
    btn(&w,"翻译文本")->click();
    check("TEXT-CONTROL",until([&]{return t.target->toPlainText().endsWith("退出登录");}),"manual retry produces last line");
    shot(&w,"text-complete");
    auto exact=QStringList();
    for(int i=0;i<120;++i) exact<<QString((i==0)?200:199,'1');
    auto full=exact.join('\n');require(full.size()==24000,"input length");
    t.start(full);
    check("LIMIT-EXACT",until([&]{return t.done();})&&t.target->toPlainText()==full,"24,000 characters accepted without loss");
    t.start(QString(24001,'a'));spin(100);
    check("LIMIT",state(&w).contains("24,000"),"over limit reports error");
    t.start("Home\nSign out");require(until([&]{return t.done();}),"recover");
    t.start("123");spin(65);
    btn(&w,"清空")->click();spin(600);
    check("TEXT-CLEAR",t.target->toPlainText().isEmpty()&&t.input->toPlainText().isEmpty(),"clear both");
    t.start("Home\nSign in\nSign out");require(until([&]{return t.done();}),"history populate");
    auto hist=records(w);auto l=hist->findChild<QTextBrowser*>();auto base=l->toPlainText();
    hist->close();spin(90);
    btn(&w,"翻译文本")->click();require(until([&]{return t.done();}),"repeat");
    hist=records(w);auto latest=hist->findChild<QTextBrowser*>()->toPlainText();
    out(QString("INFO repeat translation | occurrences of 登录 button English Sign in before=%1 after=%2").arg(base.count("Sign in")).arg(latest.count("Sign in")));
    hist->close();spin(50);
    btn(&w,"网页框选")->click();btn(&w,"框选翻译区域")->click();spin(340);
    auto pad=window<Selection>("译伴 · 框选");require(pad,"no selection");
    QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(pad,&esc);spin(80);
    check("ESC",w.isVisible()&&!window<Selection>("译伴 · 框选"),"Esc restores panel");
}


#include <ctranslate2/translator.h>
#include <sentencepiece_processor.h>
static void rawModel(const QStringList& src){
    using namespace ctranslate2;
    ReplicaPoolConfig pool{4,0,-1};
    Translator translator("models/en-zh/model",Device::CPU,ComputeType::INT8,std::vector<int>{0},false,pool);
    sentencepiece::SentencePieceProcessor sp;
    require(sp.Load("models/en-zh/sentencepiece.model").ok(),"tokenizer");
    TranslationOptions opts;
    opts.beam_size=3;opts.max_decoding_length=210;opts.repetition_penalty=1.04f;
    opts.no_repeat_ngram_size=5;opts.replace_unknowns=true;
    std::vector<std::vector<std::string>> input;
    QStringList lines;
    for(int i=2;i<src.size();++i)if(i!=9){
        input.push_back(sp.EncodeAsPieces(src[i].toStdString()));
        lines<<src[i];
    }
    auto result=translator.translate_batch(input,opts,6);
    for(int i=0;i<lines.size();++i){
        QString raw;
        for(auto& piece:result.at(i).hypotheses.at(0))raw+=QString::fromStdString(piece);
        out("RAW "+lines[i]+" | "+raw);
    }
}

static void qualityCases(){
    Engine e;
    const QStringList src={
        "Home","Sign in","Do not share this link.","The fee is $19.99 per month.",
        "The meeting starts at 9:30 a.m. on June 5, 2026.",
        "Your order ID is YB-2048.","The temperature dropped from 5 to -7 degrees.",
        "Send the file to team@example.org before Friday.",
        "Visit https://example.org/help?id=8 for instructions.",
        "https://example.org/help?id=8","The update is available for Windows 11.",
        "I can't recommend this book enough.","This is not uncommon.",
        "There are 1,250 items in stock.","The discount is 15% until Friday.",
        "The train leaves in ten minutes.","Save changes?","Open Settings and click Download.",
        "The app handles C++ and C# examples.","When the light turns green, press Enter."
    };
    Pairs pairs=e.translate(src);
    for(auto& p:pairs)out(p.en+" | "+p.zh);
    check("Q-EMAIL",pairs[7].zh.contains("team@example.org"),"embedded email preserved verbatim");
    check("Q-URL",pairs[8].zh.contains("https://example.org/help?id=8"),"embedded URL preserved verbatim");
    check("Q-URL-ONLY",pairs[9].zh==src[9],"standalone URL preserved verbatim");
    check("Q-ID",pairs[5].zh.contains("YB-2048"),"order number preserved");
    check("Q-MONEY",pairs[3].zh.contains("19.99"),"decimal price preserved");
    check("Q-PCT",pairs[14].zh.contains("15%")||pairs[14].zh.contains("15％")||pairs[14].zh.contains("百分之十五"),"percentage preserved");
    check("Q-CODE",pairs[18].zh.contains("C++")&&pairs[18].zh.contains("C#"),"languages preserved");
    QStringList urls={"https://example.org/privacy","https://example.org/register","https://example.org/download"};
    for(auto& url:urls){
        auto full="Please visit "+url+" for more details.";
        auto translation=e.sentence(full);out(full+" | "+translation);
    }
    auto parts=Engine::split("Dr. Reed arrives at 9 a.m. Please wait here.");
    out("INFO sentence boundary | "+parts.join(" || "));
    check("SPLIT-AM",parts.size()==2 && parts[1]=="Please wait here.","time abbreviation at end of sentence");
    check("Q-NEGATIVE",pairs[6].zh.contains("-7")||pairs[6].zh.contains("零下")||pairs[6].zh.contains("负七")||pairs[6].zh.contains("负7"),"negative temperature preserved");
    check("Q-USD",pairs[3].zh.contains("$")||pairs[3].zh.contains("美元")||pairs[3].zh.contains("美金")||pairs[3].zh.contains("USD"),"keep currency identity or symbol");
    TextUI t;
    t.start(src.mid(3,6).join('\n'));
    require(until([&]{return t.done();}),"quality text copy");
    shot(&t.panel,"identifiers");
    out("PANEL "+t.target->toPlainText().replace('\n'," / "));
    rawModel(src);
    auto safe=documentHtml({{"<img src='internal'>","<b>测试</b>"}},true,18);
    check("HTML-ESCAPE",safe.contains("&lt;img") && !safe.contains("<img"),"show angle brackets as text");
}

static void scaleCases(){
    Panel w;
    w.show();spin(260);
    auto screen=w.screen()->availableGeometry(), box=w.frameGeometry();
    auto b=btn(&w,"开始视频翻译");
    QRect action(b->mapToGlobal(QPoint(0,0)),b->size());
    auto fmt=[](QRect r){return QString("%1,%2,%3x%4").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());};
    out(QString("INFO devicePixelRatio=%1 workArea=%2 window=%3 CTA=%4")
        .arg(w.devicePixelRatioF()).arg(fmt(screen),fmt(box),fmt(action)));
    check("DPI-SIZE",w.height()<=screen.height()&&w.width()<=screen.width(),"window fits available logical pixels");
    check("DPI-PRIMARY",screen.contains(action),"complete video action on screen at startup");
    auto visible=w.rect().intersected(screen.translated(-w.geometry().topLeft()));
    if(!visible.isEmpty())w.grab(visible).save(dir+"/visible.png");
    btn(&w,"网页框选")->click();spin(50);
    auto webAction=btn(&w,"框选翻译区域");
    check("DPI-WEB",screen.contains(QRect(webAction->mapToGlobal(QPoint()),webAction->size())),"complete web action");
    btn(&w,"文本翻译")->click();spin(100);
    auto b2=btn(&w,"翻译文本");
    check("DPI-TEXT",screen.contains(QRect(b2->mapToGlobal(QPoint(0,0)),b2->size())),"complete text action on screen at startup");
    int focusable=0,buttons=0;
    for(auto b:w.findChildren<QPushButton*>())if(b->isVisible()){
        ++buttons;if(b->focusPolicy()&Qt::TabFocus)++focusable;
    }
    check("KEYBOARD",buttons>0 && focusable==buttons,QString("tab-focusable buttons=%1/%2").arg(focusable).arg(buttons));
    w.resize(540,360);spin(80);
    auto scroll=w.findChild<QScrollArea*>();
    check("DPI-COMPACT",w.rect().contains(QRect(b2->mapTo(&w,QPoint()),b2->size())) &&
        scroll && scroll->verticalScrollBar()->maximum()>0 && scroll->horizontalScrollBar()->maximum()>0,
        "540 x 360 logical window retains action and scrollable settings");
}

#include <QPainter>
#include <future>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
static QString plainOCR(const QImage& original){
    using namespace winrt::Windows;
    using namespace Graphics::Imaging;
    auto ocr=Media::Ocr::OcrEngine::TryCreateFromLanguage(Globalization::Language(L"en-US"));
    if(!ocr)throw std::runtime_error("English OCR missing");
    auto img=original.scaled(original.size()*2.25,Qt::IgnoreAspectRatio,Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_RGB32);
    Storage::Streams::DataWriter writer;
    writer.WriteBytes({img.constBits(),img.constBits()+img.sizeInBytes()});
    auto bitmap=SoftwareBitmap::CreateCopyFromBuffer(writer.DetachBuffer(),BitmapPixelFormat::Bgra8,
        img.width(),img.height(),BitmapAlphaMode::Ignore);
    writer.Close();
    auto result=ocr.RecognizeAsync(bitmap).get();bitmap.Close();
    QStringList all;
    for(auto l:result.Lines())all<<QString::fromWCharArray(l.Text().c_str());
    return all.join(" | ");
}
static void mouseTest(QWidget* w,QEvent::Type type,QPoint point){
    QMouseEvent e(type,point,w->mapToGlobal(point),Qt::LeftButton,
        type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(w,&e);
}
static void webCases(){
    QImage numbers(572,294,QImage::Format_RGB32);numbers.fill(Qt::white);
    QPainter p(&numbers);
    QFont f("Arial");f.setPixelSize(26);p.setFont(f);p.setPen(Qt::black);
    p.drawText(30,40,"Order total");
    p.drawText(30,81,"$129.50");
    p.drawText(30,137,"Departure time");
    p.drawText(30,176,"09:30");
    p.drawText(30,230,"Platform");
    p.drawText(30,269,"17");p.end();
    numbers.save(dir+"/card.png");
    auto raw=std::async(std::launch::async,[&]{
        Reader r;
        return std::pair{plainOCR(numbers),r.read(numbers)};
    }).get();
    out("Windows OCR | "+raw.first);
    out("YiBan Reader | "+QString(raw.second).replace("\n"," | "));
    check("OCR-ONLY-NUM",raw.second.contains("129")&&raw.second.contains("09:30")&&raw.second.contains("17"),"amount/time/platform remain with labels");
    QImage table(850,180,QImage::Format_RGB32);table.fill(Qt::white);
    {
        QPainter painter(&table);painter.setFont(f);painter.setPen(Qt::black);
        painter.drawText(24,58,"Apples $12.99");painter.drawText(470,58,"Oranges $34.50");
        painter.drawText(24,134,"Pears $7.25");painter.drawText(470,134,"Lemons $8.50");
    }
    auto cells=std::async(std::launch::async,[&]{Reader reader;return reader.read(table);}).get().simplified();
    out("TABLE | "+cells);table.save(dir+"/columns.png");
    check("OCR-TWO-COLUMNS",cells.contains("Apples $12.99") && cells.contains("Oranges $34.50") &&
        cells.contains("Pears $7.25") && cells.contains("Lemons $8.50"),"two columns preserve label/value association");
    TextUI t;
    t.start("Green apples are on sale.");
    require(until([&]{return t.done();}),"seed history");
    btn(&t.panel,"网页框选")->click();
    QLabel card;
    card.setWindowFlags(Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint);
    card.setGeometry(90,120,numbers.width(),numbers.height());
    card.setPixmap(QPixmap::fromImage(numbers));card.show();card.raise();spin(120);
    btn(&t.panel,"框选翻译区域")->click();
    auto pad=[&]()->Selection*{
        for(auto w:qApp->topLevelWidgets())if(w->isVisible()&&w->windowTitle()=="译伴 · 框选"&&
           w->geometry().contains(card.geometry()))return dynamic_cast<Selection*>(w);
        return nullptr;
    };
    require(until(pad),"selection");
    auto area=pad();
    mouseTest(area,QEvent::MouseButtonPress,area->mapFromGlobal(card.geometry().topLeft()));
    mouseTest(area,QEvent::MouseButtonRelease,area->mapFromGlobal(card.geometry().bottomRight()));
    auto pop=window<Float>("译伴 · 网页翻译");require(pop,"web reader");
    auto b=pop->findChild<QTextBrowser*>();
    require(until([&]{return b->toPlainText().contains("Platform",Qt::CaseInsensitive);}),"first page");
    spin(100);
    out("FLOAT | "+b->toPlainText().replace('\n'," / "));
    check("OCR-PAGE-NUM",b->toPlainText().contains("129")&&b->toPlainText().contains("09:30")&&b->toPlainText().contains("17"),"numeric rows on actual web card");
    shot(pop,"number-page");
    btn(pop,"双语或仅中文")->click();spin(40);
    const auto valuesOnce=[](const QString& text){
        return text.count("$129.50")==1 && text.count("09:30")==1 && text.count("17")==1;
    };
    check("WEB-VALUES-ZH",valuesOnce(b->toPlainText()),"Chinese-only view retains each value once");
    btn(pop,"双语或仅中文")->click();spin(40);
    check("WEB-VALUES-DUAL",valuesOnce(b->toPlainText()),"bilingual view retains each value once");
    btn(pop,"暂停或继续")->click();
    auto old=b->toPlainText();
    card.setStyleSheet("font:24px Arial;background:white;color:#111923;padding:20px;");
    card.setText("The train leaves in ten minutes.\nPlease bring your ticket.");
    spin(1300);
    check("WEB-PAUSE",b->toPlainText()==old,"pause freezes page");
    btn(pop,"暂停或继续")->click();
    check("WEB-RESUME",until([&]{return b->toPlainText().contains("ticket");}),"resume reads new page");
    auto now=b->toPlainText();shot(pop,"resumed");
    btn(pop,"暂停或继续")->click();spin(130);
    btn(pop,"暂停或继续")->click();spin(1300);
    btn(pop,"本次记录")->click();spin(140);
    auto h=window<QWidget>("译伴 · 本次记录");require(h,"page history");
    auto log=h->findChild<QTextBrowser*>()->toPlainText();
    check("WEB-VALUES-HISTORY",valuesOnce(log),"history retains each value once");
    out("WEB-HISTORY | "+log.replace("\n"," / "));
    check("WEB-DUP",log.count("bring your ticket")==1,QString("same page after pause copies=%1").arg(log.count("bring your ticket")));
    h->resize(700,560);
    h->move(67,57);h->raise();spin(2500);
    auto later=b->toPlainText();
    out("WEB-OVERLAP | "+later.replace("\n"," / "));
    check("WEB-SELF",b->toPlainText()==now,"history window over card must not replace page");
    shot(pop,"history-overlap");
    h->close();spin(1000);
    card.setText("");spin(1800);
    check("WEB-BLANK",b->toPlainText().trimmed().isEmpty(),"clears on blank page");
    PostMessageW(reinterpret_cast<HWND>(t.panel.winId()),WM_APP+31,0,0);spin(240);
    check("WAKE",window<Float>("译伴 · 网页翻译")!=nullptr,"second-launch message preserves current session");
    if(window<Float>("译伴 · 网页翻译")){hot(t.panel,3);spin(200);}
    card.hide();
    check("RETURN",t.panel.isVisible(),"panel is reachable");
}
static void stressCases(){
    TextUI t;
    auto edit=t.target;
    int changes=0;qlonglong sumLength=0;
    QObject::connect(edit,&QPlainTextEdit::textChanged,[&]{++changes;sumLength+=edit->document()->characterCount()-1;});
    out("INFO measurement includes UI updates. Generation uses numbers, no neural inference");
    for(int rows:{100,500,1000,2000}){
        auto all=numbered(rows).join('\n');
        t.input->setPlainText(all);changes=0;sumLength=0;
        QElapsedTimer timer;timer.start();qint64 tick=0,delay=0;
        QTimer pulse;
        QObject::connect(&pulse,&QTimer::timeout,[&]{delay=std::max(delay,timer.elapsed()-tick);tick=timer.elapsed();});
        pulse.start(15);btn(&t.panel,"翻译文本")->click();
        bool done=until([&]{return t.done();},18000);
        auto ms=timer.elapsed();delay=std::max(delay,ms-tick);pulse.stop();
        PROCESS_MEMORY_COUNTERS memory{};
        GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof memory);
        out(QString("INFO rows=%1 chars=%2 ms=%3 maxGapMs=%4 updates=%5 renderedChars=%6 peakMiB=%7")
            .arg(rows).arg(all.size()).arg(ms).arg(delay).arg(changes).arg(sumLength)
            .arg(memory.PeakWorkingSetSize/1048576.,0,'f',1));
        check("LOAD-"+QString::number(rows),done && edit->toPlainText()==all,"all rows match");
        if(rows==2000)check("UI-LAG",delay<=200,"proposed max GUI heartbeat gap 200 ms on test PC");
        spin(130);
    }
    for(int i=0;i<30;++i){
        t.start("This request should become stale immediately.\n"+QString::number(i));
        t.input->setPlainText("Home");
        spin(8);
    }
    t.start("Sign out");
    spin(1300);
    check("RACE-30",t.target->toPlainText()=="退出登录","last edit wins after 30 refreshes");
}
static void overlayCases(){
    auto noop=[]{};
    Controls controls{noop,noop,noop,noop,noop};
    Style s{true,18,82};
    Float reader(true,s,controls);
    reader.place({100,100,600,250});spin(70);
    auto b=reader.findChild<QTextBrowser*>();
    Pairs pg1,pg2;
    for(int i=0;i<20;++i){
        auto n=QString::number(i+1);
        pg1.push_back({"First page "+n,"第一页第 "+n+" 行"});
        pg2.push_back({"Second page "+n,"第二页第 "+n+" 行"});
    }
    reader.content(pg1,true);spin(100);
    b->verticalScrollBar()->setValue(b->verticalScrollBar()->maximum());spin(100);
    int previous=b->verticalScrollBar()->value();
    require(previous>0,"no scroll range");
    reader.content(pg2,true);spin(80);
    out(QString("INFO direct whole page replacement before=%1 after=%2").arg(previous).arg(b->verticalScrollBar()->value()));
    reader.content({{"Price","价格"},{"Message","消息"}},false);reader.content(pg2,true);spin(80);
    check("READER-SHORT",b->verticalScrollBar()->value()==0,"short first batch returns to top");
    reader.content(pg1,true);spin(45);
    b->verticalScrollBar()->setValue(b->verticalScrollBar()->maximum());spin(75);
    Pairs longFirst={{QString("Read the instructions before you begin. ").repeated(6),QString("开始之前请阅读说明。").repeated(6)},
        {QString("Please bring your ticket and passport. ").repeated(6),QString("请携带车票和护照。").repeated(6)}};
    reader.content(longFirst,false);spin(100);
    auto firstY=b->verticalScrollBar()->value();
    longFirst.insert(longFirst.end(),pg2.begin(),pg2.end());
    reader.content(longFirst,true);spin(100);
    check("READER-POS",b->verticalScrollBar()->value()==0,QString("two long first entries. start=%1 first=%2 after=%3").arg(previous).arg(firstY).arg(b->verticalScrollBar()->value()));
    shot(&reader,"second-page");
    reader.setPaused(true);spin(35);btn(&reader,"双语或仅中文")->click();spin(45);
    check("READER-ZH",!b->toPlainText().contains("Second page") && b->toPlainText().contains("第二页"),"Chinese-only");
    reader.hide();
    Style vs{true,26,82};
    Float cap(false,vs,controls);cap.place({});spin(60);
    cap.content({{"The train leaves in ten minutes.","火车将在十分钟后出发。"}},true);
    spin(150);shot(&cap,"voice-normal");
    cap.setPaused(true);spin(60);
    btn(&cap,"更多控制")->click();spin(60);
    QWidget* popWin=nullptr;
    for(auto* w:qApp->topLevelWidgets()) if(w->isVisible() && w->objectName()=="islandMore") popWin=w;
    require(popWin,"more popover missing");
    btn(popWin,"放大字号")->click();
    check("FONT-SIZE",vs.px==28,"A+ adds 2 px");
    auto* opSlider=popWin->findChild<QSlider*>();
    require(opSlider,"opacity slider missing");
    opSlider->setValue(66);spin(30);
    check("OPACITY",vs.opacity!=82,"opacity changed");
    btn(&cap,"更多控制")->click();spin(40);
    cap.setPaused(false);
    cap.content({{"Please visit https://example.org/"+QString(112,'A'),"请访问 https://example.org/"+QString(112,'A')}},true);
    spin(80);shot(&cap,"long-token");
    cap.content({{"Final subtitle","最后一条字幕"}},true);
    spin(8500);
    SiriWave* capWave=nullptr;
    for(auto* w:cap.findChildren<QWidget*>()) if(auto* s=dynamic_cast<SiriWave*>(w)){capWave=s;break;}
    check("CLEAR-IDLE",cap.height()<=44 && capWave && capWave->toolTip().contains("等待英文声音"),"video captions clear after quiet");
    cap.hide();
}

#include <QtEndian>
#include <QMessageBox>
static std::vector<float> pcmFor(int n){
    QFile file(qEnvironmentVariable("YIBAN_AUDIT_WAV")+QString("/voice%1.wav").arg(n));
    require(file.open(QIODevice::ReadOnly),"fixture missing");
    auto data=file.readAll();int pos=data.indexOf("data",36);
    require(data.size()>44 && data.startsWith("RIFF") && data.mid(8,4)=="WAVE" &&
        data.mid(12,4)=="fmt " && qFromLittleEndian<quint16>(data.constData()+20)==1 &&
        qFromLittleEndian<quint16>(data.constData()+22)==1 &&
        qFromLittleEndian<quint32>(data.constData()+24)==16000 &&
        qFromLittleEndian<quint16>(data.constData()+34)==16 && pos>0 && pos+8<=data.size(),"not PCM mono 16k");
    auto bytes=qFromLittleEndian<quint32>(data.constData()+pos+4);
    require(bytes>0 && bytes%2==0 && bytes<=data.size()-pos-8,"invalid data size");
    std::vector<float> samples;
    for(quint32 i=0;i<bytes;i+=2)samples.push_back(qFromLittleEndian<qint16>(data.constData()+pos+8+i)/32768.f);
    return samples;
}
static void audioCases(){
    for(bool precise:{false,true}){
        Engine engine;engine.prepareSpeech(precise);
        QString mode=precise?"precise":"fast";
        out("MODE "+mode);
        std::vector<Clip> clips;
        Segmenter vad(precise,[&](Clip c){clips.push_back(std::move(c));});
        for(int i=0;i<32000;++i)vad.push(0);
        check("VAD-SILENT-"+mode,clips.empty(),"2 s silence");
        int total=0;
        for(int i=0;i<7;++i){
            clips.clear();auto samples=pcmFor(i);
            for(float x:samples)vad.push(x);
            for(int j=0;j<16000;++j)vad.push(0);
            QStringList final;
            for(const auto& c:clips){
                if(!c.final && i!=1)continue;
                auto en=engine.recognize(c.pcm,c.final);auto zh=engine.sentence(en,!c.final);
                out(QString("VAD %1 %2 %3s | %4 | %5").arg(i).arg(c.final?"FINAL":"DRAFT").arg(c.pcm.size()/16000.).arg(en,zh));
                if(c.final){++total;if(!en.isEmpty()&&!zh.isEmpty())final<<en;}
            }
            check("VAD-"+mode+"-"+QString::number(i),!final.isEmpty(),"nonempty final");
            if(i==1){
                auto sentence=final.join(" ").toLower();
                check("VAD-MEETING-"+mode,sentence.contains("meeting")&&(sentence.contains("9")||sentence.contains("nine"))&&
                    sentence.contains("morning")&&sentence.count("meeting")==1,"one meeting in the morning at nine");
                auto whole=engine.recognize(samples,true);
                out("WAV full | "+whole);
                check("FULL-MEETING-"+mode,whole.contains("tomorrow",Qt::CaseInsensitive) &&
                    whole.contains("morning",Qt::CaseInsensitive) && (whole.contains("9")||whole.contains("nine",Qt::CaseInsensitive)) &&
                    whole.toLower().count("meeting")==1,"direct WAV retains one meeting tomorrow morning at nine");
            }
        }
        out("INFO total finals="+QString::number(total));
    }
}

static void errorCases(){
    TextUI t;
    auto root=QDir::currentPath();
    QString warning;
    QTimer watcher;
    QObject::connect(&watcher,&QTimer::timeout,[&]{
        for(auto w:qApp->topLevelWidgets()){
            if(!w->isVisible()) continue;
            if(auto m=qobject_cast<QMessageBox*>(w)){
                warning=m->text();m->accept();continue;
            }
            if(auto d=qobject_cast<QDialog*>(w);d && d->findChild<QWidget*>("noticeCard")){
                for(auto* l:d->findChildren<QLabel*>()) if(!l->text().isEmpty() && l->text()!="●" && l->text()!=d->windowTitle()) { warning=l->text(); break; }
                d->accept();
            }
        }
    });
    watcher.start(70);
    require(QDir::setCurrent(dir),"switch to model-free QA folder");
    t.start("A normal English sentence.");
    bool warned=until([&]{return !warning.isEmpty();},5000);
    QDir::setCurrent(root);spin(100);
    check("MODEL-ERROR",warned && t.panel.isVisible(),"missing tokenizer warning = "+warning);
    t.start("The meeting will start at 9 tomorrow morning.");
    check("MODEL-RETRY",until([&]{return t.target->toPlainText().contains("明天");},7000),"retry after models restored");
    warning.clear();
    btn(&t.panel,"视频声音")->click();spin(110);
    QComboBox* device=nullptr;
    for(auto c:t.panel.findChildren<QComboBox*>())if(c->isVisible() && c->itemText(0).contains("默认"))device=c;
    require(device,"device menu");
    device->addItem("Disconnected QA endpoint","{0.0.0.00000000}.{ffffffff-ffff-ffff-ffff-ffffffffffff}");
    device->setCurrentIndex(device->count()-1);
    btn(&t.panel,"开始视频翻译")->click();
    warned=until([&]{return !warning.isEmpty();},5000);
    spin(180);
    check("DEVICE-ERROR",warned && t.panel.isVisible(),"invalid endpoint warning = "+warning.replace("\n"," "));
    check("DEVICE-REFRESH",device->findText("Disconnected QA endpoint")==-1,"stale test entry removed after playback failure");
    if(t.panel.isVisible())shot(&t.panel,"device-failure");
    if(!t.panel.isVisible())hot(t.panel,3);
    spin(120);
}


static void extendedCases(){
    Engine engine;
    auto positive=engine.sentence("I can't recommend this chair enough.");
    out("POSITIVE | "+positive);
    check("IDIOM-POS",positive.contains("强烈")||positive.contains("非常"),"productive idiom");
    auto negative=engine.sentence("I cannot recommend this book because it is not good enough.");
    out("NEGATIVE | "+negative);
    check("IDIOM-NEG",!negative.contains("强烈推荐")&&!negative.contains("非常推荐"),"real negation is not rewritten");
    auto conditional=engine.sentence("We can't recommend this tool because it doesn't have enough features.");
    out("CONDITIONAL | "+conditional);
    check("IDIOM-CLAUSE",!conditional.contains("强烈推荐"),"not enough features");
    const QStringList immutable={"The refund is -$10.20.","Use gate B2.","Temperature is -7°C.",
        "Email A@example.org and B@example.org.","Open https://example.org/x?q=9&v=3 now.",
        "The price was 975310001 yesterday."};
    auto pairs=engine.translate(immutable);
    for(auto p:pairs)out(p.en+" | "+p.zh);
    check("SIGN-CURRENCY",pairs[0].zh.contains("-$10.20"),"negative money exact");
    check("GATE",pairs[1].zh.contains("B2"),"alphanumeric label");
    check("TEMP-UNIT",pairs[2].zh.contains("-7°C"),"temperature unit exact");
    check("EMAIL-TWO",pairs[3].zh.contains("A@example.org")&&pairs[3].zh.contains("B@example.org"),"both emails exact");
    check("URL-TWO-QUERY",pairs[4].zh.contains("https://example.org/x?q=9&v=3"),"URL query delimiters");
    check("SOURCE-MARKER",pairs[5].zh.contains("975310001"),"natural marker-shaped input");
    check("PLATFORM-A",engine.sentence("A")=="A","single letter preserved");
    check("COMPOUND",engine.sentence("non-refundable")!="non-refundable","ordinary compound translated");
    check("UPPER-WORD",engine.sentence("LOGIN")!="LOGIN" && engine.sentence("HOME")=="首页","uppercase UI words translate");
    const QStringList values={"€12","0.5%","10–12 km","2026-06-05","v2.1.3","+1 (202) 555-0100"};
    bool intact=true;
    for(const auto& v:values){
        auto result=engine.sentence("The displayed value is "+v+".");
        intact&=result.contains(v);out(v+" | "+result);
    }
    check("NUMERIC-FIELDS",intact,"currency, percentage, range, date, version and phone preserved");
    const QString url="https://example.org/path(A)?a=1&b=2#part";
    auto mixed=engine.sentence("See "+url+" and https://example.org/next for details.");
    check("URL-MULTIPLE",mixed.contains(url)&&mixed.contains("https://example.org/next"),"two URLs and balanced parentheses");
    QString longUrl="https://example.org/"+QString(375,'x')+"/?n=4";
    auto across=engine.sentence("See "+longUrl+" for details.");
    check("URL-BOUNDARY",across.contains(longUrl),"URL crossing 330 characters remains whole");
    auto repeats=engine.sentence("Send to test@example.org and test@example.org tomorrow.");
    check("EMAIL-REPEAT",repeats.count("test@example.org")==2,"duplicate addresses retain exact count");
    check("SPLIT-CONTEXT",Engine::split("Dr. Smith reads U.S. policy at 9 a.m. on Monday. A value is 3.14.").size()==2,
        "titles, abbreviations, decimals and mid-sentence time");
    TextUI t;
    btn(&t.panel,"网页框选")->click();
    btn(&t.panel,"框选翻译区域")->click();
    hot(t.panel,3);spin(380);
    check("EARLY-CANCEL",t.panel.isVisible()&&!window<Selection>("译伴 · 框选"),"F11 cancels delayed selector");
    QKeyEvent tab(QEvent::KeyPress,Qt::Key_Tab,Qt::NoModifier);
    btn(&t.panel,"文本翻译")->click();t.input->setFocus();
    QApplication::sendEvent(t.input,&tab);spin(40);
    check("TAB-LEAVES-EDITOR",QApplication::focusWidget()!=t.input,"keyboard can leave multiline input");
    Style style{true,26,82};
    bool gesturePaused=false, gestureStopped=false;
    auto noop=[]{};
    Float subtitles(false,style,{[&]{gesturePaused=!gesturePaused;},[&]{gestureStopped=true;},noop,noop,noop});
    subtitles.place({});
    auto* islandBar=subtitles.findChild<QWidget*>("bar");
    check("IDLE-WIDTH-135",islandBar && islandBar->width()==135,QString("collapsed island width=%1").arg(islandBar?islandBar->width():-1));
    // Verify short click on SiriWave pauses/resumes; long press >=650ms triggers stop.
    SiriWave* waveBtn=nullptr;
    for(auto* w:subtitles.findChildren<QWidget*>()) if(auto* s=dynamic_cast<SiriWave*>(w)){waveBtn=s;break;}
    if(waveBtn){
        QMouseEvent press(QEvent::MouseButtonPress,QPointF(waveBtn->width()/2.0,waveBtn->height()/2.0),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent rel(QEvent::MouseButtonRelease,QPointF(waveBtn->width()/2.0,waveBtn->height()/2.0),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(waveBtn,&press);spin(40);QApplication::sendEvent(waveBtn,&rel);spin(20);
        check("WAVE-SHORT-PAUSE",gesturePaused && !gestureStopped,"short click toggles pause without stopping");
        QApplication::sendEvent(waveBtn,&press);spin(740);QApplication::sendEvent(waveBtn,&rel);spin(20);
        check("WAVE-LONG-STOP",gestureStopped,"long press >=650ms charges and stops");
        gestureStopped=false;
    }
    subtitles.content({{"An unfinished clause","尚未完成的话"}},false);
    spin(80);shot(&subtitles,"draft-label");
    btn(&subtitles,"更多控制")->click();spin(50);
    QWidget* subPop=nullptr;
    for(auto* w:qApp->topLevelWidgets()) if(w->isVisible() && w->objectName()=="islandMore") subPop=w;
    require(subPop,"subtitles popover missing");
    btn(subPop,"仅看定稿")->click();spin(50);
    check("FINAL-ONLY",subtitles.height()<=44,"switch clears currently visible draft");
    subtitles.content({{"Another draft","另一条暂译"}},false);spin(40);
    check("FINAL-BLOCK-DRAFT",subtitles.height()<=44,"later drafts remain hidden");
    subtitles.content({{"The final clause","完整定稿"}},true);spin(70);
    check("FINAL-SHOWS",subtitles.height()>44,"final visible");
    btn(subPop,"仅看定稿")->click();
    btn(&subtitles,"更多控制")->click();spin(40);
    subtitles.content({{"A final","定稿"}},true,false,22);spin(35);
    const int finalHeight=subtitles.height();
    subtitles.content({{QString(600,'Z'),QString(600,'Z')}},false,false,22);spin(35);
    check("NO-LATE-DRAFT",subtitles.height()==finalHeight,"a late draft cannot replace its final");
    style.px=46;
    const QString full(2400,'W');
    subtitles.content({{full,full}},true,false,23);spin(50);
    check("CAPTION-BOUNDS",subtitles.height()<=subtitles.screen()->availableGeometry().height() &&
        copyText({{full,full}})==full,"maximum font, long token, full copy source");
    shot(&subtitles,"long-max-font");
    subtitles.hide();
    Style pageStyle{true,18,82};
    Float page(true,pageStyle,{noop,noop,noop,noop,noop});page.place({});
    Pairs rows;for(int i=0;i<24;++i)rows.push_back({"same page "+QString::number(i),"同页内容 "+QString::number(i)});
    page.content(rows,true,true);spin(60);auto browser=page.findChild<QTextBrowser*>();
    browser->verticalScrollBar()->setValue(150);spin(40);
    rows.push_back({"new tail","后续段落"});page.content(rows,false,false);spin(50);
    check("SCROLL-SAME",browser->verticalScrollBar()->value()==150,"same-page progress keeps anchor");
    page.content(rows,true,true);spin(50);
    check("SCROLL-NEW",browser->verticalScrollBar()->value()==0,"new completed page resets");
    page.hide();
    // Pacing, rolling two-line history, and bottom-anchored toolbar checks.
    Style pacingStyle{true,26,82,false,true};
    Float paced(false,pacingStyle,{noop,noop,noop,noop,noop});
    paced.place({});
    auto* bar=paced.findChild<QWidget*>("bar");
    require(bar,"toolbar missing");
    paced.content({{"First complete sentence.","第一句完整定稿。"}},true,false,101);spin(80);
    const int barBottom1=paced.geometry().top()+bar->y()+bar->height();
    paced.content({{"Next partial draft","下一句草稿"}},false,false,102);spin(120);
    // 2.2.0 / 2.3.x check: also verify real-time draft is not blocked behind a final hold when finalOnly=false.
    check("HOLD-AGAINST-DRAFT",paced.height()>44 && bar->toolTip().isEmpty(),"real-time draft updates immediately without stalling");
    paced.content({{"Second complete sentence.","第二句完整定稿。"}},true,false,102);spin(120);
    const int barBottom2=paced.geometry().top()+bar->y()+bar->height();
    check("BAR-PINNED",std::abs(barBottom2-barBottom1)<=2,QString("bar bottom before=%1 after=%2").arg(barBottom1).arg(barBottom2));
    spin(2300);
    const int twoLineH=paced.height();
    paced.setPaused(true);spin(40);
    btn(&paced,"更多控制")->click();spin(60);
    QWidget* extPop=nullptr;
    for(auto* w:qApp->topLevelWidgets()) if(w->isVisible() && w->objectName()=="islandMore") extPop=w;
    QPushButton* twoLineToggle=nullptr;
    int modeToggleCount=0;
    if(extPop){
        for(auto* b:extPop->findChildren<QPushButton*>()){
            if(b->isCheckable()) ++modeToggleCount;
            if(b->toolTip().startsWith("双行滚动")) twoLineToggle=b;
        }
    }
    check("ISLAND-POPOVER-OPEN",extPop && extPop->isVisible(),"more popover opens cleanly above island bar");
    check("ISLAND-MORE-ALL4",modeToggleCount==5,QString("checkable toggles in popover=%1").arg(modeToggleCount));
    require(twoLineToggle,"twoLineToggle missing");
    twoLineToggle->click();spin(60);
    check("TWOLINE-TOGGLE",!pacingStyle.twoLine && paced.height()<twoLineH,QString("twoLineH=%1 singleH=%2").arg(twoLineH).arg(paced.height()));
    btn(&paced,"更多控制")->click();spin(60);
    check("ISLAND-POPOVER-CLOSE",extPop && !extPop->isVisible(),"more popover closes cleanly on second click");
    // 2.3.0 UI checks: SiriWave exists on video toolbar; RescueChip toggles with click-through.
    SiriWave* wave=nullptr;
    for(auto w:paced.findChildren<QWidget*>()) if(auto s=dynamic_cast<SiriWave*>(w)){wave=s;break;}
    check("SIRI-WAVE",wave!=nullptr,"SiriWave widget present on video floating toolbar");
    paced.setClickThrough(true);spin(60);
    RescueChip* chip=nullptr;
    for(auto w:QApplication::topLevelWidgets()) if(auto c=dynamic_cast<RescueChip*>(w); c && c->isVisible()) chip=c;
    check("RESCUE-CHIP-SHOW",chip!=nullptr,"RescueChip visible while click-through enabled");
    paced.setClickThrough(false);spin(60);
    bool chipGone=true;
    for(auto w:QApplication::topLevelWidgets()) if(auto c=dynamic_cast<RescueChip*>(w); c && c->isVisible()) chipGone=false;
    check("RESCUE-CHIP-HIDE",chipGone,"RescueChip hidden after click-through disabled");
    // 2.4.0 dual-engine / stabilization checks.
    check("DEDUP-BIGRAM",Engine::dedupRepeats("low level low level focus")=="low level focus","collapses bigram repetition hallucination");
    check("STABILIZE-DRAFT",Engine::stabilizeDraft("We have got two","we have got two different kinds").startsWith("We have got two"),"keeps agreed draft prefix steady");
    paced.contentSynced("And therein lies the difference.","不同之处就在于此。","有效。","● 同频");spin(40);
    check("CONTENT-SYNCED",paced.height()>44,"0-latency synced web cue renders cleanly");
    paced.hide();
    // 2.2.0 / 2.3.0 dogfood checks: single-line warning HTML, resizable side-by-side wide panel.
    auto warnHtml=documentHtml({{"Bad line","〔请核对原文〕Bad line"}},true,16);
    check("WARN-NO-DUP",warnHtml.count("Bad line")==1,"warning HTML renders source once");
    Panel bigPanel;
    bigPanel.show();bigPanel.resize(960,720);spin(80);
    btn(&bigPanel,"文本翻译")->click();spin(60);
    QPlainTextEdit *bigSource=nullptr,*bigTarget=nullptr;
    for(auto e:bigPanel.findChildren<QPlainTextEdit*>()){
        if(!e->isReadOnly()) bigSource=e;
        else bigTarget=e;
    }
    check("PANEL-RESIZE",bigSource && bigTarget && bigSource->width()>400 && bigSource->height()>280 && bigTarget->x()>bigSource->x()+bigSource->width(),
        QString("source=%1x%2 targetX=%3").arg(bigSource?bigSource->width():0).arg(bigSource?bigSource->height():0).arg(bigTarget?bigTarget->x():0));
    bigPanel.close();spin(50);
}

int main(int argc,char**argv)try{
    QApplication app(argc,argv);
    require(argc==4,"usage: YiBanAudit runtime report-dir suite");
    require(QDir::setCurrent(app.arguments()[1]),"runtime dir");
    dir=app.arguments()[2];
    auto mode=app.arguments()[3];
    QStandardPaths::setTestModeEnabled(true);
    app.setApplicationName("YiBanAudit-"+QString::number(QCoreApplication::applicationPid()));
    app.setQuitOnLastWindowClosed(false);
    app.setStyle("Fusion");
    QFont f("Microsoft YaHei UI");f.setPixelSize(14);app.setFont(f);
    app.setWindowIcon(QIcon("assets/brand.ico"));
    out("CASE "+mode);
    if(mode=="text")textCases();
    else if(mode=="quality")qualityCases();
    else if(mode=="scale")scaleCases();
    else if(mode=="web")webCases();
    else if(mode=="stress")stressCases();
    else if(mode=="overlay")overlayCases();
    else if(mode=="audio")audioCases();
    else if(mode=="error")errorCases();

    else if(mode=="extended")extendedCases();
    else throw std::runtime_error("unknown suite");
    QFile::remove(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/preferences.ini");
    out("END failures="+QString::number(failures));
    return failures?2:0;
}catch(const std::exception& e){std::cerr<<"INCOMPLETE "<<e.what()<<std::endl;return 1;}
