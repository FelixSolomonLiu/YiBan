#include "panel.h"
#include <QApplication>
#include <QClipboard>
#include <QWindow>
#include <QCloseEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QElapsedTimer>
#include <QTextCursor>
#include <windows.h>

namespace yiban {
void Panel::showHistory(){
    if(!records){
        records=new QWidget(nullptr,Qt::Window|Qt::WindowStaysOnTopHint);
        records->setAttribute(Qt::WA_DeleteOnClose);
        records->setWindowTitle("译伴 · 本次记录");
        records->setStyleSheet("QWidget{background:#f6f7fe;color:#213250;}QTextBrowser{background:white;border:1px solid #e1e5f4;border-radius:12px;padding:11px;}QPushButton{background:#ebeaff;color:#5449c8;font-size:14px;border-radius:8px;padding:8px 16px;}QPushButton:hover{background:#dadaff;}");
        records->resize(490,535);
        auto column=new QVBoxLayout(records);
        column->setContentsMargins(18,18,18,18);
        column->setSpacing(12);
        auto header=new QHBoxLayout;
        header->addWidget(new QLabel("最近 120 条  ·  退出后清空"));
        header->addStretch();
        auto copy=new QPushButton("复制全部");
        auto clear=new QPushButton("清空");
        header->addWidget(copy);header->addWidget(clear);
        connect(copy,&QPushButton::clicked,this,[this]{
            if(!history.empty())QApplication::clipboard()->setText(copyText(history,true));
        });
        connect(clear,&QPushButton::clicked,this,[this]{
            ++historyRevision;history.clear();lastHistoryPage.clear();log->clear();
            jobs.push(jobs.current(),Jobs::Control,[](auto& ctx){ctx.engine.forget();});
        });
        column->addLayout(header);
        log=new QTextBrowser(records);
        log->setPlaceholderText("开始翻译后，这里会显示英文原文和中文译文。");
        log->setOpenLinks(false);
        column->addWidget(log);
    }
    log->setHtml(documentHtml(history,true,17));
    records->showNormal();records->raise();records->activateWindow();
}
void Panel::remember(const Pairs& rows,bool allowRepeat){
    auto kept=rows;
    if(kept.size()>120)kept.erase(kept.begin(),kept.end()-120);
    if(!allowRepeat && kept.size()<=history.size() && std::equal(kept.begin(),kept.end(),history.begin(),
        [](const Pair& a,const Pair& b){return a.en==b.en && a.zh==b.zh;}))return;
    for(auto it=kept.rbegin();it!=kept.rend();++it){
        if(it->zh.isEmpty())continue;
        history.insert(history.begin(),*it);
        if(history.size()>120)history.pop_back();
    }
    if(log)log->setHtml(documentHtml(history,true,17));
}
void Panel::deliver(int token,Action fn){
    QMetaObject::invokeMethod(this,[this,token,fn=std::move(fn)]{
        if(!closing && jobs.current()==token)fn();
    },Qt::QueuedConnection);
}
void Panel::fail(int token,QString message){
    deliver(token,[this,message]{
        stop();
        refreshDevices();
        hint->setText("翻译已停止，请检查设备或程序文件");
        QMessageBox::warning(this,"译伴 · 无法继续",message.left(600));
    });
}
void Panel::streamText(int token,Jobs::Context& ctx,QString text,bool page,int historyKey){
    if(page && !ctx.lastPage.isNull() && text==ctx.lastPage)return;
    auto parts=Engine::split(text);
    Pairs results,chunk;
    QElapsedTimer clock;clock.start();
    if(page)ctx.lastPage=QString();
    bool first=true;
    int cursor=0;
    do{
        if(token!=jobs.current())return;
        int n=std::min(int(parts.size())-cursor,first?2:6);
        auto batch=ctx.engine.translate(parts.mid(cursor,n));
        cursor+=n;
        results.insert(results.end(),batch.begin(),batch.end());
        chunk.insert(chunk.end(),batch.begin(),batch.end());
        bool done=cursor==parts.size();
        if(first || done || clock.elapsed()>=40){
            auto send=std::move(chunk);chunk.clear();
            auto pageRows=page?results:Pairs{};
            auto historyRows=done?results:Pairs{};
            deliver(token,[this,send=std::move(send),pageRows=std::move(pageRows),
                historyRows=std::move(historyRows),done,page,first,text,historyKey,cursor,total=parts.size()]{
                if(page){
                    if(floating)floating->content(pageRows,done,first);
                }else{
                    if(first)target->clear();
                    auto insertion=QTextCursor(target->document());insertion.movePosition(QTextCursor::End);
                    auto output=copyText(send);
                    if(!output.isEmpty()){
                        if(!target->document()->isEmpty())output.prepend('\n');
                        insertion.insertText(output);
                    }
                    textComplete=done;
                    hint->setText(done?"翻译完成，点击复制译文即可使用。":
                        QString("正在翻译 %1 / %2，当前已显示的译文可复制").arg(cursor).arg(total));
                }
                if(done && historyKey==historyRevision && (!page || text!=lastHistoryPage)){
                    remember(historyRows);if(page)lastHistoryPage=text;
                }
            });
            first=false;clock.restart();
        }
        if(done && page)ctx.lastPage=text.isEmpty()?QString(""):text;
        if(page && !done && jobs.pendingPage())return;
    }while(cursor<parts.size());
}
void Panel::runText(){
    if(mode!=Text || live)return;
    typing.stop();
    const int token=jobs.cancel();
    auto text=source->toPlainText().trimmed();
    if(text.isEmpty()){hint->setText("请先输入或粘贴英文");return;}
    if(text.size()>24000){hint->setText("一次可翻译 24,000 个字符，请分段粘贴");return;}
    textComplete=false;
    hint->setText("正在本机翻译…");
    jobs.push(token,Jobs::Page,[this,token,text,key=historyRevision.load()](auto& ctx){streamText(token,ctx,text,false,key);});
}
void Panel::removePads(){
    for(auto pad:pads){pad->hide();pad->deleteLater();}
    pads.clear();
}
void Panel::selectArea(){
    if(!pads.empty()){stop();return;}
    stop(false);switchTo(Web);save();
    selectingPending=true;
    hide();
    if(records)records->hide();
    const int token=jobs.current();
    QTimer::singleShot(160,this,[this,token]{
        if(closing || token!=jobs.current())return;
        selectingPending=false;
        for(auto screen:qApp->screens()){
            Selection* pad=new Selection(screen,[this,screen](QRect box){
                removePads();region=box;display=screen;
                start();
            },[this]{stop();});
            pads.push_back(pad);
            pad->show();pad->raise();
            if(screen->geometry().contains(QCursor::pos()))pad->activateWindow();
        }
    });
}
void Panel::snapshot(){
    if(!live || paused || mode!=Web)return;
    int token=jobs.current();
    for(auto w:QApplication::topLevelWidgets()){
        if(w!=floating && w->isVisible() && w!=this && w->windowTitle().startsWith("译伴")
           && w->frameGeometry().intersects(region)){
            floating->state("请将译伴窗口移出选区");previous=QImage();return;
        }
    }
    if(isVisible() && !captureExcluded && frameGeometry().intersects(region)){
        floating->state("请将主窗口移出选区");previous=QImage();return;
    }
    if(floating && !floating->excluded() && floating->frameGeometry().intersects(region)){
        floating->state("请将浮窗移出选区");previous=QImage();return;
    }
    if(!display){fail(token,"显示器连接已改变，请重新框选。");return;}
    auto rect=region.translated(-display->geometry().topLeft());
    auto image=display->grabWindow(0,rect.x(),rect.y(),rect.width(),rect.height()).toImage();
    if(image.isNull()){fail(token,"无法读取屏幕，请检查选区后重试。");return;}
    if(image==previous)return;
    if(previous.isNull() && floating)floating->state("正在跟随选区");
    previous=image;
    jobs.push(token,Jobs::Page,[this,token,image,key=historyRevision.load()](Jobs::Context& ctx){
        if(!ctx.reader)ctx.reader=std::make_unique<Reader>();
        auto text=ctx.reader->read(image);
        streamText(token,ctx,text,true,key);
    });
}
void Panel::videoKey(){
    if(live && mode==Video){stop();return;}
    stop(false);switchTo(Video);save();start();
}
void Panel::submit(int token,bool best,Clip clip){
    auto kind=clip.final?Jobs::Final:Jobs::Draft;
    jobs.push(token,kind,[this,token,best,clip=std::move(clip),key=historyRevision.load()](Jobs::Context& ctx){
        ctx.engine.prepareSpeech(best);
        auto en=ctx.engine.recognize(clip.pcm,clip.final);
        if(en.isEmpty() || jobs.current()!=token)return;
        auto zh=ctx.engine.sentence(en,!clip.final);
        deliver(token,[this,en,zh,done=clip.final,segment=clip.segment,key]{
            Pairs rows{{en,zh}};
            if(floating)floating->content(rows,done,false,segment);
            if(done && key==historyRevision)remember(rows,true);
        });
    });
}
void Panel::listen(){
    int token=jobs.current();
    bool best=speed->currentIndex()==1;
    auto id=device->currentData().toString();
    jobs.push(token,Jobs::Control,[best](auto& ctx){ctx.engine.prepareSpeech(best);});
    capture=std::jthread([this,token,best,id](std::stop_token stop){
        try {
            loopback(stop,id,best,{
                [this,token,best](Clip clip){submit(token,best,std::move(clip));},
                [this,token](float peak){deliver(token,[this,peak]{if(floating)floating->level(peak);});},
                [this,token](QString){deliver(token,[this]{if(floating)floating->state("等待英文声音");});}
            });
        } catch(const std::exception& e){
            fail(token,"无法读取播放设备，请确认耳机或扬声器可用。\n"+QString::fromUtf8(e.what()));
        }
    });
}
void Panel::start(){
    live=true;paused=false;
    hide();
    floating=new Float(mode==Web,styles[mode],{
        [this]{pause();},[this]{stop();},[this]{selectArea();},[this]{showHistory();},[this]{save();updateControls();}
    });
    floating->place(mode==Web?region:QRect());
    if(mode==Video)listen();
    else{
        ticker.start(period->currentData().toInt());
        QTimer::singleShot(150,this,[this]{snapshot();});
    }
}
void Panel::pause(){
    if(!live)return;
    paused=!paused;
    jobs.cancel();
    floating->setPaused(paused);
    if(paused){
        ticker.stop();capture=std::jthread();
        previous=QImage();
    }else if(mode==Web){
        ticker.start(period->currentData().toInt());
        snapshot();
    }else listen();
}
void Panel::stop(bool restore){
    if(!live && !selectingPending && pads.empty() && restore){restoreWindow();return;}
    live=false; paused=false;selectingPending=false;
    typing.stop();ticker.stop();
    jobs.cancel();
    capture=std::jthread();
    removePads();
    display=nullptr;region=QRect();previous=QImage();lastHistoryPage.clear();
    if(floating){floating->hide();floating->deleteLater();floating=nullptr;}
    if(restore){refreshDevices();restoreWindow();}
}
void Panel::restoreWindow(){
    showNormal();raise();activateWindow();
}
void Panel::hotkey(int index){
    switch(index){
    case 0:videoKey();break;
    case 1:selectArea();break;
    case 2:pause();break;
    case 3:stop();break;
    }
}
bool Panel::nativeEvent(const QByteArray&,void* message,qintptr* result){
    MSG* m=static_cast<MSG*>(message);
    if(m->message==WM_HOTKEY && m->wParam>=430 && m->wParam<=433){
        QTimer::singleShot(0,this,[this,index=int(m->wParam-430)]{if(!closing)hotkey(index);});
        *result=0;return true;
    }
    if(m->message==WM_APP+31){
        QTimer::singleShot(0,this,[this]{activateSession();});
        *result=0;return true;
    }
    return false;
}
void Panel::closeEvent(QCloseEvent* e){
    closing=true;
    save();stop(false);
    tray.hide();
    if(records)records->close();
    e->accept();
    qApp->quit();
}
}
