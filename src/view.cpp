#include "view.h"
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QScreen>
#include <QWindow>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTextLayout>
#include <QSizeGrip>
#include <windows.h>
#include <cmath>

namespace yiban {
QIcon icon(QString name,QString color){
    static const auto icons=[]{
        QFile file("assets/icons.json");
        file.open(QIODevice::ReadOnly);
        return QJsonDocument::fromJson(file.readAll()).object();
    }();
    QString svg=QString("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='%1' stroke-width='1.8' stroke-linecap='round' stroke-linejoin='round'>%2</svg>")
        .arg(color,icons[name].toString().replace("currentColor",color));
    QPixmap out(48,48);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    QSvgRenderer renderer(svg.toUtf8());
    renderer.render(&painter);
    return QIcon(out);
}
QLabel* label(QWidget* owner,QRect rect,QString text,int px,QString color,bool bold,Qt::Alignment align){
    auto l=new QLabel(text,owner);
    l->setTextFormat(Qt::PlainText);
    l->setGeometry(rect);
    l->setAlignment(align);
    l->setStyleSheet(QString("background:transparent;color:%1;font-size:%2px;font-weight:%3;").arg(color).arg(px).arg(bold?700:400));
    l->setAttribute(Qt::WA_TransparentForMouseEvents);
    return l;
}
QPushButton* button(QWidget* owner,QRect rect,QString text,QString symbol,QString tip,Action run,bool dark){
    auto b=new QPushButton(text,owner);
    b->setGeometry(rect);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setFocusPolicy(dark?Qt::NoFocus:Qt::StrongFocus);
    b->setObjectName(tip);
    if(!symbol.isEmpty()) b->setIcon(icon(symbol,dark?"#eff1ff":"#56658a"));
    b->setIconSize({18,18});
    b->setStyleSheet(QString("QPushButton{background:transparent;border:none;border-radius:7px;color:%1;font-size:13px;font-weight:600;} QPushButton:hover{background:%2;} QPushButton:pressed{background:%3;}")
        .arg(dark?"#f3f4ff":"#56658a",dark?"#364260":"#e7eafd",dark?"#4a5681":"#dedefb"));
    QObject::connect(b,&QPushButton::clicked,owner,[run]{run();});
    return b;
}
QString documentHtml(const Pairs& list,bool bilingual,int px,bool dark){
    QString html;
    for(auto& pair:list) {
        if(bilingual && pair.en!=pair.zh)
            html+=QString("<p style='margin:0 0 5px;color:%1;font-size:%2px'>%3</p>")
                  .arg(dark?"#abbad8":"#697794").arg(std::max(12,px-3)).arg(pair.en.toHtmlEscaped());
        html+=QString("<p style='margin:0 0 17px;color:%1;font-size:%2px'>%3</p>")
                  .arg(dark?"#f6f8ff":"#182745").arg(px).arg(pair.zh.toHtmlEscaped());
    }
    return html;
}
QString copyText(const Pairs& list,bool bilingual){
    QStringList out;
    for(auto& pair:list){
        if(bilingual && pair.en!=pair.zh) out<<pair.en;
        out<<pair.zh;
    }
    return out.join('\n');
}
void boundedMove(QWidget* w,QPoint pos){
    auto screen=QGuiApplication::screenAt(pos+w->rect().center());
    if(!screen) screen=w->screen();
    QRect area=screen->availableGeometry();
    w->move(std::clamp(pos.x(),area.left(),std::max(area.left(),area.right()-w->width()+1)),
            std::clamp(pos.y(),area.top(),std::max(area.top(),area.bottom()-w->height()+1)));
}
Selection::Selection(QScreen* screen,std::function<void(QRect)> accept,Action cancel):
    QWidget(nullptr,Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::Tool),
    selected(std::move(accept)),abort(std::move(cancel)){
    setAttribute(Qt::WA_TranslucentBackground);
    setCursor(Qt::CrossCursor);
    setGeometry(screen->geometry());
    setWindowTitle("译伴 · 框选");
}
void Selection::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(),QColor(8,17,45,79));
    if(held){
        QRect r=QRect(start,end).normalized();
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(r,QColor(0,0,0,1));
        p.setPen(QPen(QColor("#8c8aff"),2));
        p.drawRect(r);
    }else{
        QRect box(width()/2-215,38,430,50);
        p.setPen(Qt::NoPen);p.setBrush(QColor("#191f3a"));p.drawRoundedRect(box,14,14);
        p.setPen(Qt::white);p.drawText(box,Qt::AlignCenter,"拖动框选英文段落     ·     按 Esc 或右键取消");
    }
}
void Selection::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::RightButton){abort();return;}
    held=true; start=end=e->pos();update();
}
void Selection::mouseMoveEvent(QMouseEvent* e){if(held){end=e->pos();update();}}
void Selection::mouseReleaseEvent(QMouseEvent* e){
    if(!held)return;
    held=false;
    auto box=QRect(start,e->pos()).normalized().intersected(rect());
    if(box.width()>=48 && box.height()>=18) selected(box.translated(geometry().topLeft()));
    else update();
}
void Selection::keyPressEvent(QKeyEvent* e){if(e->key()==Qt::Key_Escape) abort();}
void Selection::closeEvent(QCloseEvent* e){e->ignore();abort();}

Float::Float(bool reader,Style& settings,Controls callbacks):
    QWidget(nullptr,Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::Tool),
    web(reader),style(settings),controls(std::move(callbacks)){
    setWindowTitle(web?"译伴 · 网页翻译":"译伴 · 实时字幕");
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    bar=new QWidget(this);
    bar->setObjectName("bar");
    bar->setStyleSheet("#bar{background:#151c32;border-radius:11px;}");
    bar->resize(490,38);
    if(!web)meter=label(bar,{10,1,32,36},"▏▏▏",12,"#56e3cc");
    status=label(bar,{web?14:44,1,web?145:140,36},web?"正在读取选区":"准备播放设备",12,"#d7def4");
    int x=web?154:202;
    auto tool=[&](QString symbol,QString text,QString tip,Action fn,int width=32){
        auto b=button(bar,{x,3,width,32},text,symbol,tip,fn,true);
        x+=width+2;
        return b;
    };
    if(web)tool("area","","重选区域  Ctrl + F9",controls.select);
    pauseButton=tool("pause","","暂停或继续  Ctrl + F10",controls.pause);
    dual=tool("","","双语或仅中文",[this]{style.dual=!style.dual;refresh();controls.save();},42);
    tool("","A−","缩小字号",[this]{fontDelta(-2);});
    tool("","A+","放大字号",[this]{fontDelta(2);});
    if(!web)tool("opacity","","切换背景深浅",[this]{
        style.opacity=style.opacity>=95?50:std::min(96,style.opacity+16);
        update();controls.save();
    });
    tool("copy","","复制译文",[this]{
        if(!pairs.empty()){QApplication::clipboard()->setText(copyText(pairs));state("已复制译文");}
    });
    if(!web){
        auto finalMode=tool("","定","仅看定稿或显示暂译",[this]{
            style.finalOnly=!style.finalOnly;
            if(style.finalOnly && provisional){pairs.clear();hasText=false;provisional=false;refresh();}
            state(style.finalOnly?"仅显示定稿":"暂译会随语音修正");
            controls.save();
        });
        finalMode->setCheckable(true);
        finalMode->setChecked(style.finalOnly);
        finalMode->setStyleSheet(finalMode->styleSheet()+"QPushButton:checked{background:#5c55c9;border:1px solid #b5b0ff;}");
    }
    tool("history","","本次记录",controls.history);
    tool("stop","","停止  Ctrl + F11",controls.stop);
    bar->setFixedWidth(x+5);
    if(web){
        setMinimumSize(bar->width()+18,200);
        browser=new QTextBrowser(this);
        browser->setOpenLinks(false);
        browser->setStyleSheet("QTextBrowser{background:transparent;border:0;selection-background-color:#504bdd;}QScrollBar:vertical{width:7px;background:transparent;} QScrollBar::handle:vertical{background:#485576;border-radius:3px;min-height:25px;}QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}");
        auto grip=new QSizeGrip(this);
        grip->setObjectName("grip");
        grip->setToolTip("拖动调整大小");
        grip->resize(20,20);
        resize(490,365);
    }else{
        resize(960,132);
        hideBar.setSingleShot(true);
        clearAfter.setSingleShot(true);
        connect(&hideBar,&QTimer::timeout,this,[this]{
            if(!underMouse()&&!paused && hasText) bar->hide();
        });
        connect(&clearAfter,&QTimer::timeout,this,[this]{
            if(!paused){hasText=false;bar->show();state("等待英文声音");refresh();}
        });
    }
    refresh();
}
void Float::place(QRect area){
    auto screen=area.isEmpty()?QGuiApplication::screenAt(QCursor::pos()):QGuiApplication::screenAt(area.center());
    if(!screen) screen=QGuiApplication::primaryScreen();
    auto space=screen->availableGeometry();
    if(web){
        int x=area.right()+16;
        if(x+width()>space.right()) x=area.left()-width()-16;
        int y=area.top();
        if(x<space.left()){
            x=space.right()-width()-16;
            y=area.bottom()+height()+16<space.bottom()?area.bottom()+16:space.top()+18;
        }
        boundedMove(this,QPoint(x,y));
        protectedCapture=SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()),0x11);
        if(!protectedCapture)state("请将浮窗移出选区");
    }else{
        resize(std::min(960,space.width()-20),height());
        boundedMove(this,{space.center().x()-width()/2,space.bottom()-height()-50});
    }
    show();
    raise();
}
void Float::state(QString msg){
    hint=msg;
    status->setText(paused?"已暂停":status->fontMetrics().elidedText(msg,Qt::ElideRight,status->width()));
    status->setToolTip(msg);
    if(!web && (!hasText || provisional))bar->show();
}
void Float::level(float peak){
    if(!meter)return;
    int n=std::clamp(int(std::sqrt(peak)*14),1,6);
    meter->setText(QString(n,QChar(0x258e)));
}
void Float::content(Pairs lines,bool done,bool newPage,quint64 segment){
    if(!web && segment){
        if(segment<latestSegment || (segment==latestSegment && segmentFinal))return;
        latestSegment=segment;
        segmentFinal=done;
    }
    if(!web && !done && style.finalOnly)return;
    resetScroll=web && (newPage || (!done && (pairs.empty() || lines.size()<=pairs.size())));
    provisional=!web && !done;
    pairs=std::move(lines);
    hasText=!pairs.empty();
    state(web?(hasText?(done?"正在跟随选区":"正在翻译…"):"未识别到英文"):(done?"正在听取声音":"实时识别中…"));
    refresh();
    if(!web){clearAfter.start(7600);if(bar->isVisible())hideBar.start(provisional?7000:1300);}
}
void Float::setPaused(bool value){
    paused=value;
    if(!value){latestSegment=0;segmentFinal=false;}
    pauseButton->setIcon(icon(value?"play":"pause","#eff1ff"));
    bar->show();
    state(web?"正在跟随选区":"正在听取声音");
    if(!web && !value && hasText){clearAfter.start(7600);hideBar.start(1400);}
}
void Float::fontDelta(int delta){
    style.px=std::clamp(style.px+delta,web?12:16,web?34:46);
    refresh(); controls.save();
}
void Float::arrange(){
    bar->move((width()-bar->width())/2,web?5:0);
    if(web){
        browser->setGeometry(16,52,width()-30,height()-66);
        findChild<QSizeGrip*>("grip")->move(width()-22,height()-22);
    }
}
void Float::resizeEvent(QResizeEvent*){arrange();}
namespace {
QStringList captionLines(const QString& text,const QFont& font,int width){
    QTextLayout layout(QString(text).replace('\n',QChar::LineSeparator),font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    QStringList lines;
    layout.beginLayout();
    for(auto line=layout.createLine();line.isValid();line=layout.createLine()){
        line.setLineWidth(width);
        lines<<text.mid(line.textStart(),line.textLength()).trimmed();
    }
    layout.endLayout();
    return lines;
}
void limitCaption(QStringList& lines,int limit,const QFontMetrics& metrics,int width){
    if(lines.size()<=limit)return;
    lines.resize(limit);
    lines.last()=metrics.elidedText(lines.last(),Qt::ElideRight,width-metrics.horizontalAdvance("…"))+"…";
}
}
void Float::refresh(){
    dual->setText(style.dual?"双语":"中文");
    if(web){
        int pos=resetScroll?0:browser->verticalScrollBar()->value();
        resetScroll=false;
        browser->setHtml(documentHtml(pairs,style.dual,style.px,true));
        browser->verticalScrollBar()->setValue(pos);
        return;
    }
    auto font=this->font();
    font.setPixelSize(style.px); font.setBold(true);
    const int column=std::max(1,width()-64);
    QFontMetrics zhFont(font);
    zhLines=hasText?captionLines((provisional?QString("〔暂译〕"):QString())+pairs.front().zh,font,column):QStringList{};
    font.setPixelSize(std::max(12,int(style.px*.63)));font.setBold(false);
    QFontMetrics enFont(font);
    enLines=hasText && style.dual?captionLines(pairs.front().en,font,column):QStringList{};
    const int available=std::max(zhFont.height()+enFont.height(),screen()->availableGeometry().height()-84);
    const int zhHeight=zhFont.height(),enHeight=enFont.height();
    const int enReserve=std::min(int(enLines.size())*enHeight,available/3);
    limitCaption(zhLines,std::max(1,(available-enReserve)/zhHeight),zhFont,column);
    limitCaption(enLines,std::max(1,(available-int(zhLines.size())*zhHeight)/enHeight),enFont,column);
    int widest=0;
    for(const auto& line:zhLines)widest=std::max(widest,zhFont.horizontalAdvance(line));
    for(const auto& line:enLines)widest=std::max(widest,enFont.horizontalAdvance(line));
    int w=std::min(width(),widest+54);
    int h=int(zhLines.size())*zhHeight+int(enLines.size())*enHeight+28+(enLines.empty()?0:6);
    int target=hasText?h+43:42;
    if(height()!=target) {
        auto bottom=geometry().bottom();
        resize(width(),target);
        if(isVisible()) boundedMove(this,{x(),bottom-target+1});
    }
    back=QRect((width()-w)/2,43,w,h);
    update();
}
void Float::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    if(web){
        p.setBrush(QColor(19,25,46,248));p.drawRoundedRect(rect(),16,16);
        p.setPen(QColor("#33405d"));p.drawLine(15,47,width()-15,47);
        p.drawLine(width()-13,height()-6,width()-6,height()-13);
        return;
    }
    if(!hasText)return;
    p.setBrush(QColor(11,16,33,style.opacity*255/100));
    p.drawRoundedRect(back,14,14);
    auto font=this->font();
    font.setPixelSize(style.px);font.setBold(true);
    p.setPen(QColor(provisional?"#c4cee8":"#f7f8ff"));p.setFont(font);
    int top=55;
    auto drawLines=[&](const QStringList& lines){
        int row=p.fontMetrics().height();
        for(const auto& line:lines){
            p.drawText(QRect(32,top,width()-64,row),Qt::TextSingleLine|Qt::AlignCenter,line);
            top+=row;
        }
    };
    drawLines(zhLines);
    if(style.dual){
        font.setPixelSize(std::max(12,int(style.px*.63)));font.setBold(false);
        p.setPen(QColor("#dee4f6"));p.setFont(font);
        top+=6;drawLines(enLines);
    }
}
void Float::mousePressEvent(QMouseEvent* e){if(e->button()==Qt::LeftButton) windowHandle()->startSystemMove();}
void Float::wheelEvent(QWheelEvent* e){if(!web)fontDelta(e->angleDelta().y()>0?2:-2);}
void Float::enterEvent(QEnterEvent*){hideBar.stop();bar->show();}
void Float::leaveEvent(QEvent*){if(!web)hideBar.start(450);}
void Float::closeEvent(QCloseEvent* e){e->ignore();controls.stop();}
}
