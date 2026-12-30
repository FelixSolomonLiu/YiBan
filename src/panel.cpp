#include "panel.h"
#include <QApplication>
#include <QCoreApplication>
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
#include <QEasingCurve>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QKeyEvent>
#include <thread>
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
    lake("assets/lake.png"),jobs([this](int token,QString text){fail(token,text);}),
    bridgeJobs([](int,QString){}) {
    setAttribute(Qt::WA_TranslucentBackground);
    setMinimumSize(540,360);
    resize(std::max(540,prefs.value("window/width",608).toInt()),
           std::max(360,prefs.value("window/height",644).toInt()));
    setWindowTitle("译伴 · 实时翻译");
    for(int i=0;i<2;i++){
        QString prefix=i?"page/":"video/";
        styles[i].dual=prefs.value(prefix+"bilingual",true).toBool();
        styles[i].px=std::clamp(prefs.value(prefix+"size",styles[i].px).toInt(),i?12:16,i?34:46);
    }
    styles[0].opacity=std::clamp(prefs.value("video/opacity",82).toInt(),45,100);
    // Schema 3: default to true real-time streaming (finalOnly=false) with two-line rolling context.
    const int pacingSchema=prefs.value("video/pacingSchema",1).toInt();
    styles[0].finalOnly=pacingSchema<3?false:prefs.value("video/finalOnly",false).toBool();
    styles[0].twoLine=pacingSchema<2?true:prefs.value("video/twoLine",true).toBool();
    const QString em=prefs.value("engine/mode","auto").toString();
    engineMode.store(em=="audio"?EngineMode::AudioOnly:(em=="web"?EngineMode::WebOnly:EngineMode::Auto),std::memory_order_relaxed);
    accelMode.store(prefs.value("engine/accel","auto").toString()=="cpu"?AccelMode::CpuOnly:AccelMode::Auto,std::memory_order_relaxed);
    llmForText.store(prefs.value("engine/llmForText",false).toBool(),std::memory_order_relaxed);
    preferredLlmModel=prefs.value("engine/llmModel","").toString();
    const QString tk=prefs.value("engine/translator",LocalLlmServer::available()?"local_llm":"argos").toString();
    auto kind=tk=="custom"?TranslatorKind::CustomApi:(tk=="argos"?TranslatorKind::LocalArgos:TranslatorKind::LocalLlm);
    if(kind==TranslatorKind::LocalLlm && !LocalLlmServer::available()) kind=TranslatorKind::LocalArgos;
    translatorKind.store(kind,std::memory_order_relaxed);
    {
        std::lock_guard g(cfgLock);
        onlineCfg.enabled=prefs.value("online/enabled",false).toBool();
        onlineCfg.baseUrl=prefs.value("online/baseUrl","https://api.deepseek.com/v1").toString();
        const QString encKey=prefs.value("online/apiKeyEnc","").toString();
        onlineCfg.apiKey=encKey.isEmpty()?prefs.value("online/apiKey","").toString():unprotectSecret(encKey);
        onlineCfg.model=prefs.value("online/model","deepseek-chat").toString();
    }
    const QString hkKeys[4]={"hotkeys/video","hotkeys/web","hotkeys/pause","hotkeys/stop"};
    const QString hkDef[4]={"Ctrl+F8","Ctrl+F9","Ctrl+F10","Ctrl+F11"};
    for(int k=0;k<4;++k) hotkeySeqs[k]=prefs.value(hkKeys[k],hkDef[k]).toString().trimmed();
    styles[0].clickThrough=false;
    if(prefs.contains("video/posX") && prefs.contains("video/posY")){
        styles[0].hasSavedPos=true;
        styles[0].savedPos=QPoint(prefs.value("video/posX").toInt(),prefs.value("video/posY").toInt());
    }
    mainExcludeCapture=prefs.value("window/excludeCapture",false).toBool();
    skipDrafts.store(styles[0].finalOnly,std::memory_order_relaxed);
    setStyleSheet("QPushButton:focus{outline:none;}QPushButton[kb=\"true\"]:focus{outline:2px solid #7060ea;outline-offset:-3px;}");
    tabAnim=new QVariantAnimation(this);
    tabAnim->setDuration(200);
    tabAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(tabAnim,&QVariantAnimation::valueChanged,this,[this](const QVariant& v){
        tabSlide=v.toFloat();
        update();
    });
    localLlm.setPreferredModel(preferredLlmModel);
    layoutPanel();
    registerHotkeys(false);
    setupBridge();
    syncLocalLlm();
    qApp->installEventFilter(this);
    fitWindow();
    // Main panel is capturable by default (OBS/Snipping Tool/remote support); only web reader excludes capture.
    if(mainExcludeCapture) captureExcluded=SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()),0x11);
    else captureExcluded=false;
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
    tray.setToolTip("译伴 2.6.0 · 纯本地双引擎同频翻译");
    menu.addAction("返回主窗口",this,[this]{activateSession();});
    hotkeyMenuActs[0]=menu.addAction("视频翻译    "+formatHotkeyDisplay(hotkeySeqs[0]),this,[this]{videoKey();});
    hotkeyMenuActs[1]=menu.addAction("框选网页    "+formatHotkeyDisplay(hotkeySeqs[1]),this,[this]{selectArea();});
    hotkeyMenuActs[2]=menu.addAction("暂停 / 继续    "+formatHotkeyDisplay(hotkeySeqs[2]),this,[this]{pause();});
    throughAction=menu.addAction("字幕鼠标穿透",this,[this]{
        styles[0].clickThrough=!styles[0].clickThrough;
        if(floating && mode==Video) floating->syncToggles();
        save();updateControls();
    });
    throughAction->setCheckable(true);
    throughAction->setChecked(styles[0].clickThrough);
    excludeAction=menu.addAction("主窗口防截屏",this,[this]{
        mainExcludeCapture=!mainExcludeCapture;
        excludeAction->setChecked(mainExcludeCapture);
        captureExcluded=SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()),mainExcludeCapture?0x11:0x00) && mainExcludeCapture;
        if(captureLink) captureLink->setText(mainExcludeCapture?"录屏兼容：防截屏":"录屏兼容：已开");
        save();
    });
    excludeAction->setCheckable(true);
    excludeAction->setChecked(mainExcludeCapture);
    menu.addAction("引擎与加速设置",this,[this]{activateSession();openSettings();});
    menu.addAction("本次记录",this,[this]{showHistory();});
    menu.addSeparator();
    menu.addAction("退出",this,[this]{close();});
    tray.setContextMenu(&menu);
    connect(&tray,&QSystemTrayIcon::activated,this,[this](auto reason){
        if(reason==QSystemTrayIcon::Trigger || reason==QSystemTrayIcon::DoubleClick)activateSession();
    });
    tray.show();
    QStringList conflicts;
    for(int k=0;k<4;++k)if(!hotkeySeqs[k].isEmpty() && !hotkeys[k]) conflicts<<formatHotkeyDisplay(hotkeySeqs[k]);
    if(!conflicts.empty()) QTimer::singleShot(700,this,[this,conflicts]{
        tray.showMessage("部分快捷键已被占用",conflicts.join("、")+"，可在「引擎设置」中修改。");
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
    label(this,{199,21,54,28},"2.6.0",12,purple,true);
    button(this,{417,17,34,34},"","history","本次记录",[this]{showHistory();});
    button(this,{456,17,34,34},"","help","快速上手",[]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/快速上手.html"));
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
    srcLbl=label(text,{0,47,120,33},"英文原文",13,ink,true);
    charBadge=label(text,{92,47,180,33},"0 / 24,000 字符",12,muted);
    dstLbl=label(text,{0,225,120,34},"中文译文",13,ink,true);
    const QString editStyle="QPlainTextEdit{background:white;border:1px solid #dfe4f4;border-radius:12px;padding:9px;font-size:15px;color:#182747;selection-background-color:#5e55ea;}QPlainTextEdit:focus{border:1px solid #8884fb;}";
    source=new QPlainTextEdit(text);
    source->setGeometry(0,84,558,138);source->setStyleSheet(editStyle);
    source->setTabChangesFocus(true);
    source->setAcceptDrops(true);
    source->installEventFilter(this);
    source->viewport()->installEventFilter(this);
    source->setPlaceholderText("输入英文，或拖入 / 粘贴 .txt、.md、.srt 文档…");
    target=new QPlainTextEdit(text);
    target->setGeometry(0,264,558,138);target->setStyleSheet(editStyle);
    target->setReadOnly(true);
    target->setTabChangesFocus(true);
    target->setPlaceholderText("译文将显示在这里");
    importBtn=button(text,{346,47,68,33}," 导入","upload","导入 txt/md/srt 文件",[this]{importTextFile();});
    clearTxtBtn=button(text,{419,47,64,33}," 清空","trash","清空文本",[this]{source->clear();});
    pasteTxtBtn=button(text,{488,47,69,33}," 粘贴","paste","从剪贴板粘贴",[this]{source->paste();});
    copyTxtBtn=button(text,{462,225,94,33}," 复制译文","copy","复制当前显示的译文",[this]{
        if(!target->toPlainText().isEmpty()){
            QApplication::clipboard()->setText(target->toPlainText());
            hint->setText(textComplete?"已复制全部译文":"已复制当前已译部分");
        }
    });
    connect(source,&QPlainTextEdit::textChanged,this,[this]{
        updateCharCount();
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
    hint=label(this,{25,601,280,35},"",12,muted,false,Qt::AlignLeft|Qt::AlignVCenter);
    settingsLink=button(this,{310,604,68,28},"引擎设置","","双引擎、GPU 加速与可选 API 设置",[this]{openSettings();});
    settingsLink->setStyleSheet("QPushButton{background:transparent;color:#0f766e;font-size:12px;font-weight:600;border:0;border-radius:6px;}QPushButton:hover{background:#e6f7f5;}");
    glossLink=button(this,{382,604,68,28},"编辑词表","","打开或编辑自定义词表",[this]{openGlossary();});
    glossLink->setStyleSheet("QPushButton{background:transparent;color:#5446e5;font-size:12px;font-weight:600;border:0;border-radius:6px;}QPushButton:hover{background:#eceaff;}");
    captureLink=button(this,{454,604,132,28},mainExcludeCapture?"录屏兼容：防截屏":"录屏兼容：已开","","切换主窗口是否允许截屏录屏",[this]{
        mainExcludeCapture=!mainExcludeCapture;
        if(excludeAction) excludeAction->setChecked(mainExcludeCapture);
        captureExcluded=SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()),mainExcludeCapture?0x11:0x00) && mainExcludeCapture;
        captureLink->setText(mainExcludeCapture?"录屏兼容：防截屏":"录屏兼容：已开");
        save();
    });
    captureLink->setStyleSheet("QPushButton{background:transparent;color:#5f6d8e;font-size:12px;font-weight:600;border:0;border-radius:6px;}QPushButton:hover{background:#eceefa;}");
    panelGrip=new QSizeGrip(this);
    panelGrip->setToolTip("拖动调整窗口大小");
    panelGrip->resize(18,18);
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
        device=combo(panel,{212,257,252,32});
        device->addItem("系统默认播放设备",QString());
        try {
            for(auto& s:speakers()){
                device->addItem(device->fontMetrics().elidedText(s.label,Qt::ElideRight,210),s.id);
                device->setItemData(device->count()-1,s.label,Qt::ToolTipRole);
            }
        } catch(const std::exception&) {device->setToolTip("开始翻译时会尝试读取默认设备");}
        device->setCurrentIndex(std::max(0,device->findData(prefs.value("output",QString()))));
        previewBtn=button(panel,{472,257,71,32},"试听","","临时试听所选设备是否有声音",[this]{toggleAudioPreview();});
        previewBtn->setCheckable(true);
        previewBtn->setStyleSheet(selectionStyle(false));
        previewWave=new SiriWave(panel,[this]{toggleAudioPreview();});
        previewWave->setGeometry(472,257,71,32);
        previewWave->setToolTip("点击停止试听");
        previewWave->setActive(false);
        previewWave->setVisible(false);
        devHintLabel=label(panel,{195,306,213,32},"",11,"#0f766e",false,Qt::AlignRight|Qt::AlignVCenter);
        refreshDevHint();
        speed=combo(panel,{418,306,125,32});
        speed->addItems({"快速响应","精细识别"});
        // Recommend small.en by default on 8+ logical-thread CPUs (RTF ~0.29 with drafts, ~0.10 with 定).
        const int modelSchema=prefs.value("video/modelSchema",1).toInt();
        const bool defaultPrecise=std::thread::hardware_concurrency()>=8;
        speed->setCurrentIndex((modelSchema<2?defaultPrecise:prefs.value("precise",defaultPrecise).toBool())?1:0);
        quickFinal=button(panel,{122,355,54,32},"仅定稿","","仅看定稿（推荐）",[this]{
            styles[0].finalOnly=!styles[0].finalOnly;
            skipDrafts.store(styles[0].finalOnly,std::memory_order_relaxed);
            if(floating && mode==Video) floating->syncToggles();
            updateControls();save();
        });
        quickFinal->setCheckable(true);
        quickTwoLine=button(panel,{180,355,44,32},"双行","","双行滚动保留上一句",[this]{
            styles[0].twoLine=!styles[0].twoLine;
            if(floating && mode==Video) floating->syncToggles();
            updateControls();save();
        });
        quickTwoLine->setCheckable(true);
        quickThrough=button(panel,{228,355,44,32},"穿透","","字幕鼠标穿透",[this]{
            styles[0].clickThrough=!styles[0].clickThrough;
            if(floating && mode==Video) floating->syncToggles();
            updateControls();save();
        });
        quickThrough->setCheckable(true);
        // Move dual/opacity/size cleanly right with clear breathing room.
        dual[0][0]->setGeometry(282,355,46,32);
        dual[0][1]->setGeometry(332,355,56,32);
        button(panel,{398,355,32,32},"","opacity","调整字幕背景深浅",[this]{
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
    if(previewAudioOn) stopAudioPreview();
    webCueActive.store(false,std::memory_order_relaxed);
    webCueAtMs.store(0,std::memory_order_relaxed);
    lastWebCueEn.clear();
    typing.stop();
    jobs.cancel();
    const float prevTab=float(mode);
    mode=page;
    if(tabAnim && isVisible()){
        tabAnim->stop();
        tabAnim->setStartValue(prevTab);
        tabAnim->setEndValue(float(page));
        tabAnim->start();
    }else{
        tabSlide=float(page);
    }
    for(int i=0;i<3;++i){
        bool active=page==i;
        pages[i]->setVisible(active);
        tabs[i]->setIcon(icon(tabIcons[i],active?purple:muted));
        tabs[i]->setStyleSheet(active?
            "QPushButton{color:#584bec;background:transparent;border:0;border-radius:10px;font-size:15px;font-weight:700;}":
            "QPushButton{color:#5c6784;background:transparent;border:0;border-radius:10px;font-size:15px;}QPushButton:hover{color:#3c4a70;}");
    }
    run->setText("  "+actionNames[page]);
    run->setAccessibleName(actionNames[page]);
    run->setIcon(icon(page==Video?"play":tabIcons[page],"white"));
    keyHint->setVisible(page!=Text && hotkeys[page]);
    keyHint->setText(formatHotkeyDisplay(hotkeySeqs[page]));
    hint->setText(tips[page]);
    updateControls();
    resizeEvent(nullptr);
    if(page==Text){
        updateCharCount();
        source->setFocus();
        if(!source->document()->isEmpty() && !textComplete)typing.start(200);
    }
}
void Panel::updateControls(){
    for(int i=0;i<2;++i){
        sizes[i]->setText(QString::number(styles[i].px));
        for(int j=0;j<2;++j)dual[i][j]->setStyleSheet(selectionStyle(styles[i].dual==(j==0)));
    }
    if(quickFinal){quickFinal->setChecked(styles[0].finalOnly);quickFinal->setStyleSheet(selectionStyle(styles[0].finalOnly));}
    if(quickTwoLine){quickTwoLine->setChecked(styles[0].twoLine);quickTwoLine->setStyleSheet(selectionStyle(styles[0].twoLine));}
    if(quickThrough){quickThrough->setChecked(styles[0].clickThrough);quickThrough->setStyleSheet(selectionStyle(styles[0].clickThrough));}
    if(throughAction) throughAction->setChecked(styles[0].clickThrough);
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
    resize(std::min(width(),available.width()),std::min(height(),available.height()));
    boundedMove(this,pos());
}
void Panel::resizeEvent(QResizeEvent*){
    if(!run || !hint)return;
    int delta=height()-644;
    int bodyDelta=std::max(delta,-144);
    int dx=width()-608;
    int bodyW=std::max(558,width()-50);
    int wExtra=bodyW-558;
    run->setGeometry(25,545+delta,width()-50,53);
    hint->setGeometry(25,601+delta,std::max(150,width()-345),35);
    if(settingsLink) settingsLink->setGeometry(width()-308,604+delta,68,28);
    if(glossLink) glossLink->setGeometry(width()-236,604+delta,68,28);
    if(captureLink) captureLink->setGeometry(width()-164,604+delta,138,28);
    keyHint->move(461+dx,13);
    if(panelGrip) panelGrip->move(width()-20,height()-20);
    for(auto b:findChildren<QPushButton*>(QString(),Qt::FindDirectChildrenOnly)){
        if(b->y()!=17)continue;
        if(!b->property("headerX").isValid())b->setProperty("headerX",b->x());
        b->move(b->property("headerX").toInt()+dx,17);
    }
    for(auto l:findChildren<QLabel*>(QString(),Qt::FindDirectChildrenOnly)){
        if(l->text()=="2.6.0")l->setVisible(width()>=465);
        if(l->text()=="实时翻译")l->setVisible(width()>=425);
    }
    bodyScroll->setGeometry(25,125,width()-50,std::max(30,403+delta));
    body->resize(bodyW,403+bodyDelta);
    const bool wideText=(width()>=880);
    for(int i=0;i<3;++i){
        int tabStep=(width()-53)/3;
        tabs[i]->setGeometry(29+tabStep*i,77,tabStep-5,43);
        auto children=pages[i]->findChildren<QWidget*>(QString(),Qt::FindDirectChildrenOnly);
        for(auto child:children){
            if(!child->property("baseRect").isValid())child->setProperty("baseRect",child->geometry());
            auto base=child->property("baseRect").toRect();
            if(i==2){
                if(wideText){
                    // Wide desktop side-by-side layout: English left, Chinese right, full height.
                    const int colW=(bodyW-16)/2;
                    const int paneH=std::max(140,body->height()-90);
                    if(base.y()<=40 && base.x()>=450){base.translate(wExtra,0);child->setGeometry(base);continue;}
                    if(child==source){child->setGeometry(0,84,colW,paneH);continue;}
                    if(child==target){child->setGeometry(colW+16,84,colW,paneH);continue;}
                    if(child==srcLbl){child->setGeometry(0,47,80,33);continue;}
                    if(child==charBadge){child->setGeometry(74,47,160,33);continue;}
                    if(child==importBtn){child->setGeometry(colW-208,47,66,33);continue;}
                    if(child==clearTxtBtn){child->setGeometry(colW-137,47,64,33);continue;}
                    if(child==pasteTxtBtn){child->setGeometry(colW-68,47,68,33);continue;}
                    if(child==dstLbl){child->setGeometry(colW+16,47,100,33);continue;}
                    if(child==copyTxtBtn){child->setGeometry(bodyW-94,47,94,33);continue;}
                }else{
                    if(base.y()>=225)base.translate(0,bodyDelta/2);
                    if(base.x()>=340)base.translate(wExtra,0);
                    if(qobject_cast<QPlainTextEdit*>(child)){
                        base.setWidth(bodyW);
                        base.setHeight(std::max(48,base.height()+bodyDelta/2));
                    }
                }
            }else if(base.y()>=255){
                base.translate(0,bodyDelta);
                if(base.x()>=120)base.translate(wExtra,0);
            }else if(base.y()<=40 && base.x()>=450){
                base.translate(wExtra,0);
            }else if(base.y()>45){
                child->setVisible(delta>=0 && mode==i);
                if(wExtra>0) base.translate(wExtra/2,0);
            }
            child->setGeometry(base);
        }
        pages[i]->resize(body->size());
    }
    update();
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
    prefs.setValue("video/twoLine",styles[0].twoLine);
    prefs.setValue("video/pacingSchema",3);
    prefs.setValue("video/modelSchema",2);
    if(styles[0].hasSavedPos){
        prefs.setValue("video/posX",styles[0].savedPos.x());
        prefs.setValue("video/posY",styles[0].savedPos.y());
    }
    prefs.setValue("window/width",width());
    prefs.setValue("window/height",height());
    prefs.setValue("window/excludeCapture",mainExcludeCapture);
    prefs.setValue("engine/mode",engineMode.load()==EngineMode::AudioOnly?"audio":(engineMode.load()==EngineMode::WebOnly?"web":"auto"));
    prefs.setValue("engine/accel",accelMode.load()==AccelMode::CpuOnly?"cpu":"auto");
    prefs.setValue("engine/llmForText",llmForText.load());
    prefs.setValue("engine/llmModel",preferredLlmModel);
    const QString hkKeys[4]={"hotkeys/video","hotkeys/web","hotkeys/pause","hotkeys/stop"};
    for(int k=0;k<4;++k) prefs.setValue(hkKeys[k],hotkeySeqs[k]);
    const auto tk=translatorKind.load();
    prefs.setValue("engine/translator",tk==TranslatorKind::CustomApi?"custom":(tk==TranslatorKind::LocalArgos?"argos":"local_llm"));
    {
        std::lock_guard g(cfgLock);
        prefs.setValue("online/enabled",onlineCfg.enabled);
        prefs.setValue("online/baseUrl",onlineCfg.baseUrl);
        prefs.setValue("online/apiKeyEnc",protectSecret(onlineCfg.apiKey));
        prefs.remove("online/apiKey");
        prefs.setValue("online/model",onlineCfg.model);
    }
    skipDrafts.store(styles[0].finalOnly,std::memory_order_relaxed);
    prefs.setValue("output",device->currentData().toString());
    prefs.setValue("precise",speed->currentIndex()==1);
    prefs.setValue("interval",period->currentIndex());
    prefs.sync();
}
void Panel::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    QLinearGradient bg(0,0,width(),height());bg.setColorAt(0,QColor("#f1f2fd"));bg.setColorAt(.46,QColor("#f9faff"));bg.setColorAt(1,QColor("#f4f6ff"));
    p.setBrush(bg);p.setPen(QColor("#d7ddf3"));p.drawRoundedRect(QRectF(.5,.5,width()-1,height()-1),22,22);
    p.setPen(QColor("#d1d7eb"));p.drawLine(width()-107,28,width()-107,41);
    p.setPen(Qt::NoPen);p.setBrush(QColor("#ebeef7"));p.drawRoundedRect(25,73,width()-50,51,14,14);
    // Smooth 200ms OutCubic sliding white active tab pill.
    const int tabStep=(width()-53)/3;
    const int pillX=29+int(tabSlide*tabStep);
    p.setBrush(Qt::white);p.setPen(QColor("#dce1f8"));
    p.drawRoundedRect(pillX,77,tabStep-5,43,10,10);
    if(mode==Text || width()<608 || height()<500)return;
    const int cardW=width()-50;
    const int wOff=(width()-608)/2;
    p.setBrush(Qt::white);p.setPen(QColor("#dfe4f3"));
    p.drawRoundedRect(25,369+height()-644,cardW,157,15,15);
    p.setPen(QColor("#edeff7"));
    for(int y:{422,471})p.drawLine(42,y+height()-644,width()-41,y+height()-644);
    if(height()<644)return;
    if(mode==Web){
        p.setPen(QColor("#dfe4f3"));p.drawRoundedRect(25+wOff,173,558,183,15,15);
        p.setPen(QPen(QColor("#9e98ff"),1.7,Qt::DashLine));p.setBrush(QColor("#f7f7ff"));
        p.drawRoundedRect(48+wOff,246,232,92,10,10);
        p.setPen(Qt::NoPen);p.setBrush(QColor("#1a213b"));p.drawRoundedRect(327+wOff,246,234,93,10,10);
        return;
    }
    QPainterPath path;path.addRoundedRect(25+wOff,173,558,183,15,15);p.setClipPath(path);
    p.drawPixmap(QRect(25+wOff,173,558,183),lake);
    auto style=styles[0];
    // Top-left & live mode status pill on preview card.
    p.setPen(Qt::NoPen);p.setBrush(QColor(10,13,39,115));p.drawRoundedRect(39+wOff,186,104,24,12,12);
    p.setPen(Qt::white);auto f=font();f.setPixelSize(11);f.setBold(false);p.setFont(f);
    p.drawText(QRect(39+wOff,186,104,24),Qt::AlignCenter,"实时联动预览");
    QStringList tags;
    tags<<(style.twoLine?"双行":"单行");
    tags<<(style.finalOnly?"仅定稿":"实时同传");
    if(style.clickThrough) tags<<"穿透中";
    const QString tagText=tags.join(" · ");
    const int tw=p.fontMetrics().horizontalAdvance(tagText)+22;
    p.setBrush(style.clickThrough?QColor(217,119,6,170):QColor(20,184,166,135));
    p.drawRoundedRect(569+wOff-tw,186,tw,24,12,12);
    p.setPen(QColor("#f5fffd"));
    p.drawText(QRect(569+wOff-tw,186,tw,24),Qt::AlignCenter,tagText);

    // Interactive preview caption reflecting dual / twoLine / finalOnly / opacity / size.
    auto px=std::clamp(int(style.px*.75),14,30);
    const int prevBlock=style.twoLine?24:0;
    const int enBlock=style.dual?22:0;
    int w=std::max(304,px*13+42),h=prevBlock+px+22+enBlock;
    const int cardTop=344-h;
    p.setPen(Qt::NoPen);p.setBrush(QColor(14,17,38,style.opacity*255/100));
    p.drawRoundedRect(304+wOff-w/2,cardTop,w,h,13,13);
    p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(255,255,255,46),1));
    p.drawRoundedRect(304+wOff-w/2,cardTop,w,h,13,13);
    int y=cardTop+10;
    if(style.twoLine){
        f.setBold(false);f.setPixelSize(11);p.setFont(f);
        p.setPen(QColor("#a8b4d0"));
        p.drawText(QRect(40+wOff,y,528,16),Qt::AlignCenter,"风穿过松林，湖面泛起微光。");
        p.setPen(QColor(255,255,255,34));
        p.drawLine(304+wOff-w/2+18,y+20,304+wOff+w/2-18,y+20);
        y+=24;
    }
    p.setPen(style.finalOnly?QColor("#f7f8ff"):QColor("#dbe8ff"));
    f.setPixelSize(px);f.setBold(true);p.setFont(f);
    p.drawText(QRect(40+wOff,y-2,528,px+8),Qt::AlignCenter,
               style.finalOnly?"夜幕降临，湖面渐渐平静。":"● 夜幕降临，湖面渐渐…");
    y+=px+8;
    if(style.dual){
        f.setBold(false);f.setPixelSize(12);p.setFont(f);p.setPen(QColor("#dee4f6"));
        p.drawText(QRect(40+wOff,y,528,18),Qt::AlignCenter,"As night falls, the lake grows still.");
    }
}
void Panel::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton && e->pos().y()<72)windowHandle()->startSystemMove();
}
}
