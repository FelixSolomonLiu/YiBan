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
#include <QStyledItemDelegate>
#include <QAbstractItemView>
#include <QListView>
#include <QTextLayout>
#include <QSizeGrip>
#include <QEasingCurve>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QSlider>
#include <QHideEvent>
#include <windows.h>
#include <cmath>
#include <numbers>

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
        const bool warnSame=pair.zh.startsWith("〔请核对原文〕") && pair.zh.mid(7).trimmed()==pair.en.trimmed();
        if(warnSame){
            html+=QString("<p style='margin:0 0 14px;color:%1;font-size:%2px;border-bottom:%3;padding-bottom:6px;'>"
                          "<span style='color:%4;font-weight:700;'>〔请核对原文〕</span>%5</p>")
                  .arg(dark?"#f6f8ff":"#182745").arg(px)
                  .arg(dark?"none":"1px solid #eef1f8",dark?"#fbbf24":"#c2410c",pair.en.toHtmlEscaped());
            continue;
        }
        if(bilingual && pair.en!=pair.zh)
            html+=QString("<p style='margin:0 0 4px;color:%1;font-size:%2px'>%3</p>")
                  .arg(dark?"#abbad8":"#5c6b89").arg(std::max(12,px-3)).arg(pair.en.toHtmlEscaped());
        html+=QString("<p style='margin:0 0 14px;color:%1;font-size:%2px;border-bottom:%3;padding-bottom:6px;'>%4</p>")
                  .arg(dark?"#f6f8ff":"#182745").arg(px)
                  .arg(dark?"none":"1px solid #eef1f8",pair.zh.toHtmlEscaped());
    }
    return html;
}

// Apple Siri-inspired iridescent multi-ribbon voice wave reactive to real audio amplitude.
// Supports short-click (pause/resume) and long-press >=650ms (crimson charge -> stop).
SiriWave::SiriWave(QWidget* parent, Action onClick, Action onLongPress):
    QWidget(parent),clicked(std::move(onClick)),longPressed(std::move(onLongPress)){
    setCursor(Qt::PointingHandCursor);
    setToolTip("单击暂停或继续 · 长按 0.65s 停止");
    setAccessibleName("暂停或继续  Ctrl + F10");
    setMouseTracking(true);
    frameTimer.setInterval(16);
    connect(&frameTimer,&QTimer::timeout,this,[this]{
        phase+=paused?0.02f:(0.10f+currentAmp*0.18f);
        const float goal=paused?0.02f:std::max(0.11f,targetAmp);
        const float rate=goal>currentAmp?0.36f:0.11f;
        currentAmp+=(goal-currentAmp)*rate;
        targetAmp*=0.89f;
        update();
    });
    holdTick.setInterval(16);
    connect(&holdTick,&QTimer::timeout,this,[this]{
        if(!pressing){holdTick.stop();return;}
        const qint64 ms=pressTimer.elapsed();
        if(ms<120){
            if(holdProg>0.f){holdProg=0.f;if(onHold) onHold(0.f);update();}
            return;
        }
        holdProg=std::clamp(float(ms-120)/530.f,0.f,1.f);
        if(onHold) onHold(holdProg);
        update();
        if(holdProg>=1.f){
            longTriggered=true;
            pressing=false;
            holdTick.stop();
            holdProg=0.f;
            if(onHold) onHold(0.f);
            update();
            if(longPressed) longPressed();
        }
    });
    active=true;
    frameTimer.start();
}
void SiriWave::setLevel(float peak){
    if(paused) return;
    const float boosted=std::clamp(std::sqrt(std::max(0.f,peak))*2.1f,0.f,1.f);
    if(boosted>targetAmp) targetAmp=boosted;
}
void SiriWave::setPaused(bool value){
    paused=value;
    if(paused) targetAmp=0.f;
    update();
}
void SiriWave::setActive(bool value){
    active=value;
    if(active && isVisible()){if(!frameTimer.isActive()) frameTimer.start();}
    else frameTimer.stop();
    update();
}
void SiriWave::showEvent(QShowEvent* e){
    QWidget::showEvent(e);
    if(active && !frameTimer.isActive()) frameTimer.start();
}
void SiriWave::hideEvent(QHideEvent* e){
    frameTimer.stop();
    holdTick.stop();
    pressing=false;holdProg=0.f;
    if(onHold) onHold(0.f);
    QWidget::hideEvent(e);
}
void SiriWave::enterEvent(QEnterEvent*){hovered=true;update();}
void SiriWave::leaveEvent(QEvent*){hovered=false;update();}
void SiriWave::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton){
        pressing=true;
        longTriggered=false;
        holdProg=0.f;
        pressTimer.restart();
        if(longPressed) holdTick.start();
        e->accept();
        return;
    }
    QWidget::mousePressEvent(e);
}
void SiriWave::mouseMoveEvent(QMouseEvent* e){
    if(pressing && !rect().adjusted(-18,-18,18,18).contains(e->pos())){
        pressing=false;
        holdTick.stop();
        holdProg=0.f;
        if(onHold) onHold(0.f);
        update();
    }
    QWidget::mouseMoveEvent(e);
}
void SiriWave::mouseReleaseEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton && pressing){
        const qint64 elapsed=pressTimer.elapsed();
        const bool fireClick=!longTriggered && elapsed<450 && rect().adjusted(-12,-12,12,12).contains(e->pos());
        pressing=false;
        holdTick.stop();
        holdProg=0.f;
        if(onHold) onHold(0.f);
        update();
        if(fireClick && clicked) clicked();
        e->accept();
        return;
    }
    QWidget::mouseReleaseEvent(e);
}
void SiriWave::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const float w=float(width()), h=float(height()), cy=h*0.5f;
    const float redMix=std::clamp(holdProg*1.8f,0.f,1.f);
    auto mixCol=[&](QColor base,QColor target){
        return QColor(int(base.red()+(target.red()-base.red())*redMix),
                      int(base.green()+(target.green()-base.green())*redMix),
                      int(base.blue()+(target.blue()-base.blue())*redMix),
                      base.alpha());
    };
    // Soft ambient plasma halo pulsing with live voice level (shifts crimson while charging stop).
    if(!paused || redMix>0.01f){
        p.save();
        p.translate(w*0.5f,cy);
        const float rx=std::max(16.f,w*0.46f), ry=std::max(10.f,h*0.46f);
        p.scale(1.0f,ry/rx);
        QRadialGradient halo(0.f,0.f,rx);
        const int glowAlpha=int(26+std::max(currentAmp,redMix*0.8f)*62);
        halo.setColorAt(0.0,mixCol(QColor(95,120,255,glowAlpha),QColor(244,63,94,glowAlpha+18)));
        halo.setColorAt(0.55,mixCol(QColor(56,232,255,glowAlpha/2),QColor(251,113,133,glowAlpha/2)));
        halo.setColorAt(1.0,QColor(0,0,0,0));
        p.setPen(Qt::NoPen);
        p.setBrush(halo);
        p.drawEllipse(QPointF(0.f,0.f),rx,rx);
        p.restore();
    }
    struct Ribbon { QColor color; float freq, speed, scale, offset; };
    const Ribbon ribbons[]={
        {mixCol(QColor(46,230,255,paused?75:210),QColor(251,113,133,230)), 2.2f,  1.00f, 0.88f, 0.0f},
        {mixCol(QColor(115,92,255,paused?65:225),QColor(244,63,94,235)),   1.65f,-0.82f, 1.00f, 1.4f},
        {mixCol(QColor(255,79,216,paused?55:195),QColor(253,164,175,215)), 2.75f, 1.24f, 0.72f, 2.7f},
        {mixCol(QColor(152,252,240,paused?90:235),QColor(255,205,212,235)),1.95f, 0.55f, 0.52f, 4.1f},
    };
    const int samples=48;
    const float maxA=std::max(2.5f,h*0.38f);
    const float ampEff=redMix>0.01f?std::max(currentAmp,0.38f+redMix*0.34f):(paused?0.09f:currentAmp);
    p.save();
    if(!paused || redMix>0.01f) p.setCompositionMode(QPainter::CompositionMode_Plus);
    for(const auto& rb:ribbons){
        QPainterPath up,fill;
        for(int i=0;i<=samples;++i){
            const float t=float(i)/samples;
            const float x=4.f+t*(w-8.f);
            const float env=std::pow(std::sin(t*float(std::numbers::pi)),1.85f);
            const float wave=std::sin(t*rb.freq*float(std::numbers::pi)*2.f+phase*rb.speed+rb.offset);
            const float yOff=env*maxA*ampEff*rb.scale*wave;
            if(i==0){up.moveTo(x,cy-yOff);fill.moveTo(x,cy-yOff);}
            else up.lineTo(x,cy-yOff);
        }
        for(int i=samples;i>=0;--i){
            const float t=float(i)/samples;
            const float x=4.f+t*(w-8.f);
            const float env=std::pow(std::sin(t*float(std::numbers::pi)),1.85f);
            const float wave=std::sin(t*rb.freq*float(std::numbers::pi)*2.f+phase*rb.speed+rb.offset);
            const float yOff=env*maxA*ampEff*rb.scale*wave;
            fill.lineTo(x,cy+yOff);
        }
        fill.closeSubpath();
        QColor fc=rb.color; fc.setAlpha(paused && redMix<0.01f?32:62);
        p.setPen(Qt::NoPen);
        p.setBrush(fc);
        p.drawPath(fill);
        QPen pen(rb.color,1.45f,Qt::SolidLine,Qt::RoundCap);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(up);
    }
    p.restore();
    // Thin crisp center filament for the iconic Siri glass sheen.
    QLinearGradient line(4,cy,w-4,cy);
    line.setColorAt(0.0,QColor(255,255,255,0));
    line.setColorAt(0.5,mixCol(QColor(235,248,255,paused?90:190),QColor(255,228,232,235)));
    line.setColorAt(1.0,QColor(255,255,255,0));
    p.setPen(QPen(line,1.0));
    p.drawLine(QPointF(4,cy),QPointF(w-4,cy));
    // Hover pause/play glyph or crimson stop square during long-press charge.
    if(redMix>0.01f){
        p.setPen(QPen(QColor(251,113,133,int(110+redMix*120)),1.5));
        p.setBrush(QColor(36,12,24,225));
        p.drawEllipse(QPointF(w*0.5f,cy),11.f,11.f);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#fda4af"));
        p.drawRoundedRect(QRectF(w*0.5f-4.f,cy-4.f,8.f,8.f),2,2);
    }else if(hovered || paused){
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(15,20,38,paused?165:175));
        p.drawEllipse(QPointF(w*0.5f,cy),10.f,10.f);
        p.setBrush(QColor("#f5f7ff"));
        if(paused){
            QPolygonF tri;
            tri<<QPointF(w*0.5f-3.f,cy-4.5f)<<QPointF(w*0.5f-3.f,cy+4.5f)<<QPointF(w*0.5f+4.5f,cy);
            p.drawPolygon(tri);
        }else{
            p.drawRoundedRect(QRectF(w*0.5f-3.8f,cy-4.2f,2.6f,8.4f),1,1);
            p.drawRoundedRect(QRectF(w*0.5f+1.2f,cy-4.2f,2.6f,8.4f),1,1);
        }
    }
}

RescueChip::RescueChip(Action onRestore):
    QWidget(nullptr,Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::Tool),restore(std::move(onRestore)){
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setCursor(Qt::PointingHandCursor);
    setToolTip("点击退出鼠标穿透");
    resize(168,32);
}
void RescueChip::placeNear(const QRect& anchor){
    auto* scr=QGuiApplication::screenAt(anchor.center());
    if(!scr) scr=QGuiApplication::primaryScreen();
    auto space=scr->availableGeometry();
    move(std::clamp(anchor.center().x()-width()/2,space.left()+8,space.right()-width()-8),
         std::clamp(anchor.bottom()+6,space.top()+8,space.bottom()-height()-6));
    show();raise();
}
void RescueChip::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor(16,22,42,240));
    p.setPen(QPen(QColor(159,152,255,215),1.2));
    p.drawRoundedRect(QRectF(.6,.6,width()-1.2,height()-1.2),16,16);
    icon("lock","#a5b4fc").paint(&p,QRect(14,8,15,15));
    p.setPen(QColor("#f5f7ff"));
    auto f=font();f.setPixelSize(11.5);f.setBold(true);p.setFont(f);
    p.drawText(QRect(32,0,width()-42,height()),Qt::AlignVCenter|Qt::AlignLeft,"穿透中 · 点此恢复");
}
void RescueChip::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton && restore) restore();
}

RegionOutline::RegionOutline():
    QWidget(nullptr,Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::Tool){
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    setWindowTitle("译伴 · 选区边框");
}
int RegionOutline::hitCorner(const QPoint& pos) const {
    const QRect r=rect().adjusted(4,20,-4,-4);
    const QPoint cs[4]={r.topLeft(),r.topRight(),r.bottomLeft(),r.bottomRight()};
    for(int i=0;i<4;++i) if((pos-cs[i]).manhattanLength()<=14) return i;
    return -1;
}
void RegionOutline::showArea(QRect area, QString labelText){
    if(area.isEmpty()){hide();return;}
    activeArea=area;
    badge=labelText.isEmpty()?QString("%1×%2 · 拖角微调").arg(area.width()).arg(area.height()):labelText;
    setGeometry(area.adjusted(-6,-22,6,6));
    SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()),0x11);
    show();raise();update();
}
void RegionOutline::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect r=rect().adjusted(6,22,-6,-6);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(101,86,239,205),1.6,Qt::DashLine));
    p.drawRect(r);
    // Top label pill.
    auto f=font();f.setPixelSize(11);f.setBold(true);p.setFont(f);
    QFontMetrics fm(f);
    const int bw=std::min(width()-12,fm.horizontalAdvance(badge)+18);
    const QRect tag(6,2,bw,18);
    p.setPen(Qt::NoPen);p.setBrush(QColor(89,77,241,235));
    p.drawRoundedRect(tag,9,9);
    p.setPen(Qt::white);
    p.drawText(tag,Qt::AlignCenter,fm.elidedText(badge,Qt::ElideRight,bw-12));
    // Four draggable white/purple corner knobs.
    const QPoint cs[4]={r.topLeft(),r.topRight(),r.bottomLeft(),r.bottomRight()};
    for(const auto& c:cs){
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor("#594df1"),2));
        p.drawEllipse(QPointF(c),4.5,4.5);
    }
}
void RegionOutline::mousePressEvent(QMouseEvent* e){
    if(e->button()!=Qt::LeftButton) return;
    dragCorner=hitCorner(e->pos());
    if(dragCorner>=0){dragOrigin=e->globalPosition().toPoint();startRect=activeArea;e->accept();}
    else e->ignore();
}
void RegionOutline::mouseMoveEvent(QMouseEvent* e){
    if(dragCorner<0){
        const int h=hitCorner(e->pos());
        setCursor(h==0||h==3?Qt::SizeFDiagCursor:(h==1||h==2?Qt::SizeBDiagCursor:Qt::ArrowCursor));
        return;
    }
    const QPoint d=e->globalPosition().toPoint()-dragOrigin;
    QRect r=startRect;
    if(dragCorner==0){r.setTopLeft(r.topLeft()+d);}
    if(dragCorner==1){r.setTopRight(r.topRight()+d);}
    if(dragCorner==2){r.setBottomLeft(r.bottomLeft()+d);}
    if(dragCorner==3){r.setBottomRight(r.bottomRight()+d);}
    r=r.normalized();
    if(r.width()>=48 && r.height()>=18) showArea(r,QString("%1×%2 · 松手重读").arg(r.width()).arg(r.height()));
}
void RegionOutline::mouseReleaseEvent(QMouseEvent* e){
    if(dragCorner<0) return;
    dragCorner=-1;
    if(resized && activeArea.width()>=48 && activeArea.height()>=18) resized(activeArea);
    e->accept();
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
QString globalPopupStyle(bool dark){
    // Unified sleek rounded styling for tray QMenu, edit context menus, QToolTip, and slim QScrollBar everywhere.
    if(dark){
        return "QMenu{background:#181f39;color:#e6ecff;border:1px solid #343f6b;border-radius:11px;padding:5px;font-size:12.5px;}"
               "QMenu::item{padding:7px 14px;border-radius:7px;background:transparent;color:#dce4ff;}"
               "QMenu::item:selected{background:#2c3461;color:#f3f4ff;}"
               "QMenu::item:disabled{color:#5e6c91;}"
               "QMenu::separator{height:1px;background:#2a3357;margin:4px 8px;}"
               "QMenu::indicator{width:10px;height:10px;margin-left:8px;border-radius:5px;border:1.5px solid #495787;background:transparent;}"
               "QMenu::indicator:checked{background:#7d72ff;border-color:#a59eff;}"
               "QToolTip{background:#1d2442;color:#eef2ff;border:1px solid #3c4878;border-radius:8px;padding:5px 9px;font-size:12px;}"
               "QScrollBar:vertical{width:7px;background:transparent;margin:2px 0;}"
               "QScrollBar::handle:vertical{background:#3c4973;border-radius:3.5px;min-height:24px;}"
               "QScrollBar::handle:vertical:hover{background:#526194;}"
               "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical,QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical{height:0;background:transparent;}"
               "QScrollBar:horizontal{height:7px;background:transparent;margin:0 2px;}"
               "QScrollBar::handle:horizontal{background:#3c4973;border-radius:3.5px;min-width:24px;}"
               "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal,QScrollBar::add-page:horizontal,QScrollBar::sub-page:horizontal{width:0;background:transparent;}";
    }
    return "QMenu{background:#ffffff;color:#1d2a49;border:1px solid #d5dcf2;border-radius:11px;padding:5px;font-size:12.5px;}"
           "QMenu::item{padding:7px 14px;border-radius:7px;background:transparent;color:#273454;}"
           "QMenu::item:selected{background:#eeecff;color:#4f43e0;}"
           "QMenu::item:disabled{color:#9ca8c4;}"
           "QMenu::separator{height:1px;background:#e8ecf6;margin:4px 8px;}"
           "QMenu::indicator{width:10px;height:10px;margin-left:8px;border-radius:5px;border:1.5px solid #c3cce6;background:transparent;}"
           "QMenu::indicator:checked{background:#594df1;border-color:#594df1;}"
           "QToolTip{background:#192342;color:#f3f6ff;border:1px solid #303d66;border-radius:8px;padding:5px 9px;font-size:12px;}"
           "QScrollBar:vertical{width:7px;background:transparent;margin:2px 0;}"
           "QScrollBar::handle:vertical{background:#cdd5ea;border-radius:3.5px;min-height:24px;}"
           "QScrollBar::handle:vertical:hover{background:#aebad8;}"
           "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical,QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical{height:0;background:transparent;}"
           "QScrollBar:horizontal{height:7px;background:transparent;margin:0 2px;}"
           "QScrollBar::handle:horizontal{background:#cdd5ea;border-radius:3.5px;min-width:24px;}"
           "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal,QScrollBar::add-page:horizontal,QScrollBar::sub-page:horizontal{width:0;background:transparent;}";
}
void polishCombo(QComboBox* c,bool dark){
    if(!c) return;
    if(!qobject_cast<QStyledItemDelegate*>(c->itemDelegate()) || !c->property("yibanPolished").toBool()){
        c->setItemDelegate(new QStyledItemDelegate(c));
        c->setProperty("yibanPolished",true);
    }
    auto* v=c->view();
    if(v){
        v->setFrameShape(QFrame::NoFrame);
        v->setFocusPolicy(Qt::NoFocus);
        if(auto* lv=qobject_cast<QListView*>(v)) lv->setSpacing(2);
        v->setStyleSheet(dark
            ?"QAbstractItemView{background:#181f39;color:#e6ecff;border:1px solid #343f6b;border-radius:11px;padding:4px;outline:0;font-size:13px;}"
             "QAbstractItemView::item{min-height:28px;padding:3px 10px;border-radius:7px;color:#dce4ff;}"
             "QAbstractItemView::item:hover{background:#262f59;color:#f5f7ff;}"
             "QAbstractItemView::item:selected{background:#5f55ea;color:white;}"
            :"QAbstractItemView{background:#ffffff;color:#1d2a49;border:1px solid #d5dcf2;border-radius:11px;padding:4px;outline:0;font-size:13px;}"
             "QAbstractItemView::item{min-height:28px;padding:3px 10px;border-radius:7px;color:#273454;}"
             "QAbstractItemView::item:hover{background:#f2f3fc;color:#192847;}"
             "QAbstractItemView::item:selected{background:#eeecff;color:#4f43e0;}");
        if(auto* cont=v->parentWidget()){
            cont->setObjectName("comboPopup");
            if(cont->isWindow()){
                cont->setWindowFlags(Qt::Popup|Qt::FramelessWindowHint|Qt::NoDropShadowWindowHint);
                cont->setAttribute(Qt::WA_TranslucentBackground);
            }
            cont->setStyleSheet("#comboPopup{background:transparent;border:0;}");
        }
    }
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

namespace {
QIcon dotIcon(bool on){
    if(!on) return QIcon();
    QPixmap pm(10,10);
    pm.fill(Qt::transparent);
    QPainter pt(&pm);
    pt.setRenderHint(QPainter::Antialiasing);
    pt.setPen(Qt::NoPen);
    pt.setBrush(QColor(165,180,252,95));
    pt.drawEllipse(QRectF(0.5,0.5,9,9));
    pt.setBrush(QColor("#b8b3ff"));
    pt.drawEllipse(QRectF(2.2,2.2,5.6,5.6));
    return QIcon(pm);
}
class ToggleSwitch:public QPushButton {
public:
    explicit ToggleSwitch(QString tip,Action onToggle,QWidget* parent=nullptr):QPushButton(parent){
        setCheckable(true);
        setFixedSize(34,18);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(tip);
        setAccessibleName(tip);
        setObjectName(tip);
        connect(this,&QPushButton::clicked,this,[this,onToggle]{
            onToggle();
            update();
        });
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter pt(this);
        pt.setRenderHint(QPainter::Antialiasing);
        const bool on=isChecked();
        pt.setPen(Qt::NoPen);
        pt.setBrush(on?QColor("#6c63ff"):QColor(255,255,255,36));
        pt.drawRoundedRect(rect(),9,9);
        const qreal tx=on?18.0:2.0;
        pt.setBrush(QColor("#ffffff"));
        pt.drawEllipse(QRectF(tx,2.0,14.0,14.0));
    }
};
class DotsButton:public QPushButton {
    float alpha=1.f;
public:
    explicit DotsButton(QWidget* parent=nullptr):QPushButton(parent){
        setFixedSize(28,28);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::NoFocus);
        setToolTip("更多控制");
        setAccessibleName("更多控制");
        setObjectName("更多控制");
    }
    void setFade(float a){
        alpha=std::clamp(a,0.f,1.f);
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        if(alpha<=0.01f) return;
        QPainter pt(this);
        pt.setRenderHint(QPainter::Antialiasing);
        pt.setOpacity(alpha);
        const bool hot=underMouse()||isChecked();
        pt.setPen(isChecked()?QPen(QColor(255,255,255,62),1.0):Qt::NoPen);
        pt.setBrush(isChecked()?QColor(255,255,255,46):(hot?QColor(255,255,255,34):QColor(255,255,255,18)));
        pt.drawEllipse(QRectF(0.5,0.5,width()-1,height()-1));
        pt.setPen(Qt::NoPen);
        pt.setBrush(QColor("#eef2ff"));
        const qreal cy=height()*0.5, cx=width()*0.5;
        for(int dx:{-5,0,5}) pt.drawEllipse(QPointF(cx+dx,cy),1.45,1.45);
    }
};
class IslandBar:public QWidget {
    Action onEnter,onLeave;
    float charge=0.f;
public:
    explicit IslandBar(QWidget* owner,Action enterCb,Action leaveCb):
        QWidget(owner),onEnter(std::move(enterCb)),onLeave(std::move(leaveCb)){
        setObjectName("bar");
        setMouseTracking(true);
    }
    void setCharge(float p){
        charge=std::clamp(p,0.f,1.f);
        update();
    }
protected:
    void enterEvent(QEnterEvent* e) override {
        QWidget::enterEvent(e);
        if(onEnter) onEnter();
    }
    void leaveEvent(QEvent* e) override {
        QWidget::leaveEvent(e);
        if(onLeave) onLeave();
    }
    void paintEvent(QPaintEvent*) override {
        QPainter pt(this);
        pt.setRenderHint(QPainter::Antialiasing);
        const qreal inset=charge>0.01f?1.8:0.75;
        const QRectF box(inset,inset,width()-inset*2,height()-inset*2);
        const qreal rad=box.height()*0.5;
        // Glass obsidian capsule shifting gently crimson while holding to stop.
        const QColor fill=charge>0.01f
            ?QColor(int(14+charge*28),int(19-charge*5),int(36-charge*10),238)
            :QColor(14,19,36,232);
        pt.setBrush(fill);
        pt.setPen(QPen(charge>0.01f?QColor(251,113,133,85):QColor(255,255,255,44),1.0));
        pt.drawRoundedRect(box,rad,rad);
        // Style A: clockwise crimson charging stroke sweeping the entire outer capsule perimeter from 12 o'clock.
        if(charge>0.01f){
            QPainterPath ring;
            const qreal cx=box.center().x();
            const qreal topY=box.top(), botY=box.bottom();
            const qreal rightArcX=box.right()-rad, leftArcX=box.left()+rad;
            ring.moveTo(cx,topY);
            ring.lineTo(rightArcX,topY);
            ring.arcTo(QRectF(rightArcX-rad,topY,rad*2,rad*2),90,-180);
            ring.lineTo(leftArcX,botY);
            ring.arcTo(QRectF(box.left(),topY,rad*2,rad*2),-90,-180);
            ring.closeSubpath();
            const qreal total=ring.length();
            QPen glowPen(QColor(251,113,133,82),3.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);
            glowPen.setDashPattern({(total*charge)/3.4,total});
            pt.setBrush(Qt::NoBrush);
            pt.setPen(glowPen);
            pt.drawPath(ring);
            QPen strokePen(QColor("#fb7185"),2.0,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);
            strokePen.setDashPattern({(total*charge)/2.0,total});
            pt.setPen(strokePen);
            pt.drawPath(ring);
        }
    }
};
class IslandPopover:public QWidget {
    Action onClosed;
public:
    explicit IslandPopover(QWidget* owner,Action closed):
        QWidget(owner,Qt::Popup|Qt::FramelessWindowHint|Qt::NoDropShadowWindowHint),onClosed(std::move(closed)){
        setObjectName("islandMore");
        setAttribute(Qt::WA_TranslucentBackground);
        setFixedSize(272,396);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter pt(this);
        pt.setRenderHint(QPainter::Antialiasing);
        pt.setBrush(QColor(16,21,40,245));
        pt.setPen(QPen(QColor(255,255,255,38),1.0));
        pt.drawRoundedRect(QRectF(0.5,0.5,width()-1,height()-1),17,17);
    }
    void hideEvent(QHideEvent* e) override {
        QWidget::hideEvent(e);
        if(onClosed) onClosed();
    }
};
}
Float::Float(bool reader,Style& settings,Controls callbacks):
    QWidget(nullptr,Qt::FramelessWindowHint|Qt::WindowStaysOnTopHint|Qt::Tool),
    web(reader),style(settings),controls(std::move(callbacks)){
    setWindowTitle(web?"译伴 · 网页翻译":"译伴 · 实时字幕");
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    if(!web){
        bar=new IslandBar(this,
            [this]{collapseTimer.stop();expandBar(true);},
            [this]{if(!paused && (!morePop || !morePop->isVisible()) && (!siri || !siri->isPressing())) collapseTimer.start(500);});
    }else{
        bar=new QWidget(this);
        bar->setObjectName("bar");
        bar->setStyleSheet("#bar{background:rgba(16,22,42,238);border:1px solid rgba(255,255,255,36);border-radius:13px;}");
    }
    barOpacity=new QGraphicsOpacityEffect(bar);
    barOpacity->setOpacity(1.0);
    bar->setGraphicsEffect(barOpacity);
    barFade=new QPropertyAnimation(barOpacity,"opacity",this);
    barFade->setEasingCurve(QEasingCurve::OutCubic);
    connect(barFade,&QPropertyAnimation::finished,this,[this]{
        if(barOpacity->opacity()<0.05) bar->hide();
    });

    if(!web){
        // Ultra-minimal Dynamic Island (Scheme 1 refined):
        // Idle = configurable pure Siri wave pill (default 135x40px, editable 80..220px in Settings).
        // Hover = centered symmetric elastic expand (+46px -> 181x42px) revealing "···" button.
        // Click SiriWave = Pause/Resume; Long-press 0.65s = Style A clockwise crimson ring -> Stop.
        style.idleWidth=std::clamp(style.idleWidth,80,220);
        siri=new SiriWave(bar,controls.pause,[this]{closeMorePop();controls.stop();});
        siri->setHoldProgressHandler([this](float p){
            holdProg=p;
            if(auto* ib=static_cast<IslandBar*>(bar)) ib->setCharge(p);
            if(p>0.01f){collapseTimer.stop();expandBar(true);}
        });
        islandSep=new QWidget(bar);
        islandSep->setStyleSheet("background:rgba(255,255,255,30);");
        // Hidden semantic pause button proxy preserves keyboard/test lookup ("暂停或继续") cleanly.
        pauseButton=button(bar,{10,2,68,36},"","","暂停或继续  Ctrl + F10",controls.pause,true);
        pauseButton->setVisible(false);

        moreBtn=new DotsButton(bar);
        connect(moreBtn,&QPushButton::clicked,this,[this]{toggleMorePop();});

        collapseTimer.setSingleShot(true);
        connect(&collapseTimer,&QTimer::timeout,this,[this]{
            if(!paused && (!morePop || !morePop->isVisible()) && !bar->underMouse() && (!siri || !siri->isPressing()))
                expandBar(false);
        });
        expandAnim=new QVariantAnimation(this);
        expandAnim->setDuration(200);
        connect(expandAnim,&QVariantAnimation::valueChanged,this,[this](const QVariant& v){
            layoutIsland(v.toFloat());
        });
        layoutIsland(0.f);

        // Secondary frosted glass popover housing ALL 4 mode switches, font stepper, opacity slider, and quick tools.
        morePop=new IslandPopover(this,[this]{
            if(moreBtn) moreBtn->setChecked(false);
            if(!bar->underMouse() && !paused){collapseTimer.start(500);if(hasText) hideBar.start(900);}
        });
        auto* pl=new QVBoxLayout(morePop);
        pl->setContentsMargins(13,11,13,11);
        pl->setSpacing(5);

        auto addSwitchRow=[&](QString sym,QString text,QWidget* sw){
            auto* row=new QWidget;
            row->setStyleSheet("QWidget{background:transparent;border-radius:9px;} QWidget:hover{background:rgba(255,255,255,14);}");
            auto* rl=new QHBoxLayout(row);
            rl->setContentsMargins(6,5,6,5);
            rl->setSpacing(8);
            auto* ic=new QLabel;
            ic->setPixmap(icon(sym,"#aebad9").pixmap(QSize(15,15)));
            ic->setStyleSheet("background:transparent;");
            auto* lb=new QLabel(text);
            lb->setStyleSheet("background:transparent;color:#dfe6ff;font-size:12.5px;");
            rl->addWidget(ic,0);
            rl->addWidget(lb,1);
            rl->addWidget(sw,0);
            pl->addWidget(row);
        };
        finalBtn=new ToggleSwitch("仅看定稿或显示暂译",[this]{
            style.finalOnly=!style.finalOnly;
            if(style.finalOnly){
                hasPendingDraft=false;
                if(provisional){pairs.clear();hasText=false;provisional=false;holdTargetMs=0;holdTimer.stop();refresh();}
            }
            state(style.finalOnly?"仅显示定稿":"暂译会随语音修正");
            controls.save();
        },morePop);
        finalBtn->setChecked(style.finalOnly);
        addSwitchRow("check","仅定稿",finalBtn);

        dual=new ToggleSwitch("双语或仅中文",[this]{
            style.dual=!style.dual;
            refresh();
            state(style.dual?"已开启双语字幕":"已切换为仅中文");
            controls.save();
        },morePop);
        dual->setChecked(style.dual);
        addSwitchRow("cc","双语字幕",dual);

        twoLineBtn=new ToggleSwitch("双行滚动保留上一句",[this]{
            style.twoLine=!style.twoLine;
            if(!style.twoLine) hasPrevious=false;
            refresh();
            state(style.twoLine?"保留上一句定稿":"仅显示当前一句");
            controls.save();
        },morePop);
        twoLineBtn->setChecked(style.twoLine);
        addSwitchRow("layers","双行滚动",twoLineBtn);

        throughBtn=new ToggleSwitch("鼠标穿透（点胶囊或从托盘关闭）",[this]{
            const bool next=!style.clickThrough;
            if(next) closeMorePop();
            setClickThrough(next);
            state(style.clickThrough?"已开启鼠标穿透":"已关闭鼠标穿透");
            controls.save();
        },morePop);
        throughBtn->setChecked(style.clickThrough);
        addSwitchRow("cursor","鼠标穿透",throughBtn);

        meetingBtn=new ToggleSwitch("本次会议模式（零缓冲、零起播等待）",[this]{
            style.meetingMode=!style.meetingMode;
            if(meetingBtn) meetingBtn->setChecked(style.meetingMode);
            if(controls.meetingChanged) controls.meetingChanged(style.meetingMode);
            state(style.meetingMode?"本次会议 · 零缓冲":"已退出会议模式");
        },morePop);
        meetingBtn->setChecked(style.meetingMode);
        addSwitchRow("shield","本次会议",meetingBtn);

        auto* div1=new QWidget;
        div1->setFixedHeight(1);
        div1->setStyleSheet("background:rgba(255,255,255,22);margin:2px 4px;");
        pl->addWidget(div1);

        // Subtitle offset stepper row (-2000..2000 ms, step 50 ms)
        {
            auto* row=new QHBoxLayout;
            row->setContentsMargins(6,3,6,3);
            row->setSpacing(6);
            auto* ic=new QLabel;
            ic->setPixmap(icon("history","#aebad9").pixmap(QSize(15,15)));
            ic->setStyleSheet("background:transparent;");
            auto* lb=new QLabel("字幕偏移");
            lb->setStyleSheet("background:transparent;color:#dfe6ff;font-size:12.5px;");
            auto* shell=new QWidget;
            shell->setStyleSheet("background:rgba(255,255,255,16);border-radius:13px;");
            auto* sl=new QHBoxLayout(shell);
            sl->setContentsMargins(3,2,3,2);
            sl->setSpacing(2);
            const QString stepCss="QPushButton{background:rgba(255,255,255,20);color:#eef2ff;border:0;border-radius:11px;font-size:13px;font-weight:700;padding:0;min-height:22px;}QPushButton:hover{background:rgba(255,255,255,38);}";
            auto applyOffsetDelta=[this](int delta){
                style.offsetMs=std::clamp(style.offsetMs+delta,-2000,2000);
                if(offsetVal) offsetVal->setText(QString("%1%2 ms").arg(style.offsetMs>0?"+":"").arg(style.offsetMs));
                if(controls.offsetChanged) controls.offsetChanged(style.offsetMs);
                controls.save();
            };
            shell->setFixedHeight(28);
            offsetMinusBtn=new QPushButton("−");
            offsetMinusBtn->setFixedSize(24,22);offsetMinusBtn->setCursor(Qt::PointingHandCursor);offsetMinusBtn->setFocusPolicy(Qt::NoFocus);
            offsetMinusBtn->setToolTip("字幕提前 50 ms");offsetMinusBtn->setStyleSheet(stepCss);
            connect(offsetMinusBtn,&QPushButton::clicked,this,[applyOffsetDelta]{applyOffsetDelta(-50);});
            offsetVal=new QLabel(QString("%1%2 ms").arg(style.offsetMs>0?"+":"").arg(style.offsetMs));
            offsetVal->setFixedWidth(58);offsetVal->setAlignment(Qt::AlignCenter);
            offsetVal->setStyleSheet("background:transparent;color:#ffffff;font-size:11px;font-weight:600;");
            offsetPlusBtn=new QPushButton("+");
            offsetPlusBtn->setFixedSize(24,22);offsetPlusBtn->setCursor(Qt::PointingHandCursor);offsetPlusBtn->setFocusPolicy(Qt::NoFocus);
            offsetPlusBtn->setToolTip("字幕延后 50 ms");offsetPlusBtn->setStyleSheet(stepCss);
            connect(offsetPlusBtn,&QPushButton::clicked,this,[applyOffsetDelta]{applyOffsetDelta(50);});
            sl->addWidget(offsetMinusBtn);sl->addWidget(offsetVal);sl->addWidget(offsetPlusBtn);
            row->addWidget(ic,0);row->addWidget(lb,1);row->addWidget(shell,0);
            pl->addLayout(row);
        }

        // Font size stepper row
        {
            auto* row=new QHBoxLayout;
            row->setContentsMargins(6,3,6,3);
            row->setSpacing(8);
            auto* ic=new QLabel;
            ic->setPixmap(icon("type","#aebad9").pixmap(QSize(15,15)));
            ic->setStyleSheet("background:transparent;");
            auto* lb=new QLabel("字号");
            lb->setStyleSheet("background:transparent;color:#dfe6ff;font-size:12.5px;");
            auto* shell=new QWidget;
            shell->setFixedHeight(28);
            shell->setStyleSheet("background:rgba(255,255,255,16);border-radius:13px;");
            auto* sl=new QHBoxLayout(shell);
            sl->setContentsMargins(3,2,3,2);
            sl->setSpacing(2);
            const QString stepCss="QPushButton{background:rgba(255,255,255,20);color:#eef2ff;border:0;border-radius:11px;font-size:13px;font-weight:700;padding:0;min-height:22px;}QPushButton:hover{background:rgba(255,255,255,38);}";
            auto* minusBtn=new QPushButton("−");
            minusBtn->setFixedSize(24,22);minusBtn->setCursor(Qt::PointingHandCursor);minusBtn->setFocusPolicy(Qt::NoFocus);
            minusBtn->setToolTip("缩小字号");minusBtn->setStyleSheet(stepCss);
            connect(minusBtn,&QPushButton::clicked,this,[this]{fontDelta(-2);});
            sizeBadge=new QLabel(QString::number(style.px));
            sizeBadge->setFixedWidth(26);sizeBadge->setAlignment(Qt::AlignCenter);
            sizeBadge->setStyleSheet("background:transparent;color:#ffffff;font-size:12px;font-weight:600;");
            auto* plusBtn=new QPushButton("+");
            plusBtn->setFixedSize(24,22);plusBtn->setCursor(Qt::PointingHandCursor);plusBtn->setFocusPolicy(Qt::NoFocus);
            plusBtn->setToolTip("放大字号");plusBtn->setStyleSheet(stepCss);
            connect(plusBtn,&QPushButton::clicked,this,[this]{fontDelta(2);});
            sl->addWidget(minusBtn);sl->addWidget(sizeBadge);sl->addWidget(plusBtn);
            row->addWidget(ic,0);row->addWidget(lb,1);row->addWidget(shell,0);
            pl->addLayout(row);
        }

        // Background opacity slider row
        {
            auto* row=new QHBoxLayout;
            row->setContentsMargins(6,3,6,3);
            row->setSpacing(8);
            auto* ic=new QLabel;
            ic->setPixmap(icon("opacity","#aebad9").pixmap(QSize(15,15)));
            ic->setStyleSheet("background:transparent;");
            auto* lb=new QLabel("深浅");
            lb->setStyleSheet("background:transparent;color:#dfe6ff;font-size:12.5px;");
            opacityVal=new QLabel(QString("%1%").arg(style.opacity));
            opacityVal->setFixedWidth(30);opacityVal->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
            opacityVal->setStyleSheet("background:transparent;color:#9eacce;font-size:11px;");
            opacitySlider=new QSlider(Qt::Horizontal);
            opacitySlider->setRange(45,96);
            opacitySlider->setValue(style.opacity);
            opacitySlider->setFixedWidth(92);
            opacitySlider->setCursor(Qt::PointingHandCursor);
            opacitySlider->setToolTip("切换背景深浅");
            opacitySlider->setStyleSheet(
                "QSlider{border:0;background:transparent;height:18px;}"
                "QSlider::groove:horizontal{height:4px;border-radius:2px;background:rgba(255,255,255,36);}"
                "QSlider::sub-page:horizontal{height:4px;border-radius:2px;background:#746bff;}"
                "QSlider::handle:horizontal{width:14px;height:14px;margin:-5px 0;border-radius:7px;background:#ffffff;border:1px solid rgba(99,102,241,110);}");
            connect(opacitySlider,&QSlider::valueChanged,this,[this](int v){
                style.opacity=v;
                if(opacityVal) opacityVal->setText(QString("%1%").arg(v));
                update();
            });
            connect(opacitySlider,&QSlider::sliderReleased,this,[this]{controls.save();});
            row->addWidget(ic,0);row->addWidget(lb,1);row->addWidget(opacityVal,0);row->addWidget(opacitySlider,0);
            pl->addLayout(row);
        }

        auto* div2=new QWidget;
        div2->setFixedHeight(1);
        div2->setStyleSheet("background:rgba(255,255,255,22);margin:2px 4px;");
        pl->addWidget(div2);

        auto* acts=new QHBoxLayout;
        acts->setSpacing(6);
        auto addAct=[&](QString sym,QString text,QString tip,Action fn){
            auto* b=new QPushButton;
            b->setCursor(Qt::PointingHandCursor);
            b->setFocusPolicy(Qt::NoFocus);
            b->setFixedHeight(46);
            b->setToolTip(tip);
            b->setAccessibleName(tip);
            b->setObjectName(tip);
            b->setStyleSheet(
                "QPushButton{background:rgba(255,255,255,14);border:1px solid rgba(255,255,255,12);border-radius:10px;}"
                "QPushButton:hover{background:rgba(255,255,255,28);border-color:rgba(255,255,255,34);}");
            auto* bl=new QVBoxLayout(b);
            bl->setContentsMargins(2,5,2,4);
            bl->setSpacing(2);
            auto* ic=new QLabel;
            ic->setPixmap(icon(sym,"#dce4ff").pixmap(QSize(15,15)));
            ic->setAlignment(Qt::AlignCenter);
            ic->setAttribute(Qt::WA_TransparentForMouseEvents);
            ic->setStyleSheet("background:transparent;");
            auto* lb=new QLabel(text);
            lb->setAlignment(Qt::AlignCenter);
            lb->setAttribute(Qt::WA_TransparentForMouseEvents);
            lb->setStyleSheet("background:transparent;color:#d6def7;font-size:11px;");
            bl->addWidget(ic);bl->addWidget(lb);
            connect(b,&QPushButton::clicked,this,[this,fn]{closeMorePop();fn();});
            acts->addWidget(b,1);
        };
        addAct("copy","复制","复制译文",[this]{
            if(!pairs.empty()){QApplication::clipboard()->setText(copyText(pairs));state("已复制译文");}
        });
        addAct("book_plus","+词表","加入自定义词表",[this]{if(controls.addTerm) controls.addTerm();});
        addAct("history","历史","本次记录",controls.history);
        pl->addLayout(acts);

        auto* gestureHint=new QLabel("单击声波暂停 · 长按声波 0.65s 停止");
        gestureHint->setAlignment(Qt::AlignCenter);
        gestureHint->setStyleSheet("background:transparent;color:#8392b8;font-size:10.5px;padding-top:2px;");
        pl->addWidget(gestureHint);
    }else{
        bar->resize(490,38);
        status=label(bar,{14,1,134,36},"正在读取选区",12,"#d7def4");
        int x=154;
        auto tool=[&](QString symbol,QString text,QString tip,Action fn,int width=32){
            auto b=button(bar,{x,3,width,32},text,symbol,tip,fn,true);
            x+=width+2;
            return b;
        };
        tool("area","","重选区域  Ctrl + F9",controls.select);
        pauseButton=tool("pause","","暂停或继续  Ctrl + F10",controls.pause);
        dual=tool("","","双语或仅中文",[this]{style.dual=!style.dual;refresh();controls.save();},42);
        tool("","A−","缩小字号",[this]{fontDelta(-2);});
        tool("","A+","放大字号",[this]{fontDelta(2);});
        tool("copy","","复制译文",[this]{
            if(!pairs.empty()){QApplication::clipboard()->setText(copyText(pairs));state("已复制译文");}
        });
        tool("refresh","","立即重读选区",[this]{if(controls.reload) controls.reload();},30);
        tool("history","","本次记录",controls.history);
        tool("stop","","停止  Ctrl + F11",controls.stop);
        bar->setFixedSize(x+5,38);
    }
    if(web){
        setMinimumSize(bar->width()+18,200);
        browser=new QTextBrowser(this);
        browser->setOpenLinks(false);
        browser->setStyleSheet("QTextBrowser{background:transparent;border:0;selection-background-color:#504bdd;}QScrollBar:vertical{width:7px;background:transparent;} QScrollBar::handle:vertical{background:#485576;border-radius:3px;min-height:25px;}QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}");
        auto grip=new QSizeGrip(this);
        grip->setObjectName("grip");
        grip->setToolTip("拖动调整大小");
        grip->resize(20,20);
        scanAnim=new QVariantAnimation(this);
        scanAnim->setStartValue(0.f);scanAnim->setEndValue(1.f);
        scanAnim->setDuration(1100);scanAnim->setLoopCount(-1);
        connect(scanAnim,&QVariantAnimation::valueChanged,this,[this](const QVariant& v){scanT=v.toFloat();update();});
        resize(490,365);
    }else{
        resize(960,132);
        hideBar.setSingleShot(true);
        clearAfter.setSingleShot(true);
        holdTimer.setSingleShot(true);
        prevHoldTimer.setSingleShot(true);
        connect(&prevHoldTimer,&QTimer::timeout,this,[this]{
            if(paused || !hasPrevious) return;
            hasPrevious=false;
            refresh();
        });
        progressTimer.setInterval(50);
        rollAnim=new QVariantAnimation(this);
        rollAnim->setDuration(220);
        rollAnim->setStartValue(0.f);
        rollAnim->setEndValue(1.f);
        rollAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(rollAnim,&QVariantAnimation::valueChanged,this,[this](const QVariant& v){
            rollT=v.toFloat();
            update();
        });
        connect(&progressTimer,&QTimer::timeout,this,[this]{
            if(hasText && !provisional && holdTargetMs>0 && sinceShown.elapsed()<=holdTargetMs) update();
            else{progressTimer.stop();update();}
        });
        connect(&hideBar,&QTimer::timeout,this,[this]{
            if((!morePop || !morePop->isVisible()) && !underMouse() && !paused && hasText) showBarSmooth(false);
        });
        connect(&clearAfter,&QTimer::timeout,this,[this]{
            if(paused)return;
            if(!pendingFinals.empty()){advanceQueue();return;}
            hasText=false;hasPrevious=false;hasPendingDraft=false;holdTargetMs=0;progressTimer.stop();
            showBarSmooth(true);state("等待英文声音");refresh();
        });
        connect(&holdTimer,&QTimer::timeout,this,[this]{
            if(!paused) advanceQueue();
        });
    }
    refresh();
}
Float::~Float(){
    delete rescue;
    rescue=nullptr;
}
void Float::showBarSmooth(bool show){
    if(web){bar->setVisible(show);return;}
    if(!show && morePop && morePop->isVisible()) return;
    if(!barFade || !barOpacity){bar->setVisible(show);return;}
    barFade->stop();
    if(show){
        if(!bar->isVisible()){barOpacity->setOpacity(0.0);bar->show();}
        barFade->setDuration(160);
        barFade->setStartValue(barOpacity->opacity());
        barFade->setEndValue(1.0);
        barFade->start();
    }else if(bar->isVisible()){
        barFade->setDuration(260);
        barFade->setStartValue(barOpacity->opacity());
        barFade->setEndValue(0.0);
        barFade->start();
    }
}
void Float::layoutIsland(float t){
    if(web) return;
    expandT=std::clamp(t,0.f,1.f);
    const int iw=std::clamp(style.idleWidth,80,220);
    const int ew=iw+46;
    const int cw=int(std::lround(iw+(ew-iw)*expandT));
    const int ch=int(std::lround(40.f+2.f*expandT));
    bar->setFixedSize(cw,ch);
    const int sw=std::max(54,iw-22);
    if(siri) siri->setGeometry(11,(ch-36)/2,sw,36);
    const float alpha=std::clamp((expandT-0.18f)/0.72f,0.f,1.f);
    const bool showTools=expandT>0.08f;
    if(islandSep){
        islandSep->setVisible(showTools);
        islandSep->setGeometry(11+sw+7,(ch-16)/2,1,16);
        islandSep->setStyleSheet(QString("background:rgba(255,255,255,%1);").arg(int(alpha*34)));
    }
    if(moreBtn){
        moreBtn->setVisible(showTools);
        moreBtn->move(11+sw+15,(ch-28)/2);
        if(auto* db=static_cast<DotsButton*>(moreBtn)) db->setFade(alpha);
    }
    arrange();
}
void Float::expandBar(bool open,bool instant){
    if(web || !expandAnim) return;
    barExpanded=open;
    if(instant){
        expandAnim->stop();
        layoutIsland(open?1.f:0.f);
        return;
    }
    expandAnim->stop();
    expandAnim->setStartValue(expandT);
    expandAnim->setEndValue(open?1.f:0.f);
    expandAnim->setEasingCurve(open?QEasingCurve::OutCubic:QEasingCurve::InOutCubic);
    expandAnim->setDuration(open?200:180);
    expandAnim->start();
}
void Float::syncIdleWidth(){
    if(web) return;
    style.idleWidth=std::clamp(style.idleWidth,80,220);
    layoutIsland(expandT);
    if(morePop && morePop->isVisible()) positionMorePop();
}
void Float::positionMorePop(){
    if(!morePop || !moreBtn) return;
    const QPoint center=bar->mapToGlobal(QPoint(bar->width()/2,0));
    auto* scr=QGuiApplication::screenAt(center);
    if(!scr) scr=QGuiApplication::primaryScreen();
    const QRect space=scr->availableGeometry();
    int px=center.x()-morePop->width()/2;
    int py=center.y()-morePop->height()-10;
    if(py<space.top()+8) py=bar->mapToGlobal(QPoint(0,bar->height())).y()+10;
    px=std::clamp(px,space.left()+8,space.right()-morePop->width()-8);
    py=std::clamp(py,space.top()+8,space.bottom()-morePop->height()-8);
    morePop->move(px,py);
}
void Float::toggleMorePop(){
    if(!morePop) return;
    if(morePop->isVisible()){
        closeMorePop();
        return;
    }
    hideBar.stop();
    collapseTimer.stop();
    showBarSmooth(true);
    expandBar(true,true);
    if(opacitySlider && opacityVal){
        opacitySlider->blockSignals(true);
        opacitySlider->setValue(style.opacity);
        opacitySlider->blockSignals(false);
        opacityVal->setText(QString("%1%").arg(style.opacity));
    }
    if(sizeBadge) sizeBadge->setText(QString::number(style.px));
    if(finalBtn) finalBtn->setChecked(style.finalOnly);
    if(dual) dual->setChecked(style.dual);
    if(twoLineBtn) twoLineBtn->setChecked(style.twoLine);
    if(throughBtn) throughBtn->setChecked(style.clickThrough);
    if(meetingBtn) meetingBtn->setChecked(style.meetingMode);
    if(offsetVal) offsetVal->setText(QString("%1%2 ms").arg(style.offsetMs>0?"+":"").arg(style.offsetMs));
    positionMorePop();
    morePop->show();
    morePop->raise();
    if(moreBtn) moreBtn->setChecked(true);
}
void Float::closeMorePop(){
    if(morePop && morePop->isVisible()) morePop->hide();
    if(moreBtn) moreBtn->setChecked(false);
}
void Float::setScanning(bool active){
    scanning=active;
    if(!scanAnim) return;
    if(active){if(scanAnim->state()!=QAbstractAnimation::Running) scanAnim->start();}
    else{scanAnim->stop();update();}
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
        if(style.hasSavedPos){
            boundedMove(this,style.savedPos);
        }else{
            boundedMove(this,{space.center().x()-width()/2,space.bottom()-height()-50});
        }
        if(style.clickThrough) setClickThrough(true);
    }
    show();
    raise();
}
void Float::setClickThrough(bool enabled){
    style.clickThrough=enabled;
    if(throughBtn) throughBtn->setChecked(enabled);
    if(web) return;
    HWND hwnd=reinterpret_cast<HWND>(winId());
    LONG_PTR ex=GetWindowLongPtrW(hwnd,GWL_EXSTYLE);
    if(enabled) ex|=WS_EX_TRANSPARENT|WS_EX_LAYERED;
    else ex&=~WS_EX_TRANSPARENT;
    SetWindowLongPtrW(hwnd,GWL_EXSTYLE,ex);
    // Independent clickable rescue chip so click-through is never a one-way trap.
    if(enabled){
        closeMorePop();
        if(!rescue) rescue=new RescueChip([this]{setClickThrough(false);state("已关闭鼠标穿透");controls.save();});
        if(isVisible()) rescue->placeNear(frameGeometry());
    }else if(rescue){
        rescue->hide();
    }
}
void Float::syncToggles(){
    if(finalBtn) finalBtn->setChecked(style.finalOnly);
    if(dual && !web) dual->setChecked(style.dual);
    if(twoLineBtn) twoLineBtn->setChecked(style.twoLine);
    if(throughBtn) throughBtn->setChecked(style.clickThrough);
    if(meetingBtn) meetingBtn->setChecked(style.meetingMode);
    if(offsetVal) offsetVal->setText(QString("%1%2 ms").arg(style.offsetMs>0?"+":"").arg(style.offsetMs));
    if(opacitySlider && opacityVal){
        opacitySlider->blockSignals(true);
        opacitySlider->setValue(style.opacity);
        opacitySlider->blockSignals(false);
        opacityVal->setText(QString("%1%").arg(style.opacity));
    }
    if(!web){syncIdleWidth();setClickThrough(style.clickThrough);}
    if(!style.twoLine || style.previousHoldMs==0){hasPrevious=false;prevHoldTimer.stop();}
    if(style.finalOnly && provisional){pairs.clear();hasText=false;provisional=false;holdTargetMs=0;holdTimer.stop();}
    refresh();
}
void Float::state(QString msg){
    hint=msg;
    if(status){
        status->setText(paused?"已暂停":status->fontMetrics().elidedText(msg,Qt::ElideRight,status->width()));
        status->setToolTip(msg);
    }
    if(siri){
        const QString tip=paused?"已暂停 · 单击继续 · 长按 0.65s 停止":QString("%1 · 单击暂停 · 长按 0.65s 停止").arg(msg);
        siri->setToolTip(tip);
    }
    if(!web && !hasText) showBarSmooth(true);
}
void Float::level(float peak){
    if(siri) siri->setLevel(peak);
    if(meter){
        int n=std::clamp(int(std::sqrt(peak)*14),1,6);
        meter->setText(QString(n,QChar(0x258e)));
    }
}
int Float::minHoldMs(const Pairs& lines) const {
    if(lines.empty())return 0;
    int chars=0;
    for(auto c:lines.front().zh) if(!c.isSpace()) ++chars;
    return std::clamp(800+chars*65,1200,2200);
}
void Float::applyCaption(Pairs lines,bool done,quint64 segment,bool promoteCurrent){
    const int oldCardW=back.width()>0?back.width():0;
    const bool sameLiveSeg=!done && provisional && segment>0 && segment==lastDraftSeg;
    const bool promoted=promoteCurrent && !sameLiveSeg && style.twoLine && hasText && !pairs.empty() &&
       !lines.empty() && (!provisional || (segment>0 && segment!=lastDraftSeg)) && pairs.front().zh!=lines.front().zh;
    if(promoted){
        previousFinal=pairs.front();
        hasPrevious=true;
    }
    if(!style.twoLine) hasPrevious=false;
    provisional=!done;
    syncedWeb=false;
    pairs=std::move(lines);
    hasText=!pairs.empty();
    if(hasText){
        if(done){
            sinceShown.restart();
            holdTargetMs=(segment>0 && style.finalOnly && !style.twoLine)?minHoldMs(pairs):0;
            if(holdTargetMs>0){holdTimer.start(holdTargetMs);if(!progressTimer.isActive()) progressTimer.start();}
            else{holdTimer.stop();progressTimer.stop();}
        }else{
            lastDraftSeg=segment;
            lastDraftEn=pairs.front().en;
            sinceDraft.restart();
            holdTargetMs=0;
            holdTimer.stop();
            progressTimer.stop();
        }
    }else{
        holdTargetMs=0;
        holdTimer.stop();
        progressTimer.stop();
    }
    state(done?"正在听取声音":"实时同传中");
    refresh();
    if(!web && rollAnim && hasText){
        if(sameLiveSeg){
            rollT=1.f;
            animPrevW=animTargetW=back.width();
            rollAnim->stop();
        }else{
            animPrevW=oldCardW>0?oldCardW:back.width();
            animTargetW=back.width();
            rollAnim->setDuration(done?170:130);
            rollT=0.f;
            rollAnim->stop();
            rollAnim->start();
        }
    }
    clearAfter.start(done?7600:5500);
    if(bar->isVisible() && !paused && hasText && !underMouse()) hideBar.start(1300);
    if(rescue && style.clickThrough && isVisible()) rescue->placeNear(frameGeometry());
}
void Float::advanceQueue(){
    if(!pendingFinals.empty()){
        auto next=std::move(pendingFinals.front());
        pendingFinals.pop_front();
        applyCaption(std::move(next.lines),true,next.segment,true);
        // If backlog remains, shorten the next hold so captions stay synced with audio.
        if(!pendingFinals.empty()){
            holdTargetMs=std::min(holdTargetMs,pendingFinals.size()>=2?900:1600);
            holdTimer.start(holdTargetMs);
        }
        return;
    }
    if(hasPendingDraft){
        hasPendingDraft=false;
        auto next=std::move(pendingDraft);
        if(!style.finalOnly) applyCaption(std::move(next.lines),false,next.segment,true);
        return;
    }
    holdTargetMs=0;
}
void Float::content(Pairs lines,bool done,bool newPage,quint64 segment){
    if(web){
        resetScroll=newPage || (!done && (pairs.empty() || lines.size()<=pairs.size()));
        provisional=false;
        pairs=std::move(lines);
        hasText=!pairs.empty();
        state(hasText?(done?"正在跟随选区":"正在翻译…"):"未识别到英文");
        refresh();
        return;
    }
    if(segment){
        if(segment<latestSegment || (segment==latestSegment && segmentFinal))return;
        if(!done && style.finalOnly)return;
        if(done){
            if(hasPendingDraft && pendingDraft.segment<=segment) hasPendingDraft=false;
            latestSegment=segment;
            segmentFinal=true;
            // Per YiBan 3.0 spec 5.2.4: NEVER block an incoming new sentence behind reading an old sentence,
            // even in single-line or final-only mode. Old text moves to row 2 (when twoLine) or history only.
            applyCaption(std::move(lines),true,segment,true);
            return;
        }
        // In real-time mode, NEVER trap incoming live drafts behind an old sentence!
        if(style.finalOnly && hasText && !provisional && holdTargetMs>0){
            int remaining=holdTargetMs-int(sinceShown.elapsed());
            if(remaining>0){
                pendingDraft={std::move(lines),false,segment};
                hasPendingDraft=true;
                holdTimer.start(remaining);
                return;
            }
        }
        // Light anti-flicker for repeated drafts of the same segment (never swallows real new words).
        if(provisional && hasText && lastDraftSeg==segment && !lines.empty()){
            const auto& incoming=lines.front().en;
            if(incoming==lastDraftEn) return;
            if(sinceDraft.isValid() && sinceDraft.elapsed()<200) return;
            if(incoming.size()+10<lastDraftEn.size() && sinceDraft.elapsed()<650) return;
        }
        applyCaption(std::move(lines),false,segment,true);
        return;
    }
    if(!done && style.finalOnly)return;
    applyCaption(std::move(lines),done,0,true);
}
void Float::contentSynced(QString en,QString zh,QString prevZh,QString badge){
    if(web || zh.trimmed().isEmpty()) return;
    provisional=false;
    syncedWeb=true;
    syncBadgeText=badge.isEmpty()?QString("● 同频"):badge;
    if(style.twoLine && !prevZh.trimmed().isEmpty()){
        previousFinal={QString(),prevZh.trimmed()};
        hasPrevious=true;
    }else if(!style.twoLine){
        hasPrevious=false;
    }
    pairs={{en.trimmed(),zh.trimmed()}};
    hasText=true;
    holdTargetMs=0;
    holdTimer.stop();
    progressTimer.stop();
    state("网页字幕同频");
    refresh();
    rollT=1.f;
    if(rollAnim) rollAnim->stop();
    clearAfter.start(4500);
    if(bar->isVisible() && !paused && !underMouse()) hideBar.start(1300);
    if(rescue && style.clickThrough && isVisible()) rescue->placeNear(frameGeometry());
}
void Float::applyDisplayState(const DisplayState& ds){
    if(web) return;
    const bool hadPrev=hasPrevious;
    const quint64 oldPrevHash=hadPrev?qHash(previousFinal.zh):0;
    const int oldCardW=back.width()>0?back.width():0;

    if(style.twoLine && style.previousHoldMs>0 && ds.hasPrevious && !ds.prevZh.trimmed().isEmpty()){
        const bool isNewPrev=(!hadPrev || qHash(ds.prevZh)!=oldPrevHash);
        previousFinal={ds.prevEn, ds.prevZh};
        hasPrevious=true;
        if(isNewPrev && !paused){
            prevHoldTimer.start(style.previousHoldMs);
        }
    }else{
        hasPrevious=false;
        prevHoldTimer.stop();
    }

    waitingPrimary=ds.primaryWaiting;
    provisional=ds.primaryProvisional;
    syncedWeb=ds.primarySynced;
    syncBadgeText=ds.badgeText.isEmpty()?(syncedWeb?QString("● 同频"):QString("● 实时")):ds.badgeText;

    if(!ds.hasPrimary || (ds.primaryZh.trimmed().isEmpty() && !ds.primaryWaiting)){
        pairs.clear();
        hasText=hasPrevious;
        if(!hasText){
            holdTargetMs=0;holdTimer.stop();progressTimer.stop();
        }
        if(!ds.statusText.isEmpty()) state(ds.statusText);
        refresh();
        return;
    }

    const QString displayZh=ds.primaryZh.trimmed().isEmpty()
        ? (style.finalOnly?QString("等待句末定稿…"):QString("正在识别…"))
        : ds.primaryZh;
    pairs={{ds.primaryEn, displayZh}};
    hasText=true;
    holdTargetMs=0;holdTimer.stop();progressTimer.stop();
    if(!ds.statusText.isEmpty()) state(ds.statusText);
    refresh();
    if(rollAnim && !syncedWeb && oldCardW>0 && ds.primaryRevision<=1){
        animPrevW=oldCardW;
        animTargetW=back.width();
        rollAnim->setDuration(ds.primaryProvisional?110:150);
        rollT=0.f;rollAnim->stop();rollAnim->start();
    }else{
        rollT=1.f;if(rollAnim) rollAnim->stop();
    }
    if(!syncedWeb){
        clearAfter.start(ds.primaryWaiting?4800:(ds.primaryProvisional?5500:7600));
    }else{
        clearAfter.stop();
    }
    if(bar->isVisible() && !paused && !underMouse()) hideBar.start(1300);
    if(rescue && style.clickThrough && isVisible()) rescue->placeNear(frameGeometry());
}
void Float::setPaused(bool value){
    paused=value;
    if(siri) siri->setPaused(value);
    if(value){
        holdTimer.stop();prevHoldTimer.stop();progressTimer.stop();pendingFinals.clear();hasPendingDraft=false;holdTargetMs=0;
    }else{
        latestSegment=0;segmentFinal=false;lastDraftSeg=0;lastDraftEn.clear();
        if(hasPrevious && style.previousHoldMs>0) prevHoldTimer.start(style.previousHoldMs);
    }
    if(pauseButton) pauseButton->setIcon(icon(value?"play":"pause","#eff1ff"));
    if(!web){
        if(value){collapseTimer.stop();expandBar(true);}
        else if(!bar->underMouse() && (!morePop || !morePop->isVisible())) collapseTimer.start(500);
    }
    showBarSmooth(true);
    state(web?"正在跟随选区":"正在听取声音");
    if(!web && !value && hasText){clearAfter.start(7600);hideBar.start(1400);}
}
void Float::fontDelta(int delta){
    style.px=std::clamp(style.px+delta,web?12:16,web?34:46);
    if(sizeBadge) sizeBadge->setText(QString::number(style.px));
    refresh(); controls.save();
}
void Float::arrange(){
    const int by=web?5:(hasText?height()-bar->height()-1:(44-bar->height())/2);
    bar->move((width()-bar->width())/2,by);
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
    if(web && dual) dual->setText(style.dual?"双语":"中文");
    else if(dual) dual->setChecked(style.dual);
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
    zhLines=hasText?captionLines(pairs.front().zh,font,column):QStringList{};
    font.setPixelSize(std::max(12,int(style.px*.63)));font.setBold(false);
    QFontMetrics enFont(font);
    enLines=hasText && style.dual?captionLines(pairs.front().en,font,column):QStringList{};

    // Optional dimmed previous finalized sentence sitting cleanly above current caption.
    const int prevPx=std::max(13,int(style.px*.72));
    font.setPixelSize(prevPx);font.setBold(false);
    QFontMetrics prevZhFont(font);
    prevZhLines=(hasText && style.twoLine && hasPrevious)?captionLines(previousFinal.zh,font,column):QStringList{};
    prevEnLines.clear();

    const int available=std::max(zhFont.height()+enFont.height(),screen()->availableGeometry().height()-92);
    const int zhHeight=zhFont.height(),enHeight=enFont.height(),prevHeight=prevZhFont.height();
    // Reserve space for current Chinese and English first (including 6px gap); keep up to 2 compact lines for previous final.
    const int enReserve=std::min(int(enLines.size())*enHeight+6,available/3);
    limitCaption(zhLines,std::max(1,(available-enReserve)/zhHeight),zhFont,column);
    limitCaption(enLines,std::max(1,(available-int(zhLines.size())*zhHeight-6)/enHeight),enFont,column);
    const int currHeight=int(zhLines.size())*zhHeight+int(enLines.size())*enHeight+(enLines.empty()?0:6);
    if(!prevZhLines.empty()){
        const int roomForPrev=available-currHeight-14;
        const int maxPrevLines=std::min(2,roomForPrev/prevHeight);
        if(maxPrevLines<=0) prevZhLines.clear();
        else limitCaption(prevZhLines,maxPrevLines,prevZhFont,column);
    }

    int widest=0;
    for(const auto& line:prevZhLines)widest=std::max(widest,prevZhFont.horizontalAdvance(line));
    for(const auto& line:zhLines)widest=std::max(widest,zhFont.horizontalAdvance(line));
    for(const auto& line:enLines)widest=std::max(widest,enFont.horizontalAdvance(line));
    const int prevBlock=prevZhLines.empty()?0:int(prevZhLines.size())*prevHeight+12;
    int w=std::min(width(),std::max(180,widest+58));
    int h=prevBlock+currHeight+36;
    int target=hasText?h+52:44;
    if(height()!=target) {
        auto bottom=geometry().bottom();
        resize(width(),target);
        if(isVisible()) boundedMove(this,{x(),bottom-target+1});
    }
    back=QRect((width()-w)/2,4,w,h);
    prevBack=prevZhLines.empty()?QRect():QRect(back.left()+18,back.top()+22+int(prevZhLines.size())*prevHeight+4,w-36,1);
    arrange();
    update();
}
void Float::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    if(web){
        p.setBrush(QColor(17,23,44,248));
        p.setPen(QPen(QColor("#334066"),1.0));
        p.drawRoundedRect(QRectF(.5,.5,width()-1,height()-1),16,16);
        p.setPen(QColor("#2c385a"));p.drawLine(15,47,width()-15,47);
        if(scanning){
            const float lx=15.f+scanT*(width()-90.f);
            QLinearGradient gl(lx,47,lx+60,47);
            gl.setColorAt(0.0,QColor(101,86,239,0));
            gl.setColorAt(0.5,QColor(79,227,200,235));
            gl.setColorAt(1.0,QColor(101,86,239,0));
            p.setPen(QPen(gl,2.2));
            p.drawLine(QPointF(lx,47),QPointF(lx+60,47));
        }
        return;
    }
    if(!hasText)return;
    // Dynamic-island width easing during 220ms OutCubic caption transitions.
    int drawW=back.width();
    if(rollT<0.999f && animPrevW>0 && animTargetW>0){
        drawW=int(animPrevW+(animTargetW-animPrevW)*rollT);
    }
    const QRect card((width()-drawW)/2,back.top(),drawW,back.height());
    // Glass card fill + crisp 1px rim + subtle top grip pill.
    p.setBrush(QColor(11,16,33,style.opacity*255/100));
    p.setPen(QPen(QColor(255,255,255,40),1.0));
    p.drawRoundedRect(card.adjusted(0,0,-1,-1),16,16);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255,255,255,58));
    p.drawRoundedRect(QRectF(card.center().x()-15,card.top()+4,30,3),1.5,1.5);
    // Reading-hold progress hairline at bottom edge of card.
    if(!provisional && holdTargetMs>0){
        const float ratio=std::clamp(float(sinceShown.elapsed())/float(holdTargetMs),0.f,1.f);
        if(ratio>0.01f && ratio<1.f){
            QLinearGradient pg(card.left()+16,0,card.right()-16,0);
            pg.setColorAt(0.0,QColor("#6556ef"));
            pg.setColorAt(1.0,QColor("#4fe3c8"));
            p.setBrush(pg);
            p.drawRoundedRect(QRectF(card.left()+16,card.bottom()-3,(card.width()-32)*ratio,2),1,1);
        }
    }
    // Live streaming ("● 实时") or web track zero-latency sync ("● 同频") pill.
    if((provisional || syncedWeb) && hasText){
        auto lf=this->font();lf.setPixelSize(9.5);lf.setBold(true);p.setFont(lf);
        const QRect lbox(card.left()+10,card.top()+6,48,15);
        p.setBrush(syncedWeb?QColor(99,102,241,175):QColor(20,184,166,155));
        p.setPen(QPen(syncedWeb?QColor(165,180,252,195):QColor(94,234,212,175),1));
        p.drawRoundedRect(lbox,7.5,7.5);
        p.setPen(QColor("#f5f7ff"));
        p.drawText(lbox,Qt::AlignCenter,syncedWeb?syncBadgeText:QString("● 实时"));
    }
    // Pending queue badge ("● 待读 +N").
    if(!pendingFinals.empty()){
        const QString qtxt=QString("● 待读 +%1").arg(pendingFinals.size());
        auto qf=this->font();qf.setPixelSize(9);qf.setBold(true);p.setFont(qf);
        const QRect qbox(card.right()-62,card.top()+4,54,14);
        p.setBrush(QColor(90,80,234,165));
        p.setPen(QPen(QColor(171,164,255,165),1));
        p.drawRoundedRect(qbox,7,7);
        p.setPen(QColor("#eef0ff"));
        p.drawText(qbox,Qt::AlignCenter,qtxt);
    }

    const int slidePrev=int((1.f-rollT)*18.f);
    const int slideCurr=int((1.f-rollT)*11.f);
    int top=card.top()+22;
    auto font=this->font();
    if(!prevZhLines.empty()){
        font.setPixelSize(std::max(13,int(style.px*.72)));font.setBold(false);
        p.setPen(QColor(168,180,208,int(175+rollT*60)));p.setFont(font);
        int row=p.fontMetrics().height();
        for(const auto& line:prevZhLines){
            p.drawText(QRect(32,top+slidePrev,width()-64,row),Qt::TextSingleLine|Qt::AlignCenter,line);
            top+=row;
        }
        p.setPen(QColor(255,255,255,34));
        p.drawLine(card.left()+18,prevBack.top(),card.right()-18,prevBack.top());
        top+=12;
    }
    font.setPixelSize(waitingPrimary?std::max(15,int(style.px*0.78)):style.px);font.setBold(!waitingPrimary);
    const int currAlpha=int(85+rollT*170);
    QColor zhCol=waitingPrimary?QColor(186,198,228,currAlpha):(provisional?QColor(218,232,255,currAlpha):QColor(247,248,255,currAlpha));
    p.setPen(zhCol);p.setFont(font);
    auto drawLines=[&](const QStringList& lines){
        int row=p.fontMetrics().height();
        for(const auto& line:lines){
            p.drawText(QRect(32,top+slideCurr,width()-64,row),Qt::TextSingleLine|Qt::AlignCenter,line);
            top+=row;
        }
    };
    drawLines(zhLines);
    if(style.dual){
        font.setPixelSize(std::max(12,int(style.px*.63)));font.setBold(false);
        p.setPen(QColor(222,228,246,currAlpha));p.setFont(font);
        top+=6;drawLines(enLines);
    }
}
void Float::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton){
        dragging=true;
        windowHandle()->startSystemMove();
    }
}
void Float::mouseReleaseEvent(QMouseEvent* e){
    QWidget::mouseReleaseEvent(e);
    if(dragging && !web){
        dragging=false;
        style.hasSavedPos=true;
        style.savedPos=QPoint(x(),geometry().bottom()-43);
        controls.save();
    }
}
void Float::wheelEvent(QWheelEvent* e){if(!web)fontDelta(e->angleDelta().y()>0?2:-2);}
void Float::enterEvent(QEnterEvent*){hideBar.stop();showBarSmooth(true);}
void Float::leaveEvent(QEvent*){if(!web && (!morePop || !morePop->isVisible()))hideBar.start(600);}
void Float::closeEvent(QCloseEvent* e){closeMorePop();e->ignore();controls.stop();}
}
