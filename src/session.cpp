#include "panel.h"
#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QClipboard>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QKeySequenceEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QRegularExpression>
#include <QSlider>
#include <QStyle>
#include <QTextStream>
#include <QStandardPaths>
#include <QDir>
#include <QPainter>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QKeyEvent>
#include <QWindow>
#include <QCloseEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QCheckBox>
#include <QDesktopServices>
#include <QUrl>
#include <QMessageBox>
#include <QElapsedTimer>
#include <QTextCursor>
#include <QDateTime>
#include <windows.h>

namespace yiban {
namespace {
QString srtTime(qint64 ms){
    if(ms<0) ms=0;
    qint64 h=ms/3600000; ms%=3600000;
    qint64 m=ms/60000; ms%=60000;
    qint64 s=ms/1000; ms%=1000;
    return QString("%1:%2:%3,%4")
        .arg(h,2,10,QChar('0')).arg(m,2,10,QChar('0'))
        .arg(s,2,10,QChar('0')).arg(ms,3,10,QChar('0'));
}
QString shortTime(qint64 ms){
    if(ms<0) ms=0;
    qint64 totalSec=ms/1000;
    return QString("%1:%2").arg(totalSec/60,2,10,QChar('0')).arg(totalSec%60,2,10,QChar('0'));
}
QString windowExeName(HWND hwnd){
    if(!hwnd) return {};
    DWORD pid=0;
    GetWindowThreadProcessId(hwnd,&pid);
    if(!pid) return {};
    HANDLE proc=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!proc) return {};
    wchar_t buf[MAX_PATH]{};
    DWORD len=MAX_PATH;
    QString out;
    if(QueryFullProcessImageNameW(proc,0,buf,&len)){
        QFileInfo fi(QString::fromWCharArray(buf,int(len)));
        out=fi.baseName();
    }
    CloseHandle(proc);
    return out;
}
Pairs toPairs(const std::vector<HistoryItem>& items){
    Pairs p;p.reserve(items.size());
    for(const auto& it:items) p.push_back({it.en,it.zh});
    return p;
}
class HistoryWindow:public QWidget {
    bool* darkPtr=nullptr;
public:
    explicit HistoryWindow(bool* dark=nullptr):QWidget(nullptr,Qt::Window|Qt::FramelessWindowHint|Qt::WindowMinimizeButtonHint),darkPtr(dark){
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle("译伴 · 本次记录");
        setMinimumSize(460,420);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool dk=darkPtr && *darkPtr;
        QLinearGradient bg(0,0,width(),height());
        if(dk){
            bg.setColorAt(0,QColor("#11162b"));
            bg.setColorAt(1,QColor("#161d37"));
            p.setBrush(bg);
            p.setPen(QColor("#2c355b"));
        }else{
            bg.setColorAt(0,QColor("#f3f4fe"));
            bg.setColorAt(1,QColor("#f8f9ff"));
            p.setBrush(bg);
            p.setPen(QColor("#d5dcf2"));
        }
        p.drawRoundedRect(QRectF(.5,.5,width()-1,height()-1),18,18);
    }
    void mousePressEvent(QMouseEvent* e) override {
        if(e->button()==Qt::LeftButton && e->pos().y()<48 && windowHandle())
            windowHandle()->startSystemMove();
    }
};
QString formatModelDisplay(const QString& pathOrName){
    // Use completeBaseName() so "qwen2.5-3b-..." is NOT truncated at the first dot!
    const QString stem=QFileInfo(pathOrName).completeBaseName();
    if(stem.isEmpty()) return {};
    static const QRegularExpression qwenRe(R"(qwen(\d+(?:\.\d+)?)[-_\s]*(\d+(?:\.\d+)?b))",QRegularExpression::CaseInsensitiveOption);
    auto m=qwenRe.match(stem);
    if(m.hasMatch()){
        return QString("Qwen%1 %2").arg(m.captured(1),m.captured(2).toUpper());
    }
    return stem.left(18);
}
QString themedComboCss(bool dark){
    if(dark){
        return "QComboBox{background:#222949;color:#e6ecff;border:1px solid #303963;border-radius:8px;padding:4px 26px 4px 10px;font-size:13px;}QComboBox:hover{background:#283157;border-color:#424e82;}QComboBox::drop-down{border:none;width:24px;}QComboBox::down-arrow{width:0;height:0;}QAbstractItemView{selection-background-color:#5f55ea;selection-color:white;background:#1c223f;color:#e6ecff;border:1px solid #343f6e;}";
    }
    return "QComboBox{background:#f3f5fa;color:#30426a;border:1px solid #e6eaf5;border-radius:8px;padding:4px 26px 4px 10px;font-size:13px;}QComboBox:hover{background:#eceefa;border-color:#d8def0;}QComboBox::drop-down{border:none;width:24px;}QComboBox::down-arrow{width:0;height:0;}QAbstractItemView{selection-background-color:#5a51e1;selection-color:white;background:white;color:#243054;}";
}
QString themedGhostCss(bool dark,const QString& accent){
    return QString("QPushButton{background:transparent;color:%1;font-size:12px;font-weight:600;border:1px solid transparent;border-radius:7px;padding:0 6px;}QPushButton:hover{background:%2;border-color:%3;}")
        .arg(accent,dark?"#242c4d":"#eceffa",dark?"#384270":"#dce1f2");
}
QString themedIconBtnCss(bool dark){
    return QString("QPushButton{background:transparent;border:none;border-radius:7px;color:%1;font-size:13px;font-weight:600;}QPushButton:hover{background:%2;}QPushButton:pressed{background:%3;}")
        .arg(dark?"#dce4ff":"#56658a",dark?"#283157":"#e7eafd",dark?"#353f6e":"#dedefb");
}
}
void Panel::updateCharCount(){
    if(!charBadge || !source) return;
    const auto n=source->toPlainText().trimmed().size();
    charBadge->setText(QString("%1 / 24,000 字符").arg(n));
    QString color=n>24000?"#ef4444":(n>20000?"#f59e0b":(darkMode?"#8d9bbf":"#697695"));
    charBadge->setStyleSheet(QString("background:transparent;color:%1;font-size:12px;font-weight:%2;").arg(color).arg(n>20000?700:400));
}
QString Panel::dialogStyleSheet() const {
    if(darkMode){
        return "QDialog{background:#12172c;color:#e6ecff;}QLabel{color:#dce4ff;}QComboBox,QLineEdit,QKeySequenceEdit,QPlainTextEdit{background:#1b2240;color:#eef2ff;border:1px solid #303963;border-radius:8px;padding:6px 9px;font-size:13px;}QCheckBox{font-size:12.5px;color:#dce4ff;}QPushButton{background:#6558f5;color:white;border:0;border-radius:8px;padding:7px 14px;font-size:13px;font-weight:600;}QPushButton#sec,QPushButton#cancel{background:#252d50;color:#d0daf5;}QProgressBar{border:1px solid #303963;border-radius:6px;background:#181f3a;color:#eef2ff;text-align:center;height:18px;}QProgressBar::chunk{background:#6e62ff;border-radius:5px;}";
    }
    return "QDialog{background:#f5f6fe;color:#1d2a49;}QComboBox,QLineEdit,QKeySequenceEdit,QPlainTextEdit{background:white;border:1px solid #d7ddf0;border-radius:8px;padding:6px 9px;font-size:13px;}QCheckBox{font-size:12.5px;color:#1d2a49;}QPushButton{background:#594df1;color:white;border:0;border-radius:8px;padding:7px 14px;font-size:13px;font-weight:600;}QPushButton#sec,QPushButton#cancel{background:#e7eaf7;color:#39486b;}QProgressBar{border:1px solid #d5dcf2;border-radius:6px;background:white;text-align:center;height:18px;}QProgressBar::chunk{background:#594df1;border-radius:5px;}";
}
void Panel::openOpacityPopup(){
    if(!opacityBtn) return;
    auto* pop=new QWidget(nullptr,Qt::Popup|Qt::FramelessWindowHint);
    pop->setAttribute(Qt::WA_DeleteOnClose);
    pop->setFixedSize(216,66);
    pop->setStyleSheet(darkMode
        ?"QWidget{background:#1b2240;border:1px solid #394473;border-radius:12px;color:#e6ecff;}"
        :"QWidget{background:#ffffff;border:1px solid #d6dcef;border-radius:12px;color:#192847;}");
    auto* lay=new QVBoxLayout(pop);
    lay->setContentsMargins(12,8,12,8);
    lay->setSpacing(4);
    auto* top=new QHBoxLayout;
    auto* ttl=new QLabel("字幕背景不透明度");
    ttl->setStyleSheet("border:0;background:transparent;font-size:11.5px;font-weight:600;");
    auto* val=new QLabel(QString("%1%").arg(styles[0].opacity));
    val->setStyleSheet(QString("border:0;background:transparent;font-size:12px;font-weight:700;color:%1;").arg(darkMode?"#a8a0ff":"#594df1"));
    top->addWidget(ttl);top->addStretch();top->addWidget(val);
    auto* slider=new QSlider(Qt::Horizontal);
    slider->setRange(45,100);
    slider->setValue(styles[0].opacity);
    slider->setStyleSheet(QString("QSlider::groove:horizontal{height:5px;border-radius:3px;background:%1;}QSlider::sub-page:horizontal{background:%2;border-radius:3px;}QSlider::handle:horizontal{width:14px;height:14px;margin:-5px 0;border-radius:7px;background:white;border:2px solid %2;}")
        .arg(darkMode?"#2d365c":"#e5e9f6",darkMode?"#8b80ff":"#594df1"));
    connect(slider,&QSlider::valueChanged,pop,[this,val](int v){
        styles[0].opacity=v;
        val->setText(QString("%1%").arg(v));
        updateControls();
        save();
    });
    lay->addLayout(top);
    lay->addWidget(slider);
    const QPoint anchor=opacityBtn->mapToGlobal(QPoint(opacityBtn->width()/2-pop->width()/2,-pop->height()-8));
    pop->move(anchor);
    pop->show();
}
void Panel::applyTheme(){
    const QString inkCol=darkMode?"#edf1ff":"#192847";
    const QString mutedCol=darkMode?"#93a1c4":"#697695";
    const QString iconCol=darkMode?"#c2cdec":"#56658a";
    const QString tabActive=darkMode?
        "QPushButton{color:#dad5ff;background:transparent;border:0;border-radius:10px;font-size:15px;font-weight:700;}":
        "QPushButton{color:#584bec;background:transparent;border:0;border-radius:10px;font-size:15px;font-weight:700;}";
    const QString tabInactive=darkMode?
        "QPushButton{color:#8e9cbe;background:transparent;border:0;border-radius:10px;font-size:15px;}QPushButton:hover{color:#d3dcf6;}":
        "QPushButton{color:#5c6784;background:transparent;border:0;border-radius:10px;font-size:15px;}QPushButton:hover{color:#3c4a70;}";
    const QStringList tabIcons={"video","area","text"};
    for(int i=0;i<3;++i){
        if(!tabs[i]) continue;
        bool active=(mode==i);
        tabs[i]->setIcon(icon(tabIcons[i],active?(darkMode?"#aca5ff":"#594df1"):(darkMode?"#8e9cbe":"#697695")));
        tabs[i]->setStyleSheet(active?tabActive:tabInactive);
    }
    if(brandTitle) brandTitle->setStyleSheet(QString("background:transparent;color:%1;font-size:22px;font-weight:700;").arg(inkCol));
    if(brandSub) brandSub->setStyleSheet(QString("background:transparent;color:%1;font-size:12.5px;").arg(mutedCol));
    if(verBadge) verBadge->setStyleSheet(QString("background:%1;color:%2;border:1px solid %3;border-radius:7px;font-size:11px;font-weight:700;")
        .arg(darkMode?"#292652":"#eeecff",darkMode?"#b8b0ff":"#594df1",darkMode?"#463f8c":"#dad6fc"));
    if(themeBtn){
        themeBtn->setIcon(icon(darkMode?"sun":"moon",darkMode?"#fbbf24":"#56658a"));
        themeBtn->setToolTip(darkMode?"切换到浅色主题":"切换到深色主题");
        themeBtn->setStyleSheet(themedIconBtnCss(darkMode));
    }
    if(gearBtn){gearBtn->setIcon(icon("settings",iconCol));gearBtn->setStyleSheet(themedIconBtnCss(darkMode));}
    if(histBtn){histBtn->setIcon(icon("history",iconCol));histBtn->setStyleSheet(themedIconBtnCss(darkMode));}
    if(helpBtn){helpBtn->setIcon(icon("help",iconCol));helpBtn->setStyleSheet(themedIconBtnCss(darkMode));}
    if(minBtnTop){minBtnTop->setIcon(icon("min",iconCol));minBtnTop->setStyleSheet(themedIconBtnCss(darkMode));}
    if(closeBtnTop){closeBtnTop->setIcon(icon("close",iconCol));closeBtnTop->setStyleSheet(themedIconBtnCss(darkMode));}
    for(auto* l:themedInkLabels) if(l) l->setStyleSheet(QString("background:transparent;color:%1;font-size:%2px;font-weight:700;").arg(inkCol).arg((l==sizes[0]||l==sizes[1])?14:(l==webPreviewTitle?17:13.5)));
    for(auto* l:themedMutedLabels) if(l) l->setStyleSheet(QString("background:transparent;color:%1;font-size:%2px;").arg(mutedCol).arg(l==hint?12:12.5));
    if(webPreviewSrc) webPreviewSrc->setStyleSheet(QString("background:transparent;color:%1;font-size:16px;").arg(darkMode?"#cbd5f2":"#415477"));
    for(const auto& [lbl,name]:themedIcons)
        if(lbl) lbl->setPixmap(icon(name,darkMode?"#8e9cbe":"#697695").pixmap(lbl->size(),lbl->devicePixelRatioF()));
    for(auto* ch:comboChevrons)
        if(ch) ch->setPixmap(icon("down",darkMode?"#98a6cb":"#697695").pixmap(QSize(14,14),ch->devicePixelRatioF()));
    const QString cCss=themedComboCss(darkMode);
    if(device) device->setStyleSheet(cCss);
    if(speed) speed->setStyleSheet(cCss);
    if(period) period->setStyleSheet(cCss);
    const QString eCss=darkMode
        ?"QPlainTextEdit{background:#141a32;border:1px solid #2d365c;border-radius:12px;padding:9px;font-size:15px;color:#edf1ff;selection-background-color:#5e55ea;}QPlainTextEdit:focus{border:1px solid #8884fb;}"
        :"QPlainTextEdit{background:white;border:1px solid #dfe4f4;border-radius:12px;padding:9px;font-size:15px;color:#182747;selection-background-color:#5e55ea;}QPlainTextEdit:focus{border:1px solid #8884fb;}";
    if(source) source->setStyleSheet(eCss);
    if(target) target->setStyleSheet(eCss);
    for(auto* b:{importBtn,clearTxtBtn,pasteTxtBtn,copyTxtBtn}) if(b) b->setStyleSheet(themedIconBtnCss(darkMode));
    if(importBtn) importBtn->setIcon(icon("upload",iconCol));
    if(clearTxtBtn) clearTxtBtn->setIcon(icon("trash",iconCol));
    if(pasteTxtBtn) pasteTxtBtn->setIcon(icon("paste",iconCol));
    if(copyTxtBtn) copyTxtBtn->setIcon(icon("copy",iconCol));
    for(int i=0;i<2;++i){
        if(minusBtns[i]){minusBtns[i]->setIcon(icon("minus",iconCol));minusBtns[i]->setStyleSheet(themedIconBtnCss(darkMode));}
        if(plusBtns[i]){plusBtns[i]->setIcon(icon("plus",iconCol));plusBtns[i]->setStyleSheet(themedIconBtnCss(darkMode));}
    }
    if(previewBtn) previewBtn->setIcon(icon("sound",darkMode?"#cbd6f5":"#566382"));
    // Uniform ghost pill footer buttons (no mismatched boxes, clean spacing before QSizeGrip).
    if(settingsLink) settingsLink->setStyleSheet(themedGhostCss(darkMode,darkMode?"#5eead4":"#0f766e"));
    if(glossLink) glossLink->setStyleSheet(themedGhostCss(darkMode,darkMode?"#b2aaff":"#5446e5"));
    if(captureLink) captureLink->setStyleSheet(themedGhostCss(darkMode,darkMode?"#9fb0d6":"#5f6d8e"));
    if(records){
        records->setStyleSheet(darkMode
            ?"QTextBrowser{background:#161c36;color:#edf1ff;border:1px solid #2b3459;border-radius:12px;padding:10px;}QPushButton{background:#252c52;color:#c7c1ff;font-size:12px;border:0;border-radius:8px;padding:5px 10px;font-weight:600;}QPushButton:hover{background:#323b6b;}QLineEdit{background:#1b2240;color:#eef2ff;border:1px solid #303963;border-radius:9px;padding:6px 10px;font-size:13px;}"
            :"QTextBrowser{background:white;border:1px solid #e1e5f4;border-radius:12px;padding:10px;}QPushButton{background:#ebeaff;color:#5449c8;font-size:12px;border:0;border-radius:8px;padding:5px 10px;font-weight:600;}QPushButton:hover{background:#dadaff;}QLineEdit{background:white;border:1px solid #d7ddf0;border-radius:9px;padding:6px 10px;font-size:13px;}");
        records->update();
        if(log) renderHistory();
    }
    updateCharCount();
    updateControls();
    refreshDevHint();
    update();
}
void Panel::importTextFile(QString path){
    if(path.isEmpty()){
        path=QFileDialog::getOpenFileName(this,"导入文本或字幕文件",QString(),
            "文本与字幕 (*.txt *.md *.srt);;所有文件 (*.*)");
    }
    if(path.isEmpty()) return;
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly|QIODevice::Text)){
        hint->setText("无法读取所选文件");return;
    }
    QTextStream in(&f);
    in.setEncoding(QStringConverter::Utf8);
    QString text=in.readAll();
    if(path.endsWith(".srt",Qt::CaseInsensitive)){
        // Strip sequence numbers and SRT timecodes cleanly so only spoken lines are translated.
        QStringList kept;
        static const QRegularExpression tc(R"(^\d{2}:\d{2}:\d{2},\d{3}\s*-->\s*\d{2}:\d{2}:\d{2},\d{3})");
        static const QRegularExpression seq(R"(^\d+$)");
        for(const auto& line:text.split('\n')){
            auto t=line.trimmed();
            if(t.isEmpty() || seq.match(t).hasMatch() || tc.match(t).hasMatch()) continue;
            kept<<t;
        }
        text=kept.join('\n');
    }
    if(text.size()>24000) text=text.left(24000);
    switchTo(Text);
    source->setPlainText(text);
    hint->setText("已导入 "+QFileInfo(path).fileName());
}
void Panel::registerHotkeys(bool notifyConflicts){
    for(int k=0;k<4;++k){
        if(hotkeys[k]){
            UnregisterHotKey(reinterpret_cast<HWND>(winId()),430+k);
            hotkeys[k]=false;
        }
        unsigned mods=0,vk=0;
        if(!hotkeySeqs[k].isEmpty() && parseHotkey(hotkeySeqs[k],mods,vk))
            hotkeys[k]=RegisterHotKey(reinterpret_cast<HWND>(winId()),430+k,mods,vk);
    }
    const QString labels[3]={"视频翻译    ","框选网页    ","暂停 / 继续    "};
    for(int k=0;k<3;++k){
        if(hotkeyMenuActs[k])
            hotkeyMenuActs[k]->setText(labels[k]+formatHotkeyDisplay(hotkeySeqs[k]));
    }
    if(keyHint && mode!=Text){
        keyHint->setVisible(hotkeys[mode]);
        keyHint->setText(formatHotkeyDisplay(hotkeySeqs[mode]));
    }
    if(notifyConflicts){
        QStringList bad;
        for(int k=0;k<4;++k) if(!hotkeySeqs[k].isEmpty() && !hotkeys[k]) bad<<formatHotkeyDisplay(hotkeySeqs[k]);
        if(!bad.isEmpty())
            tray.showMessage("部分快捷键已被占用",bad.join("、")+"，可更换组合键。");
    }
}
void Panel::refreshDevHint(){
    if(!devPillBtn) return;
    const auto threads=std::max(1u,std::thread::hardware_concurrency());
    const bool gpuOk=Engine::cudaReady();
    const auto accel=accelMode.load(std::memory_order_relaxed);
    const auto tk=translatorKind.load(std::memory_order_relaxed);
    const bool llmReady=localLlm.isReady();
    const bool llmRun=localLlm.isRunning();
    QString txt,dot="#64748b",fg=darkMode?"#cbd5f2":"#475569",bg=darkMode?"#222949":"#f1f5f9",bd=darkMode?"#323c66":"#e2e8f0";
    const QString prettyModel=formatModelDisplay(LocalLlmServer::findModel(preferredLlmModel));
    if(tk==TranslatorKind::LocalLlm){
        const QString mLabel=prettyModel.isEmpty()?QString("本地大模型"):prettyModel;
        const QString prefix=(gpuOk && accel==AccelMode::Auto)?"GPU · ":"CPU · ";
        if(llmReady){
            txt=prefix+mLabel;
            dot="#10b981";
            fg=darkMode?"#6ee7b7":"#047857";
            bg=darkMode?"#112c2b":"#ecfdf5";
            bd=darkMode?"#1e5652":"#bbf7d0";
        }else if(llmRun){
            txt="加载中 · "+mLabel;
            dot="#f59e0b";
            fg=darkMode?"#fcd34d":"#b45309";
            bg=darkMode?"#2e2413":"#fffbeb";
            bd=darkMode?"#5f4419":"#fde68a";
        }else{
            txt=prefix+"未启动";
        }
    }else if(tk==TranslatorKind::CustomApi){
        txt=(gpuOk && accel==AccelMode::Auto)?"GPU · 自定义 API":"CPU · 自定义 API";
        dot="#6366f1";
        fg=darkMode?"#c7d2fe":"#4338ca";
        bg=darkMode?"#1f234d":"#eef2ff";
        bd=darkMode?"#39407c":"#c7d2fe";
    }else{
        txt=(gpuOk && accel==AccelMode::Auto)?"GPU · 轻量 Argos":QString("CPU %1T · Argos").arg(threads);
        dot="#14b8a6";
        fg=darkMode?"#5eead4":"#0f766e";
        bg=darkMode?"#112a2c":"#f0fdfa";
        bd=darkMode?"#1f4d52":"#99f6e4";
    }
    devPillBtn->setText(QString("● %1").arg(txt));
    devPillBtn->setToolTip(llmReady?"本地大模型已就绪 · 点击切换模型档位或下载组件":"点击打开引擎设置、切换模型档位或下载组件");
    devPillBtn->setStyleSheet(QString("QPushButton{background:%1;color:%2;border:1px solid %3;border-radius:14px;font-size:11.5px;font-weight:700;padding:0 10px;}QPushButton:hover{border-color:%4;}")
        .arg(bg,fg,bd,dot));
}
void Panel::syncLocalLlm(bool forceRestart){
    localLlm.setPreferredModel(preferredLlmModel);
    if(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm && LocalLlmServer::available()){
        if(forceRestart || !localLlm.isRunning()) localLlm.start(18433);
    }else{
        localLlm.stop();
    }
    refreshDevHint();
}
OnlineConfig Panel::activeTranslatorConfig() const {
    const auto tk=translatorKind.load(std::memory_order_relaxed);
    if(tk==TranslatorKind::LocalLlm && localLlm.isRunning()){
        OnlineConfig c;
        c.enabled=true;
        c.baseUrl=localLlm.endpointUrl();
        c.apiKey.clear();
        c.model=localLlm.modelName();
        return c;
    }
    std::lock_guard g(cfgLock);
    if(tk==TranslatorKind::CustomApi && onlineCfg.enabled) return onlineCfg;
    return {};
}
void Panel::setupBridge(){
    bridge.setHandlers(
        [this](const WebCue& cue){
            if(closing || engineMode.load(std::memory_order_relaxed)==EngineMode::AudioOnly) return;
            webCueActive.store(true,std::memory_order_relaxed);
            webCueAtMs.store(QDateTime::currentMSecsSinceEpoch(),std::memory_order_relaxed);
            if(mode==Video){
                if(!live){
                    live=true;paused=false;
                    if(!sessionClock.isValid()) sessionClock.start();
                    hide();
                    if(!floating){
                        floating=new Float(false,styles[Video],{
                            [this]{pause();},[this]{stop();},[this]{selectArea();},[this]{showHistory();},[this]{save();updateControls();},
                            [this]{openGlossary();},
                            [this]{previous=QImage();snapshot();}
                        });
                        floating->place(QRect());
                    }
                }
                if(floating && !paused){
                    floating->contentSynced(cue.en,cue.zh,cue.prevZh,"● 同频");
                    if(!cue.en.isEmpty() && cue.en!=lastWebCueEn){
                        lastWebCueEn=cue.en;
                        remember({{cue.en,cue.zh}},"video",true);
                    }
                }
            }
        },
        [this]{
            webCueActive.store(false,std::memory_order_relaxed);
            webCueAtMs.store(0,std::memory_order_relaxed);
            lastWebCueEn.clear();
        },
        [this](QStringList lines,std::function<void(QStringList)> reply){
            // Dedicated bridgeJobs worker prevents contention with live audio/OCR and is never cleared by jobs.cancel().
            struct ReplyGuard {
                Panel* owner=nullptr;
                std::function<void(QStringList)> fn;
                bool sent=false;
                ~ReplyGuard(){
                    if(!sent && owner && fn){
                        auto f=std::move(fn);
                        QMetaObject::invokeMethod(owner,[f=std::move(f)]{f({});},Qt::QueuedConnection);
                    }
                }
            };
            auto guard=std::make_shared<ReplyGuard>();
            guard->owner=this;
            guard->fn=std::move(reply);
            const int token=bridgeJobs.current();
            auto tcfg=activeTranslatorConfig();
            const bool isLocalLlm=(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm);
            bridgeJobs.push(token,Jobs::Control,[lines=std::move(lines),guard,tcfg,isLocalLlm,this](Jobs::Context& ctx){
                QStringList out;out.reserve(int(lines.size()));
                bool useLlm=tcfg.enabled;
                if(useLlm && isLocalLlm && !localLlm.isReady()) useLlm=false;
                if(useLlm){
                    const auto terms=Engine::matchingTerms(lines.join(' '));
                    QStringList batchOut=translateOnlineBatch(tcfg,lines,true,18000,terms);
                    if(batchOut.size()==lines.size()){
                        out=std::move(batchOut);
                    }else{
                        // If local llama-server died mid-call, trip circuit breaker immediately instead of stalling per line.
                        if(isLocalLlm && !localLlm.probeReady()){
                            localLlm.markFailed();
                            useLlm=false;
                        }
                        QString prevEn,prevZh;
                        for(const auto& line:lines){
                            QString zh;
                            if(useLlm){
                                PromptContext pc{prevEn,prevZh,Engine::matchingTerms(line)};
                                zh=translateOnline(tcfg,line,true,3000,pc);
                                if(zh.isEmpty() && isLocalLlm){
                                    localLlm.markFailed();
                                    useLlm=false;
                                }
                            }
                            if(zh.isEmpty()) zh=ctx.engine.sentence(line,false,true);
                            prevEn=line; prevZh=zh;
                            out<<zh;
                        }
                    }
                }else{
                    for(const auto& line:lines) out<<ctx.engine.sentence(line,false,true);
                }
                guard->sent=true;
                auto f=std::move(guard->fn);
                QMetaObject::invokeMethod(this,[f=std::move(f),out=std::move(out)]{f(out);},Qt::QueuedConnection);
            });
        },
        [this]()->QString{
            const auto em=engineMode.load(std::memory_order_relaxed);
            return em==EngineMode::AudioOnly?"audio":(em==EngineMode::WebOnly?"web":"auto");
        }
    );
    bridge.start(18432);
}
void Panel::openDownloader(){
    struct PackItem {
        QString key, title, desc, url, destRel, sha256;
        bool isCudaWheel=false;
        qint64 approxMb=0;
    };
    const QList<PackItem> packs={
        {"cuda","NVIDIA CUDA 12.1 加速包","让 GTX/RTX 显卡推理 Whisper 提速 3–4×（清华镜像）",
         "https://pypi.tuna.tsinghua.edu.cn/packages/c5/ef/32a375b74bea706c93deea5613552f7c9104f961b21df423f5887eca713b/nvidia_cublas_cu12-12.1.3.1-py3-none-win_amd64.whl",
         "cuda/nvidia_cublas_cu12-12.1.3.1-py3-none-win_amd64.whl",
         "2b964d60e8cf11b5e1073d179d85fa340c120e99b3067558f3cf98dd69d02906",true,420},
        {"qwen15","Qwen2.5-1.5B-Instruct (Q4_K_M)","轻量极速本地大模型，显存需求更低（ModelScope）",
         "https://modelscope.cn/models/Qwen/Qwen2.5-1.5B-Instruct-GGUF/resolve/master/qwen2.5-1.5b-instruct-q4_k_m.gguf",
         "llm/qwen2.5-1.5b-instruct-q4_k_m.gguf",
         "6a1a2eb6d15622bf3c96857206351ba97e1af16c30d7a74ee38970e434e9407e",false,1065},
        {"qwen3","Qwen2.5-3B-Instruct (Q4_K_M)","均衡推荐：口语更地道，100% 离线（ModelScope）",
         "https://modelscope.cn/models/Qwen/Qwen2.5-3B-Instruct-GGUF/resolve/master/qwen2.5-3b-instruct-q4_k_m.gguf",
         "llm/qwen2.5-3b-instruct-q4_k_m.gguf",
         "626b4a6678b86442240e33df819e00132d3ba7dddfe1cdc4fbb18e0a9615c62d",false,2007}
    };

    QDialog dlg(this);
    dlg.setWindowTitle("译伴 · 组件下载（支持断点续传与 SHA-256 校验）");
    dlg.setStyleSheet(dialogStyleSheet());
    dlg.resize(560,360);
    auto* lay=new QVBoxLayout(&dlg);
    const QString appDir=QCoreApplication::applicationDirPath();
    auto* status=new QLabel("选择要下载的可选组件；所有文件下载后均自动校验 SHA-256。\n注：使用本地大模型需同时具备 llm\\llama-server.exe 运行库。");
    status->setWordWrap(true);
    status->setStyleSheet("font-size:12px;color:#52607d;");
    lay->addWidget(status);

    auto* bar=new QProgressBar;
    bar->setRange(0,100);bar->setValue(0);
    auto* cancelBtn=new QPushButton("停止当前下载");
    cancelBtn->setObjectName("sec");cancelBtn->setEnabled(false);

    QNetworkAccessManager mgr;
    QPointer<QNetworkReply> activeReply;
    QFile outFile;
    QElapsedTimer speedTimer;
    qint64 startBytes=0;
    QList<QPushButton*> dlBtns;

    auto setBusy=[&](bool busy){
        for(auto* b:dlBtns) b->setEnabled(!busy);
        cancelBtn->setEnabled(busy);
    };
    connect(cancelBtn,&QPushButton::clicked,&dlg,[&]{
        if(activeReply) activeReply->abort();
    });

    for(const auto& pk:packs){
        auto* card=new QWidget;
        card->setStyleSheet(darkMode?"background:#1b2240;border:1px solid #2e3761;border-radius:10px;":"background:white;border:1px solid #dfe4f4;border-radius:10px;");
        auto* hl=new QHBoxLayout(card);
        hl->setContentsMargins(12,9,12,9);
        const QString fullDst=appDir+"/"+pk.destRel;
        const bool installed=pk.isCudaWheel?QFileInfo::exists(appDir+"/cuda/cublas64_12.dll"):QFileInfo::exists(fullDst);
        auto* info=new QLabel(QString("<b>%1</b> · ~%2 MB<br/><span style='color:#64748b;font-size:11.5px;'>%3</span>").arg(pk.title).arg(pk.approxMb).arg(pk.desc));
        info->setStyleSheet("border:0;background:transparent;");
        auto* btn=new QPushButton(installed?"已安装 · 重下":"下载");
        dlBtns.push_back(btn);
        hl->addWidget(info,1);
        hl->addWidget(btn);
        lay->addWidget(card);

        connect(btn,&QPushButton::clicked,&dlg,[&,pk,fullDst,btn]{
            const QString partPath=fullDst+".part";
            QDir().mkpath(QFileInfo(fullDst).absolutePath());
            startBytes=QFileInfo(partPath).exists()?QFileInfo(partPath).size():0;
            outFile.setFileName(partPath);
            if(!outFile.open(startBytes>0?(QIODevice::WriteOnly|QIODevice::Append):QIODevice::WriteOnly)){
                status->setText("无法写入目标目录："+partPath);return;
            }
            QNetworkRequest req(QUrl(pk.url));
            req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);
            req.setRawHeader("User-Agent","YiBan/2.6.0");
            if(startBytes>0) req.setRawHeader("Range",QString("bytes=%1-").arg(startBytes).toUtf8());
            setBusy(true);
            bar->setValue(0);
            speedTimer.restart();
            status->setText("正在连接下载 "+pk.title+"…");
            bool checkedStatus=false;
            activeReply=mgr.get(req);
            QObject::connect(activeReply,&QNetworkReply::readyRead,&dlg,[&,checkedStatus]() mutable {
                if(!activeReply) return;
                if(!checkedStatus){
                    checkedStatus=true;
                    const int code=activeReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                    if(code==200 && startBytes>0){
                        outFile.close();
                        startBytes=0;
                        outFile.open(QIODevice::WriteOnly|QIODevice::Truncate);
                    }
                }
                outFile.write(activeReply->readAll());
            });
            QObject::connect(activeReply,&QNetworkReply::downloadProgress,&dlg,[&](qint64 got,qint64 total){
                const qint64 done=startBytes+got;
                const qint64 full=total>0?(startBytes+total):(pk.approxMb*1024*1024);
                const int pct=full>0?int(std::min<qint64>(99,done*100/full)):0;
                bar->setValue(pct);
                const double sec=std::max(0.2,speedTimer.elapsed()/1000.0);
                const double mbps=(got/1048576.0)/sec;
                status->setText(QString("下载中 %1 / %2 MB（%3 MB/s）").arg(done/1048576).arg(full/1048576).arg(mbps,0,'f',1));
            });
            QObject::connect(activeReply,&QNetworkReply::finished,&dlg,[&,pk,fullDst,partPath,btn]{
                auto* r=activeReply.data();
                outFile.flush();outFile.close();
                const int httpCode=r?r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt():0;
                if(httpCode==416) QFile::remove(partPath);
                if(!r || r->error()!=QNetworkReply::NoError){
                    const QString err=r?r->errorString():"已取消";
                    if(r) r->deleteLater();
                    setBusy(false);
                    status->setText(httpCode==416
                        ?"远端分片已过期，已重置，请重新点击下载。"
                        :"下载暂停/失败："+err+"（已保留 .part 文件支持断点续传）");
                    return;
                }
                r->deleteLater();
                status->setText("正在校验 SHA-256…");
                qApp->processEvents();
                QCryptographicHash hash(QCryptographicHash::Sha256);
                QFile vf(partPath);
                if(!vf.open(QIODevice::ReadOnly) || !hash.addData(&vf)){
                    setBusy(false);status->setText("无法读取校验文件。");return;
                }
                vf.close();
                const QString actual=QString::fromLatin1(hash.result().toHex()).toLower();
                if(actual!=pk.sha256){
                    QFile::remove(partPath);
                    setBusy(false);
                    status->setText("SHA-256 校验失败，已删除损坏分片，请重试。");
                    return;
                }
                QFile::remove(fullDst);
                QFile::rename(partPath,fullDst);
                if(pk.isCudaWheel){
                    status->setText("正在解压 CUDA cuBLAS 运行库…");
                    qApp->processEvents();
                    const QString tmpDir=appDir+"/cuda/_extract";
                    QDir(tmpDir).removeRecursively();
                    QDir().mkpath(tmpDir);
                    QProcess tar;
                    tar.start("tar.exe",{"-xf",fullDst,"-C",tmpDir});
                    tar.waitForFinished(60000);
                    const QString binDir=tmpDir+"/nvidia/cublas/bin";
                    for(const QString& dll:QDir(binDir).entryList({"*.dll"},QDir::Files)){
                        QFile::remove(appDir+"/cuda/"+dll);
                        QFile::copy(binDir+"/"+dll,appDir+"/cuda/"+dll);
                    }
                    QDir(tmpDir).removeRecursively();
                    QFile::remove(fullDst);
                }
                bar->setValue(100);
                btn->setText("已安装 · 重下");
                setBusy(false);
                status->setText("✅ "+pk.title+" 安装完成并校验通过！");
                refreshDevHint();
            });
        });
    }
    lay->addWidget(bar);
    auto* foot=new QHBoxLayout;
    foot->addWidget(status,1);
    foot->addWidget(cancelBtn);
    lay->addLayout(foot);
    dlg.exec();
    if(activeReply) activeReply->abort();
}
void Panel::openSettings(){
    QDialog dlg(this);
    dlg.setWindowTitle("译伴 · 引擎、热键与加速设置");
    dlg.setStyleSheet(dialogStyleSheet());
    dlg.resize(560,620);
    auto* lay=new QVBoxLayout(&dlg);
    auto* form=new QFormLayout;
    form->setSpacing(9);

    auto* modeBox=new QComboBox;
    modeBox->addItem("自动切换（有字幕网页 0 延迟直读，无字幕自动切音频）","auto");
    modeBox->addItem("仅音频流式（只听声音翻译，不使用插件）","audio");
    modeBox->addItem("仅网页字幕（需装插件，不打开音频采集）","web");
    const auto curEm=engineMode.load(std::memory_order_relaxed);
    modeBox->setCurrentIndex(curEm==EngineMode::AudioOnly?1:(curEm==EngineMode::WebOnly?2:0));
    form->addRow("字幕来源",modeBox);

    auto* accelBox=new QComboBox;
    accelBox->addItem("自动（优先 NVIDIA GPU，不可用自动回退 CPU）","auto");
    accelBox->addItem("仅 CPU（兼容模式）","cpu");
    accelBox->setCurrentIndex(accelMode.load(std::memory_order_relaxed)==AccelMode::CpuOnly?1:0);
    form->addRow("硬件加速",accelBox);

    const bool hasCuda=Engine::cudaReady();
    const bool llmReady=localLlm.isReady();
    QString statusMsg=hasCuda?"✅ 已检测到 NVIDIA GPU 且 CUDA cuBLAS 就绪":"ℹ️ 未检测到 CUDA 运行库，当前使用 CPU（INT8）";
    if(LocalLlmServer::available()){
        statusMsg+=llmReady?" · 本地大模型已就绪":(localLlm.isRunning()?" · 本地大模型加载中":" · 本地大模型未启动");
    }
    auto* gpuInfo=new QLabel(statusMsg);
    gpuInfo->setWordWrap(true);
    gpuInfo->setStyleSheet(QString("font-size:12px;color:%1;").arg(hasCuda?"#0f766e":"#64748b"));
    form->addRow("运行状态",gpuInfo);

    auto* transBox=new QComboBox;
    const bool llmAvail=LocalLlmServer::available();
    transBox->addItem(llmAvail?"本地大模型 Qwen2.5（地道口语，100% 离线，推荐）":"本地大模型（未检测到 llm 目录）","local_llm");
    transBox->addItem("本地轻量 Argos（低内存，100% 离线）","argos");
    transBox->addItem("自定义 OpenAI 兼容 API（可选）","custom");
    const auto curTk=translatorKind.load(std::memory_order_relaxed);
    transBox->setCurrentIndex(curTk==TranslatorKind::CustomApi?2:(curTk==TranslatorKind::LocalArgos?1:0));
    form->addRow("译文引擎",transBox);

    auto* llmModelBox=new QComboBox;
    const QStringList models=LocalLlmServer::availableModels();
    if(models.isEmpty()){
        llmModelBox->addItem("未检测到 .gguf 模型",QString());
        llmModelBox->setEnabled(false);
    }else{
        for(const auto& m:models) llmModelBox->addItem(m,m);
        int idx=llmModelBox->findData(preferredLlmModel);
        if(idx>=0) llmModelBox->setCurrentIndex(idx);
    }
    form->addRow("本地模型档位",llmModelBox);

    auto* llmTextCheck=new QCheckBox("文本翻译与网页框选 OCR 也使用本地大模型润色（更自然，稍慢）");
    llmTextCheck->setChecked(llmForText.load(std::memory_order_relaxed));
    form->addRow(QString(),llmTextCheck);

    OnlineConfig snapCfg;
    {std::lock_guard g(cfgLock);snapCfg=onlineCfg;}
    auto* urlEdit=new QLineEdit(snapCfg.baseUrl);
    urlEdit->setPlaceholderText("https://api.deepseek.com/v1");
    auto* keyEdit=new QLineEdit(snapCfg.apiKey);
    keyEdit->setEchoMode(QLineEdit::Password);
    keyEdit->setToolTip("已使用 Windows DPAPI 按当前系统账户加密保存，不以明文写入 preferences.ini");
    keyEdit->setPlaceholderText("仅自定义 API 需要填写（DPAPI 加密）");
    auto* modelEdit=new QLineEdit(snapCfg.model);
    modelEdit->setPlaceholderText("deepseek-chat");
    form->addRow("API 地址",urlEdit);
    form->addRow("API Key",keyEdit);
    form->addRow("模型名",modelEdit);

    QKeySequenceEdit* hkEdits[4]{};
    const char* hkLabels[4]={"视频热键","框选热键","暂停热键","停止热键"};
    for(int k=0;k<4;++k){
        hkEdits[k]=new QKeySequenceEdit(QKeySequence::fromString(hotkeySeqs[k],QKeySequence::PortableText));
        hkEdits[k]->setClearButtonEnabled(true);
        form->addRow(hkLabels[k],hkEdits[k]);
    }
    lay->addLayout(form);

    auto syncOnlineFields=[&]{
        bool on=transBox->currentData().toString()=="custom";
        urlEdit->setEnabled(on);keyEdit->setEnabled(on);modelEdit->setEnabled(on);
        llmModelBox->setEnabled(transBox->currentData().toString()=="local_llm" && !models.isEmpty());
    };
    syncOnlineFields();
    connect(transBox,&QComboBox::currentIndexChanged,&dlg,syncOnlineFields);

    const QString extStatus=bridge.listening()
        ?QString("本地服务已监听 127.0.0.1:%1%2").arg(bridge.port()).arg(webCueActive.load(std::memory_order_relaxed)?" · 已收到网页字幕":" · 等待插件连接")
        :QString("本地服务端口 18432 未启动（可能被占用）");
    auto* extBox=new QLabel("浏览器 0 延迟插件（YouTube / B站 / TED / Coursera / VTT）："+extStatus+"\n安装：Chrome/Edge 打开扩展页 → 开发者模式 → 加载已解压的扩展程序 → 选择「浏览器插件」目录。");
    extBox->setWordWrap(true);
    extBox->setStyleSheet(darkMode
        ?"background:#1c2345;border:1px solid #303a68;border-radius:10px;padding:9px;font-size:12px;color:#cbd5f2;"
        :"background:#eef2ff;border:1px solid #d8dff8;border-radius:10px;padding:9px;font-size:12px;color:#334155;");
    lay->addWidget(extBox);

    auto* row=new QHBoxLayout;
    auto* dlBtn=new QPushButton("下载组件");dlBtn->setObjectName("sec");
    connect(dlBtn,&QPushButton::clicked,&dlg,[this]{openDownloader();});
    auto* openExt=new QPushButton("打开插件目录");openExt->setObjectName("sec");
    connect(openExt,&QPushButton::clicked,&dlg,[]{
        const QString base=QCoreApplication::applicationDirPath();
        QString dir=base+"/浏览器插件";
        if(!QDir(dir).exists()) dir=base+"/../extension";
        if(!QDir(dir).exists()) dir=QDir::current().absoluteFilePath("extension");
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    auto* cancel=new QPushButton("取消");cancel->setObjectName("sec");
    auto* ok=new QPushButton("保存设置");
    row->addWidget(dlBtn);row->addWidget(openExt);row->addStretch();row->addWidget(cancel);row->addWidget(ok);
    lay->addLayout(row);
    connect(cancel,&QPushButton::clicked,&dlg,&QDialog::reject);
    connect(ok,&QPushButton::clicked,&dlg,&QDialog::accept);
    if(dlg.exec()==QDialog::Accepted){
        const QString m=modeBox->currentData().toString();
        const auto newEm=m=="audio"?EngineMode::AudioOnly:(m=="web"?EngineMode::WebOnly:EngineMode::Auto);
        const auto newAm=accelBox->currentData().toString()=="cpu"?AccelMode::CpuOnly:AccelMode::Auto;
        const QString tk=transBox->currentData().toString();
        auto newTk=tk=="custom"?TranslatorKind::CustomApi:(tk=="argos"?TranslatorKind::LocalArgos:TranslatorKind::LocalLlm);
        if(newTk==TranslatorKind::LocalLlm && !LocalLlmServer::available())
            newTk=TranslatorKind::LocalArgos;
        const QString newModel=llmModelBox->currentData().toString();
        const bool modelChanged=(newModel!=preferredLlmModel);
        preferredLlmModel=newModel;
        llmForText.store(llmTextCheck->isChecked(),std::memory_order_relaxed);
        engineMode.store(newEm,std::memory_order_relaxed);
        accelMode.store(newAm,std::memory_order_relaxed);
        translatorKind.store(newTk,std::memory_order_relaxed);
        {
            std::lock_guard g(cfgLock);
            onlineCfg.enabled=(newTk==TranslatorKind::CustomApi);
            onlineCfg.baseUrl=urlEdit->text().trimmed();
            onlineCfg.apiKey=keyEdit->text().trimmed();
            onlineCfg.model=modelEdit->text().trimmed();
        }
        for(int k=0;k<4;++k){
            hotkeySeqs[k]=hkEdits[k]->keySequence().toString(QKeySequence::PortableText).trimmed();
        }
        registerHotkeys(true);
        if(newEm==EngineMode::AudioOnly){
            webCueActive.store(false,std::memory_order_relaxed);
            webCueAtMs.store(0,std::memory_order_relaxed);
        }
        syncLocalLlm(modelChanged);
        jobs.push(jobs.current(),Jobs::Control,[a=newAm](auto& ctx){ctx.engine.setAccel(a);});
        save();
        if(hint) hint->setText("已保存引擎、热键与加速设置");
    }
}
void Panel::openGlossary(QString prefillEn){
    const QString dir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);
    const QString path=dir+"/glossary.txt";
    QString existing;
    QFile f(path);
    if(f.open(QIODevice::ReadOnly|QIODevice::Text)){
        QTextStream in(&f);in.setEncoding(QStringConverter::Utf8);
        existing=in.readAll();
        f.close();
    }else{
        existing="# 每行一条：英文=中文（# 开头为注释）\n# 例如：\n# Dragon capsule=龙飞船\n# Cold Atom Lab=冷原子实验室\n";
    }
    if(!prefillEn.isEmpty()){
        auto clean=prefillEn.trimmed().left(80);
        if(!existing.endsWith('\n')) existing+='\n';
        existing+=clean+"=";
    }
    QDialog dlg(this);
    dlg.setWindowTitle("译伴 · 自定义词表");
    dlg.setStyleSheet(dialogStyleSheet());
    dlg.resize(480,340);
    auto* lay=new QVBoxLayout(&dlg);
    auto* tip=new QLabel("每行一条「英文=中文」。保存后立即生效，无需重启。");
    tip->setStyleSheet("font-size:12px;color:#5c6a88;");
    auto* edit=new QPlainTextEdit(existing);
    if(!prefillEn.isEmpty()){
        auto c=edit->textCursor();c.movePosition(QTextCursor::End);edit->setTextCursor(c);
    }
    auto* row=new QHBoxLayout;
    row->addStretch();
    auto* cancel=new QPushButton("取消");cancel->setObjectName("cancel");
    auto* saveBtn=new QPushButton("保存词表");
    row->addWidget(cancel);row->addWidget(saveBtn);
    lay->addWidget(tip);lay->addWidget(edit);lay->addLayout(row);
    connect(cancel,&QPushButton::clicked,&dlg,&QDialog::reject);
    connect(saveBtn,&QPushButton::clicked,&dlg,&QDialog::accept);
    if(dlg.exec()==QDialog::Accepted){
        QFile out(path);
        if(out.open(QIODevice::WriteOnly|QIODevice::Text|QIODevice::Truncate)){
            QTextStream s(&out);s.setEncoding(QStringConverter::Utf8);
            s<<edit->toPlainText();
            out.close();
            jobs.push(jobs.current(),Jobs::Control,[](auto& ctx){ctx.engine.forget();});
            if(hint) hint->setText("词表已保存，后续翻译立即生效");
        }
    }
}
void Panel::stopAudioPreview(){
    previewAudioOn=false;
    previewThread=std::jthread();
    if(previewWave){previewWave->setActive(false);previewWave->setLevel(0.f);previewWave->setVisible(false);}
    if(previewBtn){previewBtn->setChecked(false);previewBtn->setVisible(true);}
}
void Panel::toggleAudioPreview(){
    if(previewAudioOn){stopAudioPreview();return;}
    if(live) return;
    previewAudioOn=true;
    if(previewBtn){previewBtn->setChecked(true);previewBtn->setVisible(false);}
    if(previewWave){previewWave->setPaused(false);previewWave->setActive(true);previewWave->setVisible(true);previewWave->raise();}
    auto id=device->currentData().toString();
    previewThread=std::jthread([this,id](std::stop_token stop){
        try{
            loopback(stop,id,false,{
                [](Clip){},
                [this](float peak){
                    QMetaObject::invokeMethod(this,[this,peak]{
                        if(previewAudioOn && previewWave) previewWave->setLevel(peak);
                    },Qt::QueuedConnection);
                },
                [](QString){}
            });
        }catch(...){
            QMetaObject::invokeMethod(this,[this]{
                stopAudioPreview();
                if(hint) hint->setText("无法试听所选播放设备，请确认设备可用");
            },Qt::QueuedConnection);
        }
    });
}
bool Panel::eventFilter(QObject* watched,QEvent* event){
    // Track keyboard vs mouse focus so buttons show crisp focus rings ONLY for Tab navigation.
    if(event->type()==QEvent::KeyPress){
        auto* ke=static_cast<QKeyEvent*>(event);
        if(ke->key()==Qt::Key_Tab || ke->key()==Qt::Key_Backtab){
            if(!kbFocus){
                kbFocus=true;
                for(auto* b:findChildren<QPushButton*>()) b->setProperty("kb",true);
                style()->unpolish(this);style()->polish(this);
            }
        }
    }else if(event->type()==QEvent::MouseButtonPress){
        if(kbFocus){
            kbFocus=false;
            for(auto* b:findChildren<QPushButton*>()) b->setProperty("kb",false);
            style()->unpolish(this);style()->polish(this);
        }
    }
    // Drag-and-drop .txt/.md/.srt directly onto the Text tab source editor.
    if(source && (watched==source || watched==source->viewport())){
        if(event->type()==QEvent::DragEnter){
            auto* de=static_cast<QDragEnterEvent*>(event);
            if(de->mimeData()->hasUrls()){de->acceptProposedAction();return true;}
        }else if(event->type()==QEvent::Drop){
            auto* dr=static_cast<QDropEvent*>(event);
            for(const auto& url:dr->mimeData()->urls()){
                auto local=url.toLocalFile();
                if(!local.isEmpty()){importTextFile(local);dr->acceptProposedAction();return true;}
            }
        }
    }
    return QWidget::eventFilter(watched,event);
}
void Panel::renderHistory(){
    if(!log) return;
    displayedHistory.clear();
    auto addBucket=[&](const std::vector<HistoryItem>& b){
        for(const auto& it:b){
            if(!historyQuery.isEmpty() &&
               !it.en.contains(historyQuery,Qt::CaseInsensitive) &&
               !it.zh.contains(historyQuery,Qt::CaseInsensitive)) continue;
            displayedHistory.push_back(it);
        }
    };
    if(historyFilter=="video") addBucket(videoHistory);
    else if(historyFilter=="web") addBucket(webHistory);
    else if(historyFilter=="text") addBucket(textHistory);
    else { addBucket(videoHistory); addBucket(webHistory); addBucket(textHistory); }

    if(hTabs[0]) hTabs[0]->setText(QString("全部"));
    if(hTabs[1]) hTabs[1]->setText(QString("视频 %1").arg(videoHistory.size()));
    if(hTabs[2]) hTabs[2]->setText(QString("网页 %1").arg(webHistory.size()));
    if(hTabs[3]) hTabs[3]->setText(QString("文本 %1").arg(textHistory.size()));
    const QString keys[4]={"all","video","web","text"};
    for(int i=0;i<4;++i){
        if(!hTabs[i]) continue;
        const bool on=(historyFilter==keys[i]);
        hTabs[i]->setStyleSheet(on?
            (darkMode?"QPushButton{background:#6558f5;color:white;border:0;border-radius:8px;padding:5px 10px;font-size:12px;font-weight:700;}":
                      "QPushButton{background:#594df1;color:white;border:0;border-radius:8px;padding:5px 10px;font-size:12px;font-weight:700;}"):
            (darkMode?"QPushButton{background:#222a4d;color:#aab7d8;border:0;border-radius:8px;padding:5px 10px;font-size:12px;font-weight:600;}QPushButton:hover{background:#2d3661;}":
                      "QPushButton{background:#e7ebf7;color:#4f5d7d;border:0;border-radius:8px;padding:5px 10px;font-size:12px;font-weight:600;}QPushButton:hover{background:#dce1f4;}"));
    }

    // Track exact block ranges per history entry so single-line/multi-line rows select & delete accurately.
    historyBlocks.clear();
    int blockCursor=0;
    if(historyFilter=="video"){
        QString html;
        for(const auto& it:displayedHistory){
            const bool warnSame=it.zh.startsWith("〔请核对原文〕") && it.zh.mid(7).trimmed()==it.en.trimmed();
            const int enLines=std::max(1,int(it.en.count('\n'))+1);
            const int zhLines=warnSame?0:std::max(1,int(it.zh.count('\n'))+1);
            historyBlocks.push_back({blockCursor,blockCursor+enLines+zhLines-1});
            blockCursor+=enLines+zhLines;
            html+=QString("<p style='margin:0 0 3px;color:%1;font-size:11px;'>"
                          "<span style='background:%2;color:%3;font-family:Consolas;font-size:11px;'>%4</span> %5</p>")
                  .arg(darkMode?"#8e9cbe":"#64748b",darkMode?"#242c4f":"#eef2fb",darkMode?"#c7d2fe":"#52607e",shortTime(it.ms),it.en.toHtmlEscaped());
            if(warnSame){
                html+=QString("<p style='margin:0 0 12px;border-bottom:1px solid %1;padding-bottom:6px;color:%2;font-size:15px;'>〔请核对原文〕%3</p>")
                      .arg(darkMode?"#262e52":"#eef1f8",darkMode?"#fbbf24":"#c2410c",it.en.toHtmlEscaped());
            }else{
                html+=QString("<p style='margin:0 0 12px;border-bottom:1px solid %1;padding-bottom:6px;color:%2;font-size:16px;'>%3</p>")
                      .arg(darkMode?"#262e52":"#eef1f8",darkMode?"#eef2ff":"#182745",it.zh.toHtmlEscaped());
            }
        }
        log->setHtml(html);
    }else{
        for(const auto& it:displayedHistory){
            const bool warnSame=it.zh.startsWith("〔请核对原文〕") && it.zh.mid(7).trimmed()==it.en.trimmed();
            const bool showEn=!warnSame && it.en!=it.zh;
            const int enLines=showEn?std::max(1,int(it.en.count('\n'))+1):0;
            const int zhLines=std::max(1,int(it.zh.count('\n'))+1);
            historyBlocks.push_back({blockCursor,blockCursor+enLines+zhLines-1});
            blockCursor+=enLines+zhLines;
        }
        log->setHtml(documentHtml(toPairs(displayedHistory),true,16,darkMode));
    }
    if(undoBtn) undoBtn->setVisible(!undoHistory.empty());
    if(itemBar) itemBar->setVisible(!displayedHistory.empty());
}
void Panel::exportHistory(){
    std::vector<HistoryItem> list;
    if(historyFilter=="video") list=videoHistory;
    else if(historyFilter=="web") list=webHistory;
    else if(historyFilter=="text") list=textHistory;
    else { list=videoHistory; list.insert(list.end(),webHistory.begin(),webHistory.end()); list.insert(list.end(),textHistory.begin(),textHistory.end()); }
    if(list.empty()){QMessageBox::information(records,"译伴 · 导出","当前分类没有可导出的记录。");return;}
    QString path=QFileDialog::getSaveFileName(records,"导出译伴记录",
        historyFilter=="video"?"译伴字幕.srt":"译伴记录.md",
        "SubRip 字幕 (*.srt);;Markdown (*.md);;纯文本 (*.txt)");
    if(path.isEmpty()) return;
    QFile f(path);
    if(!f.open(QIODevice::WriteOnly|QIODevice::Text|QIODevice::Truncate)){
        QMessageBox::warning(records,"译伴 · 导出","无法写入所选文件。");return;
    }
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    std::vector<HistoryItem> ordered(list.rbegin(),list.rend());
    if(path.endsWith(".srt",Qt::CaseInsensitive)){
        for(size_t i=0;i<ordered.size();++i){
            qint64 startMs=ordered[i].ms>0?ordered[i].ms:qint64(i*3500);
            qint64 endMs=(i+1<ordered.size() && ordered[i+1].ms>startMs)?std::min(startMs+6000,ordered[i+1].ms-80):startMs+3400;
            out<<(i+1)<<"\n"<<srtTime(startMs)<<" --> "<<srtTime(endMs)<<"\n"<<ordered[i].zh<<"\n";
            if(ordered[i].en!=ordered[i].zh) out<<ordered[i].en<<"\n";
            out<<"\n";
        }
    }else if(path.endsWith(".md",Qt::CaseInsensitive)){
        for(const auto& it:ordered){
            out<<"- **"<<it.zh<<"**\n";
            if(it.en!=it.zh) out<<"  "<<it.en<<"\n";
        }
    }else{
        out<<copyText(toPairs(ordered),true)<<"\n";
    }
}
void Panel::showHistory(){
    if(!records){
        records=new HistoryWindow(&darkMode);
        records->setStyleSheet(darkMode
            ?"QTextBrowser{background:#161c36;color:#edf1ff;border:1px solid #2b3459;border-radius:12px;padding:10px;}QPushButton{background:#252c52;color:#c7c1ff;font-size:12px;border:0;border-radius:8px;padding:5px 10px;font-weight:600;}QPushButton:hover{background:#323b6b;}QLineEdit{background:#1b2240;color:#eef2ff;border:1px solid #303963;border-radius:9px;padding:6px 10px;font-size:13px;}"
            :"QTextBrowser{background:white;border:1px solid #e1e5f4;border-radius:12px;padding:10px;}QPushButton{background:#ebeaff;color:#5449c8;font-size:12px;border:0;border-radius:8px;padding:5px 10px;font-weight:600;}QPushButton:hover{background:#dadaff;}QLineEdit{background:white;border:1px solid #d7ddf0;border-radius:9px;padding:6px 10px;font-size:13px;}");
        records->resize(610,610);
        auto column=new QVBoxLayout(records);
        column->setContentsMargins(16,12,16,16);
        column->setSpacing(9);

        // Unified frameless lavender title bar.
        auto titleRow=new QHBoxLayout;
        auto* tIcon=new QLabel;
        tIcon->setPixmap(QIcon("assets/logo.png").pixmap(QSize(24,24)));
        auto* tLabel=new QLabel("译伴 · 本次记录");
        tLabel->setStyleSheet(QString("font-size:15px;font-weight:700;color:%1;").arg(darkMode?"#edf1ff":"#192847"));
        auto* tHint=new QLabel("退出后清空");
        tHint->setStyleSheet(QString("font-size:11.5px;color:%1;").arg(darkMode?"#8e9cbe":"#6f7d9b"));
        auto* minBtn=button(records,{0,0,28,28},"","min","最小化",[this]{if(records)records->showMinimized();});
        auto* clsBtn=button(records,{0,0,28,28},"","close","关闭",[this]{if(records)records->close();});
        minBtn->setFixedSize(28,28);clsBtn->setFixedSize(28,28);
        titleRow->addWidget(tIcon);
        titleRow->addWidget(tLabel);
        titleRow->addWidget(tHint);
        titleRow->addStretch();
        titleRow->addWidget(minBtn);
        titleRow->addWidget(clsBtn);

        // Filter pill tabs + top actions.
        auto header=new QHBoxLayout;
        const QString keys[4]={"all","video","web","text"};
        const QString labels[4]={"全部","视频 0","网页 0","文本 0"};
        for(int i=0;i<4;++i){
            hTabs[i]=new QPushButton(labels[i]);
            hTabs[i]->setCursor(Qt::PointingHandCursor);
            connect(hTabs[i],&QPushButton::clicked,this,[this,k=keys[i]]{historyFilter=k;renderHistory();});
            header->addWidget(hTabs[i]);
        }
        header->addStretch();
        auto exp=new QPushButton("导出");
        auto copy=new QPushButton("复制全部");
        auto clear=new QPushButton("清空");
        undoBtn=new QPushButton("撤销");
        undoBtn->setVisible(false);
        header->addWidget(exp);header->addWidget(copy);header->addWidget(clear);header->addWidget(undoBtn);

        searchBox=new QLineEdit(records);
        searchBox->setPlaceholderText("搜索英文原文或中文译文…");
        searchBox->setClearButtonEnabled(true);
        searchBox->setText(historyQuery);
        connect(searchBox,&QLineEdit::textChanged,this,[this](const QString& q){
            historyQuery=q.trimmed();
            renderHistory();
        });
        connect(exp,&QPushButton::clicked,this,[this]{exportHistory();});
        connect(copy,&QPushButton::clicked,this,[this]{
            std::vector<HistoryItem> list=displayedHistory;
            if(!list.empty()) QApplication::clipboard()->setText(copyText(toPairs(list),true));
        });
        connect(clear,&QPushButton::clicked,this,[this]{
            ++historyRevision;
            undoKind=historyFilter;
            if(historyFilter=="video"){undoHistory=videoHistory;videoHistory.clear();}
            else if(historyFilter=="web"){undoHistory=webHistory;webHistory.clear();lastHistoryPage.clear();}
            else if(historyFilter=="text"){undoHistory=textHistory;textHistory.clear();}
            else{
                undoHistory=videoHistory;
                undoHistory.insert(undoHistory.end(),webHistory.begin(),webHistory.end());
                undoHistory.insert(undoHistory.end(),textHistory.begin(),textHistory.end());
                videoHistory.clear();webHistory.clear();textHistory.clear();lastHistoryPage.clear();
            }
            jobs.push(jobs.current(),Jobs::Control,[](auto& ctx){ctx.engine.forget();});
            renderHistory();
        });
        connect(undoBtn,&QPushButton::clicked,this,[this]{
            if(undoHistory.empty()) return;
            auto restoreInto=[](std::vector<HistoryItem>& dst,const HistoryItem& it,size_t limit){
                for(const auto& ex:dst)
                    if(ex.en==it.en && ex.zh==it.zh && ex.ms==it.ms) return;
                dst.push_back(it);
                if(dst.size()>limit) dst.resize(limit);
            };
            for(const auto& it:undoHistory){
                if(it.kind=="video") restoreInto(videoHistory,it,500);
                else if(it.kind=="web") restoreInto(webHistory,it,120);
                else restoreInto(textHistory,it,120);
            }
            undoHistory.clear();
            renderHistory();
        });

        // Per-selection quick action bar acting on clicked/selected entry.
        itemBar=new QWidget(records);
        auto* ib=new QHBoxLayout(itemBar);
        ib->setContentsMargins(0,0,0,0);
        ib->setSpacing(6);
        auto* ibHint=new QLabel("点选任意记录或选中文字后：");
        ibHint->setStyleSheet("font-size:11.5px;color:#6c7a98;");
        auto* cOne=new QPushButton("复制选中");
        auto* gOne=new QPushButton("+加入词表");
        auto* dOne=new QPushButton("删除该条");
        dOne->setStyleSheet("QPushButton{background:#fee2e2;color:#b91c1c;font-size:12px;border:0;border-radius:7px;padding:4px 9px;font-weight:600;}QPushButton:hover{background:#fecaca;}");
        ib->addWidget(ibHint);ib->addStretch();ib->addWidget(cOne);ib->addWidget(gOne);ib->addWidget(dOne);
        auto pickSelected=[this]()->int{
            if(!log || displayedHistory.empty()) return -1;
            const auto sel=log->textCursor().selectedText().trimmed();
            if(!sel.isEmpty()){
                for(int i=0;i<int(displayedHistory.size());++i)
                    if(displayedHistory[i].en.contains(sel,Qt::CaseInsensitive) || displayedHistory[i].zh.contains(sel,Qt::CaseInsensitive)) return i;
            }
            const int b=log->textCursor().blockNumber();
            for(int i=0;i<int(historyBlocks.size()) && i<int(displayedHistory.size());++i){
                if(b>=historyBlocks[i].first && b<=historyBlocks[i].second) return i;
            }
            return std::clamp(b/2,0,int(displayedHistory.size())-1);
        };
        connect(cOne,&QPushButton::clicked,this,[this,pickSelected]{
            int idx=pickSelected();
            if(idx>=0 && idx<int(displayedHistory.size()))
                QApplication::clipboard()->setText(displayedHistory[idx].zh);
        });
        connect(gOne,&QPushButton::clicked,this,[this,pickSelected]{
            const auto sel=log?log->textCursor().selectedText().trimmed():QString();
            if(!sel.isEmpty()){openGlossary(sel);return;}
            int idx=pickSelected();
            if(idx>=0 && idx<int(displayedHistory.size())) openGlossary(displayedHistory[idx].en);
            else openGlossary();
        });
        connect(dOne,&QPushButton::clicked,this,[this,pickSelected]{
            int idx=pickSelected();
            if(idx<0 || idx>=int(displayedHistory.size())) return;
            const auto targetItem=displayedHistory[idx];
            auto eraseFrom=[&](std::vector<HistoryItem>& v){
                auto it=std::find_if(v.begin(),v.end(),[&](const HistoryItem& h){
                    return h.en==targetItem.en && h.zh==targetItem.zh && h.kind==targetItem.kind && h.ms==targetItem.ms;
                });
                if(it!=v.end()) v.erase(it);
            };
            if(targetItem.kind=="video") eraseFrom(videoHistory);
            else if(targetItem.kind=="web") eraseFrom(webHistory);
            else eraseFrom(textHistory);
            renderHistory();
        });

        column->addLayout(titleRow);
        column->addLayout(header);
        column->addWidget(searchBox);
        column->addWidget(itemBar);
        log=new QTextBrowser(records);
        log->setPlaceholderText("开始翻译后，这里会显示英文原文和中文译文。");
        log->setOpenLinks(false);
        column->addWidget(log);
        auto* gripRow=new QHBoxLayout;gripRow->setContentsMargins(0,0,0,0);
        gripRow->addStretch();
        gripRow->addWidget(new QSizeGrip(records));
        column->addLayout(gripRow);
    }
    renderHistory();
    records->showNormal();records->raise();records->activateWindow();
}
void Panel::remember(const Pairs& rows,const QString& kind,bool allowRepeat){
    auto& bucket=(kind=="video")?videoHistory:((kind=="web")?webHistory:textHistory);
    const size_t limit=(kind=="video")?500:120;
    auto kept=rows;
    if(kept.size()>limit) kept.erase(kept.begin(),kept.end()-limit);
    if(!allowRepeat && kept.size()<=bucket.size()){
        bool same=true;
        for(size_t i=0;i<kept.size();++i)
            if(kept[i].en!=bucket[i].en || kept[i].zh!=bucket[i].zh){same=false;break;}
        if(same) return;
    }
    const qint64 ts=sessionClock.isValid()?sessionClock.elapsed():0;
    for(auto it=kept.rbegin();it!=kept.rend();++it){
        if(it->zh.isEmpty())continue;
        bucket.insert(bucket.begin(),{it->en,it->zh,kind,ts});
        if(bucket.size()>limit) bucket.pop_back();
    }
    if(log) renderHistory();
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
        const QStringList slice=parts.mid(cursor,n);
        Pairs batch;
        const bool wantLlm=llmForText.load(std::memory_order_relaxed);
        const auto ocfg=wantLlm?activeTranslatorConfig():OnlineConfig{};
        const bool isLocal=(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm);
        if(wantLlm && ocfg.enabled && (!isLocal || localLlm.isReady())){
            const auto terms=Engine::matchingTerms(slice.join(' '));
            const QStringList zhLines=translateOnlineBatch(ocfg,slice,false,16000,terms);
            if(zhLines.size()==slice.size()){
                batch.reserve(size_t(slice.size()));
                for(int i=0;i<slice.size();++i) batch.push_back({slice[i],zhLines[i]});
            }
        }
        if(batch.empty()) batch=ctx.engine.translate(slice);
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
                    if(floating){floating->setScanning(!done);floating->content(pageRows,done,first);}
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
                    remember(historyRows,page?"web":"text");if(page)lastHistoryPage=text;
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
                // Record target root window under selection center to follow window moves.
                POINT pt{box.center().x(),box.center().y()};
                HWND under=WindowFromPoint(pt);
                HWND root=under?GetAncestor(under,GA_ROOT):nullptr;
                RECT wr{};
                if(root && root!=reinterpret_cast<HWND>(winId()) && GetWindowRect(root,&wr)){
                    targetWindow=root;
                    targetAppName=windowExeName(root);
                    targetOffset=QPoint(box.left()-wr.left,box.top()-wr.top);
                }else{
                    targetWindow=nullptr;
                    targetAppName.clear();
                }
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
    // Follow target window if moved; pause cleanly if minimized.
    if(targetWindow){
        if(!IsWindow(targetWindow)){
            targetWindow=nullptr;
        }else if(IsIconic(targetWindow)){
            if(floating) floating->state("目标窗口已最小化");
            if(outline) outline->hide();
            previous=QImage();
            return;
        }else{
            RECT wr{};
            if(GetWindowRect(targetWindow,&wr)){
                QRect tracked(QPoint(wr.left+targetOffset.x(),wr.top+targetOffset.y()),region.size());
                if(auto* scr=QGuiApplication::screenAt(tracked.center())){
                    display=scr;
                    QRect clamped=tracked.intersected(scr->geometry());
                    if(clamped.width()>=48 && clamped.height()>=18 && clamped!=region){
                        region=clamped;
                        previous=QImage();
                        if(outline){
                            const QString tag=targetAppName.isEmpty()?QString():QString("跟随 %1 · %2×%3 · 拖角微调").arg(targetAppName).arg(region.width()).arg(region.height());
                            outline->showArea(region,tag);
                        }
                    }
                }
            }
        }
    }
    for(auto w:QApplication::topLevelWidgets()){
        if(w!=floating && w!=outline && w->isVisible() && w!=this && w->windowTitle().startsWith("译伴")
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
    if(floating) floating->setScanning(true);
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
    // Skip Whisper + translation for drafts when final-only mode is active.
    if(!clip.final && skipDrafts.load(std::memory_order_relaxed))return;
    // In Auto mode, yield cleanly to 0-latency web subtitle cues while they are active.
    const auto em=engineMode.load(std::memory_order_relaxed);
    if(em==EngineMode::WebOnly) return;
    if(em==EngineMode::Auto && webCueActive.load(std::memory_order_relaxed)){
        const qint64 age=QDateTime::currentMSecsSinceEpoch()-webCueAtMs.load(std::memory_order_relaxed);
        if(age<3500) return;
        webCueActive.store(false,std::memory_order_relaxed);
    }
    auto kind=clip.final?Jobs::Final:Jobs::Draft;
    auto accel=accelMode.load(std::memory_order_relaxed);
    auto ocfg=activeTranslatorConfig();
    const bool isLocalLlm=(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm);
    jobs.push(token,kind,[this,token,best,accel,ocfg,isLocalLlm,clip=std::move(clip),key=historyRevision.load()](Jobs::Context& ctx){
        ctx.engine.setAccel(accel);
        ctx.engine.prepareSpeech(best);
        QString whisperHint=ctx.lastFinalEn.right(80);
        if(whisperHint.isEmpty()){
            const auto gWords=Engine::glossaryPromptWords(10);
            if(!gWords.isEmpty()) whisperHint=gWords.join(", ");
        }
        auto en=ctx.engine.recognize(clip.pcm,clip.final,whisperHint);
        if(en.isEmpty() || jobs.current()!=token)return;
        QString prevEnForLlm,prevZhForLlm;
        if(clip.final){
            // Trim 1-3 duplicated boundary words across adaptive hard-cut overlaps.
            prevEnForLlm=ctx.lastFinalEn;
            prevZhForLlm=ctx.lastFinalZh;
            QString clean=Engine::mergeOverlap(ctx.lastFinalEn,en);
            ctx.lastFinalEn=en;
            ctx.lastDraftEn.clear();
            ctx.lastDraftSeg=0;
            en=clean;
        }else{
            if(clip.segment==ctx.lastDraftSeg) en=Engine::stabilizeDraft(ctx.lastDraftEn,en);
            ctx.lastDraftSeg=clip.segment;
            ctx.lastDraftEn=en;
        }
        QString zh;
        if(clip.final && ocfg.enabled && (!isLocalLlm || localLlm.isReady())){
            PromptContext pc{prevEnForLlm,prevZhForLlm,Engine::matchingTerms(en)};
            zh=translateOnline(ocfg,en,true,2400,pc);
            if(zh.isEmpty() && isLocalLlm) localLlm.markFailed();
        }
        if(zh.isEmpty()) zh=ctx.engine.sentence(en,!clip.final,true);
        if(clip.final) ctx.lastFinalZh=zh;
        const QString dev=ctx.engine.activeDevice();
        deliver(token,[this,en,zh,dev,done=clip.final,segment=clip.segment,key]{
            Pairs rows{{en,zh}};
            if(floating){
                floating->content(rows,done,false,segment);
                if(done) floating->state(dev.startsWith("GPU")?"GPU 实时同传":"CPU 实时同传");
            }
            if(done && key==historyRevision)remember(rows,"video",true);
        });
    });
}
void Panel::listen(){
    int token=jobs.current();
    bool best=speed->currentIndex()==1;
    auto id=device->currentData().toString();
    auto accel=accelMode.load(std::memory_order_relaxed);
    jobs.push(token,Jobs::Control,[best,accel](auto& ctx){ctx.engine.setAccel(accel);ctx.engine.prepareSpeech(best);});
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
    if(previewAudioOn) stopAudioPreview();
    live=true;paused=false;
    if(!sessionClock.isValid()) sessionClock.start();
    hide();
    floating=new Float(mode==Web,styles[mode],{
        [this]{pause();},[this]{stop();},[this]{selectArea();},[this]{showHistory();},[this]{save();updateControls();},
        [this]{openGlossary();},
        [this]{previous=QImage();if(floating)floating->setScanning(true);snapshot();}
    });
    floating->place(mode==Web?region:QRect());
    if(mode==Video){
        if(engineMode==EngineMode::WebOnly) floating->state("等待网页字幕…");
        else listen();
    }
    else{
        if(!outline){
            outline=new RegionOutline();
            outline->setOnResize([this](QRect updated){
                region=updated;
                if(targetWindow && IsWindow(targetWindow)){
                    RECT wr{};
                    if(GetWindowRect(targetWindow,&wr))
                        targetOffset=QPoint(updated.left()-wr.left,updated.top()-wr.top);
                }
                previous=QImage();
                snapshot();
            });
        }
        const QString tag=targetAppName.isEmpty()?QString():QString("跟随 %1 · %2×%3 · 拖角微调").arg(targetAppName).arg(region.width()).arg(region.height());
        outline->showArea(region,tag);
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
    live=false; paused=false;selectingPending=false;targetWindow=nullptr;
    webCueActive.store(false,std::memory_order_relaxed);
    webCueAtMs.store(0,std::memory_order_relaxed);
    lastWebCueEn.clear();
    typing.stop();ticker.stop();
    jobs.cancel();
    capture=std::jthread();
    removePads();
    if(outline){outline->hide();outline->deleteLater();outline=nullptr;}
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
    bridge.stop();
    localLlm.stop();
    stopAudioPreview();
    save();stop(false);
    tray.hide();
    if(records)records->close();
    e->accept();
    qApp->quit();
}
}
