#include "panel.h"
#include <QApplication>
#include <QDesktopServices>
#include <QClipboard>
#include <QUrl>
#include <QDir>
#include <QPainter>
#include <QPainterPath>
#include <QWindow>
#include <QMouseEvent>
#include <QStandardPaths>
#include <QFontMetrics>
#include <QVBoxLayout>
#include <QMessageBox>
#include <QAbstractItemView>
#include <windows.h>

namespace yiban {
namespace {
const QString purple="#594df1",ink="#192847",muted="#697695";
const QStringList tabText={"视频声音","网页框选","文本翻译"};
const QStringList tabIcons={"video","area","text"};
const QStringList actionNames={"开始视频翻译","框选翻译区域","翻译文本"};
const QStringList tips={"播放英文视频，字幕会悬浮在屏幕下方","只识别框内的文字，按 Esc 可取消框选","输入或粘贴英文，停顿后自动翻译"};
void glyph(QWidget* parent,QRect rect,QString name,QString color=muted){
    auto l=label(parent,rect,"");
    l->setPixmap(icon(name,color).pixmap(rect.size(),l->devicePixelRatioF()));
}
auto selectionStyle(bool on){
    return QString("QPushButton{border:0;border-radius:8px;font-size:13px;background:%1;color:%2;font-weight:%3;}QPushButton:hover{background:#e6e7fd;}")
        .arg(on?"#e9e8ff":"#f4f5fa",on?purple:"#5c6887").arg(on?700:400);
}
QComboBox* combo(QWidget* parent,QRect box){
    auto c=new QComboBox(parent);
    c->setGeometry(box);
    c->setCursor(Qt::PointingHandCursor);
    c->setStyleSheet("QComboBox{background:#f3f5fa;color:#30426a;border:0;border-radius:8px;padding:4px 8px;font-size:13px;}QComboBox:hover{background:#eceefa;}QComboBox::drop-down{border:none;width:26px;}QComboBox::down-arrow{width:0;height:0;}QAbstractItemView{selection-background-color:#5a51e1;selection-color:white;background:white;color:#243054;}");
    glyph(c,{box.width()-22,9,14,14},"down");
    return c;
}
}
Panel::Panel():
    QWidget(nullptr,Qt::Window|Qt::FramelessWindowHint|Qt::WindowMinimizeButtonHint),
    prefs(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/preferences.ini",QSettings::IniFormat),
    lake("assets/lake.png"),jobs([this](int token,QString text){fail(token,text);}) {
    setAttribute(Qt::WA_TranslucentBackground);
    resize(608,644);
    setWindowTitle("译伴 · 实时翻译");
    for(int i=0;i<2;i++){
        QString prefix=i?"page/":"video/";
        styles[i].dual=prefs.value(prefix+"bilingual",true).toBool();
        styles[i].px=std::clamp(prefs.value(prefix+"size",styles[i].px).toInt(),i?12:16,i?34:46);
    }
    styles[0].opacity=std::clamp(prefs.value("video/opacity",82).toInt(),45,100);
    styles[0].finalOnly=prefs.value("video/finalOnly",false).toBool();
    setStyleSheet("QPushButton:focus{outline:2px solid #7060ea;outline-offset:-3px;}");
    for(int k=0;k<4;k++)
        hotkeys[k]=RegisterHotKey(reinterpret_cast<HWND>(winId()),430+k,MOD_NOREPEAT|MOD_CONTROL,VK_F8+k);
    layoutPanel();
    fitWindow();
    captureExcluded=SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()),0x11);
    workAreaChanged=connect(screen(),&QScreen::availableGeometryChanged,this,&Panel::fitWindow);
    if(windowHandle())connect(windowHandle(),&QWindow::screenChanged,this,[this](QScreen* next){
        disconnect(workAreaChanged);
        if(next){
            workAreaChanged=connect(next,&QScreen::availableGeometryChanged,this,&Panel::fitWindow);
            fitWindow();
        }
    });
    auto discover=new QTimer(this);
    discover->setInterval(3000);
    connect(discover,&QTimer::timeout,this,[this]{if(!live && isVisible() && mode==Video)refreshDevices();});
    discover->start();
    switchTo(Video);
    typing.setSingleShot(true);
    connect(&typing,&QTimer::timeout,this,[this]{runText();});
    connect(&ticker,&QTimer::timeout,this,[this]{snapshot();});
    connect(qApp,&QApplication::screenRemoved,this,[this](QScreen* screen){
        if((live && display==screen) || !pads.empty()) stop();
    });
    tray.setIcon(windowIcon());
    tray.setToolTip("译伴 2.1 · 本地英中翻译");
    menu.addAction("返回主窗口",this,[this]{activateSession();});
    menu.addAction("视频翻译    Ctrl + F8",this,[this]{videoKey();});
    menu.addAction("框选网页    Ctrl + F9",this,[this]{selectArea();});
    menu.addAction("暂停 / 继续    Ctrl + F10",this,[this]{pause();});
    menu.addAction("本次记录",this,[this]{showHistory();});
    menu.addSeparator();
    menu.addAction("退出",this,[this]{close();});
    tray.setContextMenu(&menu);
    connect(&tray,&QSystemTrayIcon::activated,this,[this](auto reason){
        if(reason==QSystemTrayIcon::Trigger || reason==QSystemTrayIcon::DoubleClick)activateSession();
    });
    tray.show();
    QStringList conflicts;
    for(int k=0;k<4;++k)if(!hotkeys[k]) conflicts<<QString("Ctrl + F%1").arg(k+8);
    if(!conflicts.empty()) QTimer::singleShot(700,this,[this,conflicts]{
        tray.showMessage("部分快捷键已被占用",conflicts.join("、")+"，可使用窗口按钮操作。");
    });
}
Panel::~Panel(){
    closing=true;
    stop(false);
    for(int k=0;k<4;++k)if(hotkeys[k]) UnregisterHotKey(reinterpret_cast<HWND>(winId()),430+k);
}
void Panel::layoutPanel(){
    auto logo=label(this,{25,15,40,40},"");
    logo->setPixmap(QIcon("assets/logo.png").pixmap(QSize(40,40),devicePixelRatioF()));
    label(this,{72,11,58,46},"译伴",23,ink,true);
    label(this,{127,13,140,43},"实时翻译",13,muted);
    label(this,{199,21,47,28},"2.1",12,purple,true);
    button(this,{417,17,34,34},"","history","本次记录",[this]{showHistory();});
    button(this,{456,17,34,34},"","help","快速上手",[]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir::current().absoluteFilePath("快速上手.html")));
    });
    button(this,{511,17,34,34},"","min","最小化",[this]{showMinimized();});
    button(this,{550,17,34,34},"","close","退出",[this]{close();});
    bodyScroll=new QScrollArea(this);
    bodyScroll->setFrameShape(QFrame::NoFrame);
    bodyScroll->setStyleSheet("QScrollArea{background:transparent;border:0;}");
    body=new QWidget;
    bodyScroll->setWidget(body);
    body->setAutoFillBackground(false);
    bodyScroll->viewport()->setAutoFillBackground(false);
    for(int i=0;i<3;i++){
        tabs[i]=button(this,{29+185*i,77,180,43},"  "+tabText[i],"",tabText[i],[this,i]{switchTo(Mode(i));});
        tabs[i]->setIconSize({20,20});
        pages[i]=new QWidget(body);
        pages[i]->setGeometry(0,0,558,403);
        label(pages[i],{3,3,40,39},"英语",14,ink,true);
        glyph(pages[i],{45,14,18,18},"arrow");
        label(pages[i],{74,3,90,39},"简体中文",14,ink,true);
        glyph(pages[i],{476,15,16,16},"shield","#008775");
        label(pages[i],{502,4,55,38},"本地离线",13,"#008775");
    }
    options(Video);options(Web);
    auto web=pages[Web];
    label(web,{22,59,450,33},"框选网页上的英文段落",17,ink,true);
    label(web,{22,87,520,28},"阅读浮窗会显示译文。滚动网页，选区里的新内容会自动翻译。",13,muted);
    label(web,{41,122,213,90},"The city wakes up\nat sunrise.",16,"#415477");
    glyph(web,{268,155,22,22},"arrow",purple);
    label(web,{314,139,220,36},"日出时，城市苏醒。",18,"white");
    label(web,{314,165,220,27},"The city wakes up at sunrise.",13,"#e3e8ff");
    auto text=pages[Text];
    label(text,{0,47,120,33},"英文原文",13,ink,true);
    label(text,{0,225,120,34},"中文译文",13,ink,true);
    const QString editStyle="QPlainTextEdit{background:white;border:1px solid #dfe4f4;border-radius:12px;padding:9px;font-size:16px;color:#182747;selection-background-color:#5e55ea;}QPlainTextEdit:focus{border:1px solid #8884fb;}";
    source=new QPlainTextEdit(text);
    source->setGeometry(0,84,558,138);source->setStyleSheet(editStyle);
    source->setTabChangesFocus(true);
    source->setPlaceholderText("输入英文，或在这里粘贴网页中的段落…");
    target=new QPlainTextEdit(text);
    target->setGeometry(0,264,558,138);target->setStyleSheet(editStyle);
    target->setReadOnly(true);
    target->setTabChangesFocus(true);
    target->setPlaceholderText("译文将显示在这里");
    button(text,{419,47,64,33}," 清空","trash","清空文本",[this]{source->clear();});
    button(text,{488,47,69,33}," 粘贴","paste","从剪贴板粘贴",[this]{source->paste();});
    button(text,{462,225,94,33}," 复制译文","copy","复制当前显示的译文",[this]{
        if(!target->toPlainText().isEmpty()){
            QApplication::clipboard()->setText(target->toPlainText());
            hint->setText(textComplete?"已复制全部译文":"已复制当前已译部分");
        }
    });
    connect(source,&QPlainTextEdit::textChanged,this,[this]{
        jobs.cancel();typing.stop();textComplete=false;
        target->clear();
        if(source->document()->isEmpty()){hint->setText(tips[Text]);return;}
        hint->setText("等待输入完成…");typing.start(450);
    });
    run=button(this,{25,545,558,53},"","","开始翻译",[this]{
        if(mode==Video)videoKey();else if(mode==Web)selectArea();else runText();
    });
    run->setIconSize({21,21});
    run->setStyleSheet("QPushButton{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #6556ef,stop:1 #5148d6);color:white;font-size:17px;font-weight:700;border-radius:13px;border:0;}QPushButton:hover{background:#5143dc;}QPushButton:pressed{background:#4236c7;}");
    keyHint=label(run,{461,13,82,27},"",13,"white",false,Qt::AlignCenter);
    keyHint->setStyleSheet("color:white;font-size:13px;background:rgba(255,255,255,28);border-radius:7px;");
    hint=label(this,{25,601,558,35},"",13,muted,false,Qt::AlignCenter);
}
void Panel::options(int i){
    QWidget* panel=pages[i];
    const QStringList names=i?QStringList{"检查间隔","浮窗内容","译文字号"}:QStringList{"声音来源","语音识别","字幕样式"};
    const QStringList symbols=i?QStringList{"history","layers","text"}:QStringList{"sound","speed","cc"};
    for(int j=0;j<3;++j){
        glyph(panel,{19,264+j*49,18,18},symbols[j]);
        label(panel,{45,255+j*49,130,35},names[j]);
    }
    int left=i?422:258,top=i?306:355;
    for(int b=0;b<2;++b)
        dual[i][b]=button(panel,{left+58*b,top,b?63:50,32},b?"仅中文":"双语","",b?"仅中文":"中英双语",
            [this,i,b]{styles[i].dual=b==0;updateControls();});
    if(!i){
        device=combo(panel,{249,257,294,32});
        device->addItem("系统默认播放设备",QString());
        try {
            for(auto& s:speakers()){
                device->addItem(device->fontMetrics().elidedText(s.label,Qt::ElideRight,250),s.id);
                device->setItemData(device->count()-1,s.label,Qt::ToolTipRole);
            }
        } catch(const std::exception&) {device->setToolTip("开始翻译时会尝试读取默认设备");}
        device->setCurrentIndex(std::max(0,device->findData(prefs.value("output",QString()))));
        label(panel,{200,306,208,32},"精细模式会增加字幕延迟",12,"#818bab",false,Qt::AlignRight|Qt::AlignVCenter);
        speed=combo(panel,{418,306,125,32});
        speed->addItems({"快速响应","精细识别"});
        speed->setCurrentIndex(prefs.value("precise",false).toBool()?1:0);
        button(panel,{392,355,32,32},"","opacity","调整字幕背景深浅",[this]{
            auto& value=styles[0].opacity;
            value=value>=95?50:std::min(96,value+16);updateControls();
        });
    }else{
        label(panel,{200,257,208,32},"画面不变时跳过识别",12,"#818bab",false,Qt::AlignRight|Qt::AlignVCenter);
        period=combo(panel,{418,257,125,32});
        for(int ms:{350,650,1000,1500,2500}) period->addItem(QString::number(ms*.001,'g',3)+" 秒",ms);
        period->setCurrentIndex(std::clamp(prefs.value("interval",1).toInt(),0,period->count()-1));
    }
    auto adjust=[this,i](int n){auto& a=styles[i];a.px=std::clamp(a.px+n,i?12:16,i?34:46);updateControls();};
    button(panel,{448,355,30,32},"","minus","减小字号",[adjust]{adjust(-2);});
    sizes[i]=label(panel,{479,355,34,32},"",14,ink,true,Qt::AlignCenter);
    button(panel,{514,355,30,32},"","plus","增大字号",[adjust]{adjust(2);});
}
void Panel::switchTo(Mode page){
    if(live)stop(false);
    typing.stop();
    jobs.cancel();
    mode=page;
    for(int i=0;i<3;++i){
        bool active=page==i;
        pages[i]->setVisible(active);
        tabs[i]->setIcon(icon(tabIcons[i],active?purple:muted));
        tabs[i]->setStyleSheet(active?
            "QPushButton{color:#584bec;background:white;border:1px solid #dce1f8;border-radius:10px;font-size:15px;font-weight:700;}":
            "QPushButton{color:#5c6784;background:transparent;border:0;border-radius:10px;font-size:15px;}QPushButton:hover{background:#f6f7fd;}");
    }
    run->setText("  "+actionNames[page]);
    run->setAccessibleName(actionNames[page]);
    run->setIcon(icon(page==Video?"play":tabIcons[page],"white"));
    keyHint->setVisible(page!=Text && hotkeys[page]);
    keyHint->setText(page==Web?"Ctrl + F9":"Ctrl + F8");
    hint->setText(tips[page]);
    updateControls();
    resizeEvent(nullptr);
    if(page==Text){
        source->setFocus();
        if(!source->document()->isEmpty() && !textComplete)typing.start(200);
    }
}
void Panel::updateControls(){
    for(int i=0;i<2;++i){
        sizes[i]->setText(QString::number(styles[i].px));
        for(int j=0;j<2;++j)dual[i][j]->setStyleSheet(selectionStyle(styles[i].dual==(j==0)));
    }
    update();
}
void Panel::refreshDevices(){
    if(device->view()->isVisible())return;
    auto selected=device->currentData().toString();
    try{
        auto available=speakers();
        bool unchanged=device->count()==int(available.size())+1;
        for(int i=0;unchanged && i<int(available.size());++i)
            unchanged=device->itemData(i+1).toString()==available[i].id &&
                      device->itemData(i+1,Qt::ToolTipRole).toString()==available[i].label;
        if(unchanged)return;
        device->clear();device->addItem("系统默认播放设备",QString());
        for(const auto& e:available){
            device->addItem(device->fontMetrics().elidedText(e.label,Qt::ElideRight,250),e.id);
            device->setItemData(device->count()-1,e.label,Qt::ToolTipRole);
        }
        int index=device->findData(selected);
        device->setCurrentIndex(std::max(0,index));
        if(index<0 && !selected.isEmpty()){
            device->setToolTip("上次设备已断开，请确认当前播放设备后再开始");
            hint->setText("上次设备已断开，已选择系统默认设备，请确认后再开始");
        }
    }catch(const std::exception&){device->setToolTip("设备不可用，请连接扬声器或耳机");}
}
void Panel::fitWindow(){
    auto available=screen()->availableGeometry();
    resize(std::min(608,available.width()),std::min(644,available.height()));
    boundedMove(this,pos());
}
void Panel::resizeEvent(QResizeEvent*){
    if(!run || !hint)return;
    int delta=height()-644;
    int bodyDelta=std::max(delta,-144);
    int dx=width()-608;
    run->setGeometry(25,545+delta,width()-50,53);
    hint->setGeometry(25,601+delta,width()-50,35);
    keyHint->move(461+dx,13);
    for(auto b:findChildren<QPushButton*>(QString(),Qt::FindDirectChildrenOnly)){
        if(b->y()!=17)continue;
        if(!b->property("headerX").isValid())b->setProperty("headerX",b->x());
        b->move(b->property("headerX").toInt()+dx,17);
    }
    for(auto l:findChildren<QLabel*>(QString(),Qt::FindDirectChildrenOnly)){
        if(l->text()=="2.1")l->setVisible(width()>=465);
        if(l->text()=="实时翻译")l->setVisible(width()>=425);
    }
    bodyScroll->setGeometry(25,125,width()-50,std::max(30,403+delta));
    body->resize(558,403+bodyDelta);
    for(int i=0;i<3;++i){
        int tabStep=(width()-53)/3;
        tabs[i]->setGeometry(29+tabStep*i,77,tabStep-5,43);
        auto children=pages[i]->findChildren<QWidget*>(QString(),Qt::FindDirectChildrenOnly);
        for(auto child:children){
            if(!child->property("baseRect").isValid())child->setProperty("baseRect",child->geometry());
            auto base=child->property("baseRect").toRect();
            if(i==2){
                if(base.y()>=225)base.translate(0,bodyDelta/2);
                if(qobject_cast<QPlainTextEdit*>(child))base.setHeight(std::max(48,base.height()+bodyDelta/2));
            }else if(base.y()>=255)base.translate(0,bodyDelta);
            else if(base.y()>45)child->setVisible(delta==0 && mode==i);
            child->setGeometry(base);
        }
        pages[i]->resize(body->size());

    }
}
void Panel::activateSession(){
    if(live && floating){floating->show();floating->raise();floating->activateWindow();return;}
    restoreWindow();
}
void Panel::save(){
    for(int i=0;i<2;++i){
        QString prefix=i?"page/":"video/";
        prefs.setValue(prefix+"bilingual",styles[i].dual);
        prefs.setValue(prefix+"size",styles[i].px);
    }
    prefs.setValue("video/opacity",styles[0].opacity);
    prefs.setValue("video/finalOnly",styles[0].finalOnly);
    prefs.setValue("output",device->currentData().toString());
    prefs.setValue("precise",speed->currentIndex()==1);
    prefs.setValue("interval",period->currentIndex());
    prefs.sync();
}
void Panel::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    QLinearGradient bg(0,0,608,644);bg.setColorAt(0,QColor("#f1f2fd"));bg.setColorAt(.46,QColor("#f9faff"));bg.setColorAt(1,QColor("#f4f6ff"));
    p.setBrush(bg);p.setPen(QColor("#d7ddf3"));p.drawRoundedRect(QRectF(.5,.5,width()-1,height()-1),22,22);
    p.setPen(QColor("#d1d7eb"));p.drawLine(width()-107,28,width()-107,41);
    p.setPen(Qt::NoPen);p.setBrush(QColor("#ebeef7"));p.drawRoundedRect(25,73,width()-50,51,14,14);
    if(mode==Text || width()<608 || height()<500)return;
    p.setBrush(Qt::white);p.setPen(QColor("#dfe4f3"));
    p.drawRoundedRect(25,369+height()-644,558,157,15,15);
    p.setPen(QColor("#edeff7"));
    for(int y:{422,471})p.drawLine(42,y+height()-644,567,y+height()-644);
    if(height()<644)return;
    if(mode==Web){
        p.setPen(QColor("#dfe4f3"));p.drawRoundedRect(25,173,558,183,15,15);
        p.setPen(QPen(QColor("#9e98ff"),1.7,Qt::DashLine));p.setBrush(QColor("#f7f7ff"));
        p.drawRoundedRect(48,246,232,92,10,10);
        p.setPen(Qt::NoPen);p.setBrush(QColor("#1a213b"));p.drawRoundedRect(327,246,234,93,10,10);
        return;
    }
    QPainterPath path;path.addRoundedRect(25,173,558,183,15,15);p.setClipPath(path);
    p.drawPixmap(QRect(25,173,558,183),lake);
    p.setPen(Qt::NoPen);p.setBrush(QColor(10,13,39,87));p.drawRoundedRect(39,186,79,25,12,12);
    p.setPen(Qt::white);auto f=font();f.setPixelSize(12);p.setFont(f);
    p.drawText(QRect(39,186,79,25),Qt::AlignCenter,"字幕预览");
    auto style=styles[0];
    auto px=std::clamp(int(style.px*.75),14,32);
    int w=std::max(282,px*12+40),h=px+22+(style.dual?23:0);
    p.setPen(Qt::NoPen);p.setBrush(QColor(14,17,38,style.opacity*255/100));p.drawRoundedRect(304-w/2,342-h,w,h,12,12);
    p.setPen(Qt::white);f.setPixelSize(px);f.setBold(true);p.setFont(f);
    p.drawText(QRect(40,348-h,528,px+10),Qt::AlignCenter,"夜幕降临，湖面渐渐平静。");
    if(style.dual){f.setBold(false);f.setPixelSize(13);p.setFont(f);p.drawText(QRect(40,311,528,22),Qt::AlignCenter,"As night falls, the lake grows still.");}
}
void Panel::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton && e->pos().y()<72)windowHandle()->startSystemMove();
}
}
