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
auto selectionStyle(bool on,bool dark=false){
    if(dark){
        return QString("QPushButton{border:%1;border-radius:8px;font-size:12.5px;background:%2;color:%3;font-weight:%4;}QPushButton:hover{background:#2d3660;}")
            .arg(on?"1px solid #5952a8":"1px solid transparent",on?"#2e2b59":"#222949",on?"#c4bfff":"#aab6d6").arg(on?700:500);
    }
    return QString("QPushButton{border:%1;border-radius:8px;font-size:12.5px;background:%2;color:%3;font-weight:%4;}QPushButton:hover{background:#e6e7fd;}")
        .arg(on?"1px solid #d5d2fb":"1px solid transparent",on?"#eeecff":"#f4f5fa",on?purple:"#566382").arg(on?700:500);
}
auto segHalfStyle(bool on,bool dark=false){
    if(dark){
        return QString("QPushButton{border:0;border-radius:7px;font-size:12.5px;background:%1;color:%2;font-weight:%3;}QPushButton:hover{background:%4;}")
            .arg(on?"#353166":"transparent",on?"#e7e4ff":"#98a5c7").arg(on?700:500).arg(on?"#3d3975":"#273056");
    }
    return QString("QPushButton{border:%1;border-radius:7px;font-size:12.5px;background:%2;color:%3;font-weight:%4;}QPushButton:hover{background:%5;}")
        .arg(on?"1px solid #dad8f7":"0",on?"#ffffff":"transparent",on?purple:"#5b6887").arg(on?700:500).arg(on?"#ffffff":"#e7e9f6");
}
auto comboStyleSheet(bool dark){
    if(dark){
        return QString("QComboBox{background:#222949;color:#e6ecff;border:1px solid #303963;border-radius:8px;padding:4px 26px 4px 10px;font-size:13px;}QComboBox:hover{background:#283157;border-color:#424e82;}QComboBox::drop-down{border:none;width:24px;}QComboBox::down-arrow{width:0;height:0;}QAbstractItemView{selection-background-color:#5f55ea;selection-color:white;background:#1c223f;color:#e6ecff;border:1px solid #343f6e;}");
    }
    return QString("QComboBox{background:#f3f5fa;color:#30426a;border:1px solid #e6eaf5;border-radius:8px;padding:4px 26px 4px 10px;font-size:13px;}QComboBox:hover{background:#eceefa;border-color:#d8def0;}QComboBox::drop-down{border:none;width:24px;}QComboBox::down-arrow{width:0;height:0;}QAbstractItemView{selection-background-color:#5a51e1;selection-color:white;background:white;color:#243054;}");
}
QComboBox* combo(QWidget* parent,QRect box,QList<QLabel*>& chevrons){
    auto c=new QComboBox(parent);
    c->setGeometry(box);
    c->setCursor(Qt::PointingHandCursor);
    c->setStyleSheet(comboStyleSheet(false));
    auto* ch=label(c,{box.width()-22,9,14,14},"");
    ch->setPixmap(icon("down",muted).pixmap(QSize(14,14),ch->devicePixelRatioF()));
    chevrons.push_back(ch);
    return c;
}
}
Panel::Panel():
    QWidget(nullptr,Qt::Window|Qt::FramelessWindowHint|Qt::WindowMinimizeButtonHint),
    prefs(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/preferences.ini",QSettings::IniFormat),
    lake("assets/lake.png"),jobs([this](int token,QString text){fail(token,text);},300),
    bridgeJobs([](int,QString){},60),bridgeFastJobs([](int,QString){},45) {
    setAttribute(Qt::WA_TranslucentBackground);
    setMinimumSize(540,360);
    resize(std::max(540,prefs.value("window/width",608).toInt()),
           std::max(360,prefs.value("window/height",644).toInt()));
    setWindowTitle("译伴 · 实时翻译");
    const SyncConfig loadedSync=loadSyncConfig(prefs,prefs.fileName(),&configWarnings);
    syncStore.update(loadedSync);
    subState.applyConfig(loadedSync);
    for(int i=0;i<2;i++){
        QString prefix=i?"page/":"video/";
        styles[i].dual=i?prefs.value(prefix+"bilingual",true).toBool():loadedSync.bilingual;
        styles[i].px=std::clamp(prefs.value(prefix+"size",styles[i].px).toInt(),i?12:16,i?34:46);
    }
    styles[0].opacity=std::clamp(prefs.value("video/opacity",82).toInt(),45,100);
    styles[0].idleWidth=std::clamp(prefs.value("video/idleWidth",135).toInt(),80,220);
    styles[0].finalOnly=loadedSync.finalOnly;
    styles[0].twoLine=loadedSync.twoLine;
    styles[0].offsetMs=loadedSync.offsetMs;
    styles[0].previousHoldMs=loadedSync.previousHoldMs;
    styles[0].meetingMode=false;
    engineMode.store(loadedSync.sourceMode==SourceMode::AudioOnly?EngineMode::AudioOnly:
        (loadedSync.sourceMode==SourceMode::WebOnly?EngineMode::WebOnly:EngineMode::Auto),std::memory_order_relaxed);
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
    darkMode=prefs.value("window/darkMode",false).toBool();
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
    applyTheme();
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
    discover->setInterval(2500);
    connect(discover,&QTimer::timeout,this,[this]{
        if(!live && isVisible() && mode==Video) refreshDevices();
        if(isVisible()) refreshDevHint();
    });
    discover->start();
    switchTo(Video);
    typing.setSingleShot(true);
    connect(&typing,&QTimer::timeout,this,[this]{runText();});
    connect(&ticker,&QTimer::timeout,this,[this]{snapshot();});
    syncTicker.setInterval(500);
    connect(&syncTicker,&QTimer::timeout,this,[this]{onSyncTick();});
    syncTicker.start();
    connect(qApp,&QApplication::screenRemoved,this,[this](QScreen* screen){
        if((live && display==screen) || !pads.empty()) stop();
    });
    tray.setIcon(windowIcon());
    tray.setToolTip("译伴 3.0 · 字幕同步与本地双引擎");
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
        if(captureLink) captureLink->setText(mainExcludeCapture?"防截屏 · 开":"防截屏 · 关");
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
    brandTitle=label(this,{72,11,56,46},"译伴",22,ink,true);
    brandSub=label(this,{124,14,68,42},"实时翻译",12.5,muted);
    verBadge=label(this,{192,22,48,25},"3.0",11,purple,true,Qt::AlignCenter);
    themeBtn=button(this,{358,17,34,34},"","moon","切换深浅色主题",[this]{darkMode=!darkMode;applyTheme();save();});
    gearBtn=button(this,{394,17,34,34},"","settings","引擎与加速设置",[this]{openSettings();});
    histBtn=button(this,{430,17,34,34},"","history","本次记录",[this]{showHistory();});
    helpBtn=button(this,{466,17,34,34},"","help","快速上手",[]{
        QDesktopServices::openUrl(QUrl::fromLocalFile(QCoreApplication::applicationDirPath()+"/快速上手.html"));
    });
    minBtnTop=button(this,{518,17,34,34},"","min","最小化",[this]{showMinimized();});
    closeBtnTop=button(this,{554,17,34,34},"","close","退出",[this]{close();});
    bodyScroll=new QScrollArea(this);
    bodyScroll->setFrameShape(QFrame::NoFrame);
    bodyScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    bodyScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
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
        themedInkLabels.push_back(label(pages[i],{3,3,40,39},"英语",14,ink,true));
        auto* arw=label(pages[i],{45,14,18,18},"");
        themedIcons.push_back({arw,"arrow"});
        themedInkLabels.push_back(label(pages[i],{74,3,90,39},"简体中文",14,ink,true));
        auto* shd=label(pages[i],{474,15,16,16},"");
        shd->setPixmap(icon("shield","#0d9488").pixmap(QSize(16,16),shd->devicePixelRatioF()));
        label(pages[i],{497,4,60,38},"本地离线",13,"#0d9488",true);
    }
    options(Video);options(Web);
    auto web=pages[Web];
    webPreviewTitle=label(web,{22,59,450,33},"框选网页上的英文段落",17,ink,true);
    themedInkLabels.push_back(webPreviewTitle);
    webPreviewSub=label(web,{22,87,520,28},"阅读浮窗会显示译文。滚动网页，选区里的新内容会自动翻译。",13,muted);
    themedMutedLabels.push_back(webPreviewSub);
    webPreviewSrc=label(web,{41,122,213,90},"The city wakes up\nat sunrise.",16,"#415477");
    auto* warw=label(web,{268,155,22,22},"");
    warw->setPixmap(icon("arrow",purple).pixmap(QSize(22,22),warw->devicePixelRatioF()));
    label(web,{314,139,220,36},"日出时，城市苏醒。",18,"white");
    label(web,{314,165,220,27},"The city wakes up at sunrise.",13,"#e3e8ff");
    auto text=pages[Text];
    srcLbl=label(text,{0,47,120,33},"英文原文",13,ink,true);
    themedInkLabels.push_back(srcLbl);
    charBadge=label(text,{92,47,180,33},"0 / 24,000 字符",12,muted);
    dstLbl=label(text,{0,225,120,34},"中文译文",13,ink,true);
    themedInkLabels.push_back(dstLbl);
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
    run->setIconSize({20,20});
    run->setStyleSheet("QPushButton{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #6959f2,stop:1 #5147d8);color:white;font-size:16.5px;font-weight:700;border-radius:13px;border:1px solid rgba(255,255,255,52);}QPushButton:hover{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #7365f6,stop:1 #5b51e0);}QPushButton:pressed{background:#4337c7;}");
    keyHint=label(run,{469,14,76,24},"",11.5,"white",true,Qt::AlignCenter);
    keyHint->setStyleSheet("color:rgba(255,255,255,235);font-size:11.5px;font-weight:600;background:rgba(255,255,255,38);border:1px solid rgba(255,255,255,44);border-radius:7px;");
    hint=label(this,{25,602,290,32},"",12,muted,false,Qt::AlignLeft|Qt::AlignVCenter);
    themedMutedLabels.push_back(hint);
    settingsLink=button(this,{326,604,68,28},"引擎设置","","双引擎、GPU 加速与组件下载",[this]{openSettings();});
    glossLink=button(this,{400,604,68,28},"编辑词表","","打开或编辑自定义词表",[this]{openGlossary();});
    captureLink=button(this,{474,604,96,28},mainExcludeCapture?"防截屏 · 开":"防截屏 · 关","","切换主窗口是否允许截屏录屏",[this]{
        mainExcludeCapture=!mainExcludeCapture;
        if(excludeAction) excludeAction->setChecked(mainExcludeCapture);
        captureExcluded=SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()),mainExcludeCapture?0x11:0x00) && mainExcludeCapture;
        captureLink->setText(mainExcludeCapture?"防截屏 · 开":"防截屏 · 关");
        save();
    });
    panelGrip=new QSizeGrip(this);
    panelGrip->setToolTip("拖动调整窗口大小");
    panelGrip->resize(18,18);
}
void Panel::options(int i){
    QWidget* panel=pages[i];
    const QStringList names=i?QStringList{"检查间隔","浮窗内容","译文字号"}:QStringList{"声音来源","语音识别","字幕样式"};
    const QStringList symbols=i?QStringList{"history","layers","text"}:QStringList{"sound","speed","cc"};
    for(int j=0;j<3;++j){
        auto* ic=label(panel,{18,264+j*49,18,18},"");
        themedIcons.push_back({ic,symbols[j]});
        themedInkLabels.push_back(label(panel,{44,255+j*49,80,35},names[j],13.5,ink,true));
    }
    // Unified segmented control shell for 双语 | 仅中文.
    const int segX=i?440:268, segY=i?306:355, segW=100;
    dualShell[i]=new QWidget(panel);
    dualShell[i]->setGeometry(segX,segY,segW,32);
    for(int b=0;b<2;++b){
        dual[i][b]=button(dualShell[i],{b?46:3,3,b?51:43,26},b?"仅中文":"双语","",b?"仅中文":"中英双语",
            [this,i,b]{
                styles[i].dual=b==0;
                if(i==0){auto c=currentSyncConfig();c.bilingual=styles[0].dual;applySyncConfig(c,true);}
                else updateControls();
            });
    }
    if(!i){
        // Always-visible Video tab controls: source selector, speed preset, effective status, local video & sync settings.
        sourceBox=combo(panel,{162,7,96,30},comboChevrons);
        sourceBox->addItem("自动","auto");
        sourceBox->addItem("仅网页","web");
        sourceBox->addItem("仅文件","file");
        sourceBox->addItem("仅声音","audio");
        const auto curCfg=currentSyncConfig();
        sourceBox->setCurrentIndex(std::max(0,sourceBox->findData(SyncConfig::sourceModeKey(curCfg.sourceMode))));
        sourceBox->setToolTip("选择字幕与语音来源；手动锁定优先");
        connect(sourceBox,&QComboBox::currentIndexChanged,this,[this]{
            auto c=currentSyncConfig();
            c.sourceMode=SyncConfig::parseSourceMode(sourceBox->currentData().toString());
            applySyncConfig(c,true);
        });

        presetBox=combo(panel,{264,7,114,30},comboChevrons);
        presetBox->addItem("跟读优先","follow");
        presetBox->addItem("均衡","balanced");
        presetBox->addItem("稳定优先","stable");
        presetBox->addItem("自定义","custom");
        auto syncPresetIdx=[this](SpeedPreset p){
            int idx=p==SpeedPreset::FollowFirst?0:(p==SpeedPreset::Balanced?1:(p==SpeedPreset::StableFirst?2:3));
            presetBox->blockSignals(true);
            presetBox->setCurrentIndex(idx);
            presetBox->blockSignals(false);
        };
        syncPresetIdx(curCfg.preset());
        presetBox->setToolTip("一次性切换识别档、暂译更新间隔、确认次数与空闲精修");
        connect(presetBox,&QComboBox::currentIndexChanged,this,[this]{
            const QString key=presetBox->currentData().toString();
            if(key=="custom") return;
            auto c=currentSyncConfig();
            if(key=="follow") c.applyPreset(SpeedPreset::FollowFirst);
            else if(key=="balanced") c.applyPreset(SpeedPreset::Balanced);
            else if(key=="stable") c.applyPreset(SpeedPreset::StableFirst);
            applySyncConfig(c,true);
        });

        syncBtn=button(panel,{384,7,82,30},"同步设置","","打开同步与预设全部设置",[this]{openSettings(1);});
        syncBtn->setStyleSheet(selectionStyle(false,darkMode));

        effectiveLbl=label(panel,{2,231,264,22},"实际生效：等待开始",11,muted,false,Qt::AlignLeft|Qt::AlignVCenter);
        themedMutedLabels.push_back(effectiveLbl);
        authFallbackBtn=button(panel,{266,230,66,24},"允许接管","","允许自动切换为系统声音实时识别",[this]{
            extAudioAuthorized.store(true);
            if(live && mode==Video && !paused && !audioCaptureRunning.load()) listen();
            refreshEffectiveStatus();
        });
        authFallbackBtn->setStyleSheet(selectionStyle(true,darkMode));
        authFallbackBtn->setVisible(false);
        openVideoBtn=button(panel,{334,230,72,24},"打开视频","","打开本地 MP4 并关联 SRT/VTT 或独立预解码",[this]{openLocalVideo();});
        openVideoBtn->setStyleSheet(selectionStyle(false,darkMode));
        openLiveBtn=button(panel,{412,230,72,24},"同步直播","","接入本地可控实时音画源进行同步缓冲观看",[this]{openControlledLive();});
        openLiveBtn->setStyleSheet(selectionStyle(false,darkMode));
        auto* moreSyncBtn=button(panel,{490,230,68,24},"会议开关","","切换本次会议模式（零缓冲零等待，不改保存偏好）",[this]{
            auto c=currentSyncConfig();c.meetingMode=!c.meetingMode;applySyncConfig(c,false);
        });
        moreSyncBtn->setCheckable(true);
        moreSyncBtn->setObjectName("meetingQuickBtn");
        moreSyncBtn->setStyleSheet(selectionStyle(false,darkMode));

        device=combo(panel,{204,257,252,32},comboChevrons);
        device->addItem("系统默认播放设备",QString());
        try {
            for(auto& s:speakers()){
                device->addItem(device->fontMetrics().elidedText(s.label,Qt::ElideRight,205),s.id);
                device->setItemData(device->count()-1,s.label,Qt::ToolTipRole);
            }
        } catch(const std::exception&) {device->setToolTip("开始翻译时会尝试读取默认设备");}
        device->setCurrentIndex(std::max(0,device->findData(prefs.value("output",QString()))));
        previewBtn=button(panel,{464,257,76,32}," 试听","sound","临时试听所选设备是否有声音",[this]{toggleAudioPreview();});
        previewBtn->setIconSize({15,15});
        previewBtn->setCheckable(true);
        previewBtn->setStyleSheet(selectionStyle(false,darkMode));
        previewWave=new SiriWave(panel,[this]{toggleAudioPreview();});
        previewWave->setGeometry(464,257,76,32);
        previewWave->setToolTip("点击停止试听");
        previewWave->setActive(false);
        previewWave->setVisible(false);
        // Clickable model status pill on the 语音识别 row — opens Engine Settings directly.
        devPillBtn=button(panel,{204,308,200,28},"","","点击切换模型档位或下载组件",[this]{openSettings();});
        devPillBtn->setCursor(Qt::PointingHandCursor);
        refreshDevHint();
        speed=combo(panel,{412,306,128,32},comboChevrons);
        speed->addItems({"快速响应","精细识别"});
        speed->setCurrentIndex(curCfg.precise?1:0);
        connect(speed,&QComboBox::currentIndexChanged,this,[this](int idx){
            auto c=currentSyncConfig();
            if(c.precise!=(idx==1)){c.precise=(idx==1);applySyncConfig(c,true);}
        });
        // Group 1: Behavior toggles
        quickFinal=button(panel,{122,355,50,32},"仅定稿","","仅看定稿（需等句末，实时首译指标不适用）",[this]{
            auto c=currentSyncConfig();
            c.finalOnly=!c.finalOnly;
            applySyncConfig(c,true);
        });
        quickFinal->setCheckable(true);
        quickTwoLine=button(panel,{175,355,40,32},"双行","","双行滚动保留上一句",[this]{
            auto c=currentSyncConfig();
            c.twoLine=!c.twoLine;
            applySyncConfig(c,true);
        });
        quickTwoLine->setCheckable(true);
        quickThrough=button(panel,{218,355,40,32},"穿透","","字幕鼠标穿透",[this]{
            styles[0].clickThrough=!styles[0].clickThrough;
            if(floating && mode==Video) floating->syncToggles();
            updateControls();save();
        });
        quickThrough->setCheckable(true);
        // Group 3: Opacity % popover button
        opacityBtn=button(panel,{378,355,64,32},QString(" %1%").arg(styles[0].opacity),"opacity","调整字幕背景透明度",[this]{
            openOpacityPopup();
        });
        opacityBtn->setIconSize({14,14});
    }else{
        webSkipLbl=label(panel,{204,257,200,32},"画面不变时跳过识别",12,"#818bab",false,Qt::AlignRight|Qt::AlignVCenter);
        themedMutedLabels.push_back(webSkipLbl);
        period=combo(panel,{412,257,128,32},comboChevrons);
        for(int ms:{350,650,1000,1500,2500}) period->addItem(QString::number(ms*.001,'g',3)+" 秒",ms);
        period->setCurrentIndex(std::clamp(prefs.value("interval",1).toInt(),0,period->count()-1));
    }
    auto adjust=[this,i](int n){auto& a=styles[i];a.px=std::clamp(a.px+n,i?12:16,i?34:46);updateControls();save();};
    minusBtns[i]=button(panel,{450,355,28,32},"","minus","减小字号",[adjust]{adjust(-2);});
    sizes[i]=label(panel,{478,355,34,32},"",14,ink,true,Qt::AlignCenter);
    themedInkLabels.push_back(sizes[i]);
    plusBtns[i]=button(panel,{512,355,28,32},"","plus","增大字号",[adjust]{adjust(2);});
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
    const QString tabActive=darkMode?
        "QPushButton{color:#d9d5ff;background:transparent;border:0;border-radius:10px;font-size:15px;font-weight:700;}":
        "QPushButton{color:#584bec;background:transparent;border:0;border-radius:10px;font-size:15px;font-weight:700;}";
    const QString tabInactive=darkMode?
        "QPushButton{color:#8f9cc0;background:transparent;border:0;border-radius:10px;font-size:15px;}QPushButton:hover{color:#cfd8f5;}":
        "QPushButton{color:#5c6784;background:transparent;border:0;border-radius:10px;font-size:15px;}QPushButton:hover{color:#3c4a70;}";
    for(int i=0;i<3;++i){
        bool active=page==i;
        pages[i]->setVisible(active);
        tabs[i]->setIcon(icon(tabIcons[i],active?(darkMode?"#a59eff":purple):(darkMode?"#8f9cc0":muted)));
        tabs[i]->setStyleSheet(active?tabActive:tabInactive);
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
        if(dualShell[i]){
            dualShell[i]->setStyleSheet(darkMode
                ?"background:#1b2240;border:1px solid #2e3761;border-radius:9px;"
                :"background:#f1f3fa;border:1px solid #e4e8f5;border-radius:9px;");
        }
        for(int j=0;j<2;++j) dual[i][j]->setStyleSheet(segHalfStyle(styles[i].dual==(j==0),darkMode));
    }
    if(quickFinal){quickFinal->setChecked(styles[0].finalOnly);quickFinal->setStyleSheet(selectionStyle(styles[0].finalOnly,darkMode));}
    if(quickTwoLine){quickTwoLine->setChecked(styles[0].twoLine);quickTwoLine->setStyleSheet(selectionStyle(styles[0].twoLine,darkMode));}
    if(quickThrough){quickThrough->setChecked(styles[0].clickThrough);quickThrough->setStyleSheet(selectionStyle(styles[0].clickThrough,darkMode));}
    if(previewBtn && !previewAudioOn) previewBtn->setStyleSheet(selectionStyle(false,darkMode));
    if(opacityBtn){
        opacityBtn->setText(QString(" %1%").arg(styles[0].opacity));
        opacityBtn->setIcon(icon("opacity",darkMode?"#b9c5e6":"#566382"));
        opacityBtn->setStyleSheet(selectionStyle(false,darkMode));
    }
    if(throughAction) throughAction->setChecked(styles[0].clickThrough);
    const auto cfg=currentSyncConfig();
    if(sourceBox){
        sourceBox->blockSignals(true);
        sourceBox->setCurrentIndex(std::max(0,sourceBox->findData(SyncConfig::sourceModeKey(cfg.sourceMode))));
        sourceBox->blockSignals(false);
    }
    if(presetBox){
        const auto p=cfg.preset();
        int idx=p==SpeedPreset::FollowFirst?0:(p==SpeedPreset::Balanced?1:(p==SpeedPreset::StableFirst?2:3));
        presetBox->blockSignals(true);
        presetBox->setCurrentIndex(idx);
        presetBox->blockSignals(false);
    }
    if(speed){
        speed->blockSignals(true);
        speed->setCurrentIndex(cfg.precise?1:0);
        speed->blockSignals(false);
    }
    if(syncBtn) syncBtn->setStyleSheet(selectionStyle(false,darkMode));
    if(openVideoBtn) openVideoBtn->setStyleSheet(selectionStyle(false,darkMode));
    if(openLiveBtn) openLiveBtn->setStyleSheet(selectionStyle(false,darkMode));
    if(auto* mb=findChild<QPushButton*>("meetingQuickBtn")){
        mb->setChecked(cfg.meetingMode);
        mb->setText(cfg.meetingMode?"会议·0缓冲":"会议开关");
        mb->setStyleSheet(selectionStyle(cfg.meetingMode,darkMode));
    }
    refreshEffectiveStatus();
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
    hint->setGeometry(25,602+delta,std::max(150,width()-320),32);
    // Keep 38px right clear zone so QSizeGrip (width-20..width-2) NEVER overlaps footer buttons.
    if(settingsLink) settingsLink->setGeometry(width()-282,604+delta,68,28);
    if(glossLink) glossLink->setGeometry(width()-208,604+delta,68,28);
    if(captureLink) captureLink->setGeometry(width()-134,604+delta,96,28);
    keyHint->move(469+dx,14);
    if(panelGrip) panelGrip->move(width()-20,height()-20);
    for(auto b:findChildren<QPushButton*>(QString(),Qt::FindDirectChildrenOnly)){
        if(b->y()!=17)continue;
        if(!b->property("headerX").isValid())b->setProperty("headerX",b->x());
        b->move(b->property("headerX").toInt()+dx,17);
    }
    if(verBadge) verBadge->setVisible(width()>=490);
    if(brandSub) brandSub->setVisible(width()>=435);
    const bool compactNoCard=(mode!=Text && height()<644);
    bodyScroll->setGeometry(25,125,width()-50,std::max(30,403+delta));
    body->resize(bodyW,mode==Text?std::max(260,403+bodyDelta):(compactNoCard?228:std::max(403,403+bodyDelta)));
    const bool wideText=(width()>=880);
    for(int i=0;i<3;++i){
        int tabStep=(width()-53)/3;
        tabs[i]->setGeometry(29+tabStep*i,77,tabStep-5,43);
        const int pageDelta=(i==2)?bodyDelta:std::max(0,bodyDelta);
        const bool collapseGap=(i!=2 && height()<644);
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
                base.translate(0,collapseGap?-178:pageDelta);
                if(base.x()>=120)base.translate(wExtra,0);
            }else if(base.y()<=40 && base.x()>=450){
                base.translate(wExtra,0);
            }else if(base.y()<=40 && base.x()>=160){
                if(wExtra<0 && child==syncBtn) base.translate(wExtra,0);
                else if(wExtra<0 && child==presetBox){ base.setWidth(std::max(84,base.width()+wExtra/2)); }
                else if(wExtra<0 && child==sourceBox){ base.setWidth(std::max(76,base.width()+wExtra/2)); }
            }else if(base.y()>45){
                if(collapseGap && base.y()<225){ child->setVisible(false); continue; }
                if(collapseGap) base.translate(0,-178);
                if(base.y()>=47 && base.x()>=260 && wExtra>0) base.translate(wExtra,0);
                else if(!collapseGap && base.y()<225 && wExtra>0) base.translate(wExtra/2,0);
            }
            if(child==previewWave) child->setVisible(mode==0 && previewAudioOn);
            else if(child==previewBtn) child->setVisible(mode==0 && !previewAudioOn);
            else if(child==authFallbackBtn){
                const bool needAuth=launchedByExtension.load() && !extAudioAuthorized.load() && currentSyncConfig().sourceMode==SourceMode::Auto;
                child->setVisible(mode==0 && needAuth);
            }else{
                child->setVisible(mode==i);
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
    prefs.setValue("video/idleWidth",std::clamp(styles[0].idleWidth,80,220));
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
    prefs.setValue("window/darkMode",darkMode);
    SyncConfig persisted=currentSyncConfig();
    persisted.bilingual=styles[0].dual;
    persisted.finalOnly=styles[0].finalOnly;
    persisted.twoLine=styles[0].twoLine;
    persisted.offsetMs=styles[0].offsetMs;
    persisted.previousHoldMs=styles[0].previousHoldMs;
    persisted.precise=(speed->currentIndex()==1);
    saveSyncConfig(prefs,persisted);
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
    prefs.setValue("interval",period->currentIndex());
    prefs.sync();
}
void Panel::paintEvent(QPaintEvent*){
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
    QLinearGradient bg(0,0,width(),height());
    if(darkMode){
        bg.setColorAt(0,QColor("#0f1326"));bg.setColorAt(.5,QColor("#141932"));bg.setColorAt(1,QColor("#0f152a"));
        p.setBrush(bg);p.setPen(QColor("#2c355b"));
    }else{
        bg.setColorAt(0,QColor("#f1f2fd"));bg.setColorAt(.46,QColor("#f9faff"));bg.setColorAt(1,QColor("#f4f6ff"));
        p.setBrush(bg);p.setPen(QColor("#d5dcf2"));
    }
    p.drawRoundedRect(QRectF(.5,.5,width()-1,height()-1),22,22);
    p.setPen(darkMode?QColor("#2d365a"):QColor("#d1d7eb"));
    p.drawLine(width()-101,27,width()-101,41);
    p.setPen(Qt::NoPen);
    p.setBrush(darkMode?QColor("#1b213d"):QColor("#ebeef7"));
    p.drawRoundedRect(25,73,width()-50,51,14,14);
    // Smooth 200ms OutCubic sliding active tab pill.
    const int tabStep=(width()-53)/3;
    const int pillX=29+int(tabSlide*tabStep);
    p.setBrush(darkMode?QColor("#283056"):Qt::white);
    p.setPen(darkMode?QColor("#3c4678"):QColor("#dce1f8"));
    p.drawRoundedRect(pillX,77,tabStep-5,43,10,10);
    // Soft ambient purple glow beneath primary CTA button.
    if(run && run->isVisible()){
        const QRect rg=run->geometry();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(89,77,241,darkMode?62:38));
        p.drawRoundedRect(rg.adjusted(10,8,-10,6),14,14);
    }
    if(mode==Text || width()<608 || height()<500)return;
    const int cardW=width()-50;
    const int wOff=(width()-608)/2;
    p.setBrush(darkMode?QColor("#181e38"):Qt::white);
    p.setPen(darkMode?QColor("#2b3459"):QColor("#dfe4f3"));
    p.drawRoundedRect(25,369+height()-644,cardW,157,15,15);
    p.setPen(darkMode?QColor("#252d4f"):QColor("#edeff7"));
    for(int y:{422,471}) p.drawLine(42,y+height()-644,width()-41,y+height()-644);
    // Vertical hairline dividers separating the 3 groups on the 字幕样式 row.
    if(mode==Video){
        const int dy=471+height()-644+15;
        const int dx=width()-608;
        p.setPen(darkMode?QColor("#2e3760"):QColor("#e3e7f3"));
        p.drawLine(25+262+dx,dy,25+262+dx,dy+20);
        p.drawLine(25+373+dx,dy,25+373+dx,dy+20);
    }
    if(height()<644)return;
    if(mode==Web){
        p.setBrush(darkMode?QColor("#181e38"):Qt::white);
        p.setPen(darkMode?QColor("#2b3459"):QColor("#dfe4f3"));
        p.drawRoundedRect(25+wOff,173,558,183,15,15);
        p.setPen(QPen(QColor("#8d87ff"),1.7,Qt::DashLine));
        p.setBrush(darkMode?QColor("#202749"):QColor("#f7f7ff"));
        p.drawRoundedRect(48+wOff,246,232,92,10,10);
        p.setPen(darkMode?QPen(QColor("#3c4878"),1.2):Qt::NoPen);
        p.setBrush(darkMode?QColor("#0e1326"):QColor("#1a213b"));
        p.drawRoundedRect(327+wOff,246,234,93,10,10);
        return;
    }
    QPainterPath path;path.addRoundedRect(25+wOff,173,558,183,15,15);p.setClipPath(path);
    p.drawPixmap(QRect(25+wOff,173,558,183),lake);
    // Subtle inner rim on preview card for crisp glass framing.
    p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(255,255,255,darkMode?42:55),1));
    p.drawRoundedRect(QRectF(25.5+wOff,173.5,557,182),15,15);

    auto style=styles[0];
    const bool extOn=webCueActive.load(std::memory_order_relaxed);
    // Top-left frosted glass status pill.
    const QString leftTxt=extOn?"● 扩展同频在线":"实时联动预览";
    const int lw=extOn?112:102;
    p.setPen(QPen(QColor(255,255,255,58),1));
    p.setBrush(QColor(15,20,44,120));
    p.drawRoundedRect(39+wOff,186,lw,24,12,12);
    p.setPen(extOn?QColor("#6ee7b7"):QColor("#f3f5ff"));
    auto f=font();f.setPixelSize(11);f.setBold(extOn);p.setFont(f);
    p.drawText(QRect(39+wOff,186,lw,24),Qt::AlignCenter,leftTxt);

    // Top-right frosted glass mode pill (blends naturally into dusk sky).
    QStringList tags;
    tags<<(style.twoLine?"双行":"单行");
    tags<<(style.finalOnly?"仅定稿":"实时同传");
    if(style.clickThrough) tags<<"穿透中";
    const QString tagText=tags.join(" · ");
    f.setBold(false);p.setFont(f);
    const int tw=p.fontMetrics().horizontalAdvance(tagText)+28;
    const int tx=569+wOff-tw;
    p.setBrush(QColor(15,20,44,112));
    p.setPen(QPen(QColor(255,255,255,66),1));
    p.drawRoundedRect(tx,186,tw,24,12,12);
    p.setPen(Qt::NoPen);
    p.setBrush(style.clickThrough?QColor("#f59e0b"):QColor("#2dd4bf"));
    p.drawEllipse(QPointF(tx+11,198),3,3);
    p.setPen(QColor("#f4f8ff"));
    p.drawText(QRect(tx+16,186,tw-22,24),Qt::AlignCenter,tagText);

    // Interactive glass subtitle preview card reflecting dual / twoLine / finalOnly / opacity / size.
    auto px=std::clamp(int(style.px*.75),14,30);
    const int prevBlock=style.twoLine?24:0;
    const int enBlock=style.dual?22:0;
    int w=std::max(312,px*13+46),h=prevBlock+px+24+enBlock;
    const int cardX=304+wOff-w/2;
    const int cardTop=343-h;
    p.setPen(Qt::NoPen);p.setBrush(QColor(13,17,38,style.opacity*255/100));
    p.drawRoundedRect(cardX,cardTop,w,h,13,13);
    p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(255,255,255,58),1));
    p.drawRoundedRect(QRectF(cardX+.5,cardTop+.5,w-1,h-1),13,13);
    // Tiny top drag-handle indicator matching real floating bar.
    p.setPen(Qt::NoPen);p.setBrush(QColor(255,255,255,95));
    p.drawRoundedRect(304+wOff-16,cardTop+4,32,3,1.5,1.5);
    int y=cardTop+12;
    if(style.twoLine){
        f.setBold(false);f.setPixelSize(11);p.setFont(f);
        p.setPen(QColor("#b6c2dc"));
        p.drawText(QRect(40+wOff,y,528,16),Qt::AlignCenter,"风穿过松林，湖面泛起微光。");
        p.setPen(QColor(255,255,255,56));
        p.drawLine(cardX+20,y+19,cardX+w-20,y+19);
        y+=24;
    }
    p.setPen(style.finalOnly?QColor("#f8f9ff"):QColor("#dbe8ff"));
    f.setPixelSize(px);f.setBold(true);p.setFont(f);
    p.drawText(QRect(40+wOff,y-2,528,px+8),Qt::AlignCenter,
               style.finalOnly?"夜幕降临，湖面渐渐平静。":"● 夜幕降临，湖面渐渐…");
    y+=px+8;
    if(style.dual){
        f.setBold(false);f.setPixelSize(12);p.setFont(f);p.setPen(QColor("#e1e7f8"));
        p.drawText(QRect(40+wOff,y,528,18),Qt::AlignCenter,"As night falls, the lake grows still.");
    }
}
void Panel::mousePressEvent(QMouseEvent* e){
    if(e->button()==Qt::LeftButton && e->pos().y()<72){
        if(windowHandle()) windowHandle()->startSystemMove();
        return;
    }
    const int wOff=(width()-608)/2;
    if(e->button()==Qt::LeftButton && mode==Video && height()>=644 && QRect(25+wOff,173,558,183).contains(e->pos())){
        styles[0].twoLine=!styles[0].twoLine;
        if(floating && mode==Video) floating->syncToggles();
        updateControls();save();
        if(hint) hint->setText(styles[0].twoLine?"已切换为双行滚动预览":"已切换为单行简洁预览");
    }
}
void Panel::wheelEvent(QWheelEvent* e){
    const int wOff=(width()-608)/2;
    if(mode==Video && height()>=644 && QRect(25+wOff,173,558,183).contains(e->position().toPoint())){
        const int delta=e->angleDelta().y()>0?2:-2;
        styles[0].px=std::clamp(styles[0].px+delta,16,46);
        updateControls();save();
        e->accept();
        return;
    }
    QWidget::wheelEvent(e);
}
}
