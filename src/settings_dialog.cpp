#include "dialog_chrome.h"
#include <QCheckBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStorageInfo>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>

namespace yiban {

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

    const QString appDir=QCoreApplication::applicationDirPath();
    const double freeGb=QStorageInfo(appDir).bytesAvailable()/1073741824.0;
    RoundedDialog dlg(this,darkMode,"译伴 · 组件下载");
    dlg.setStyleSheet(dialogStyleSheet());
    dlg.resize(560,400);
    auto* lay=new QVBoxLayout(&dlg);
    lay->setContentsMargins(18,14,18,16);
    lay->setSpacing(10);
    lay->addLayout(dlg.makeHeader("组件下载",QString("断点续传 · SHA-256 校验 · 可用空间 %1 GB").arg(freeGb,0,'f',1)));

    auto* status=new QLabel("选择要下载的可选组件；使用本地大模型需同时具备 llm\\llama-server.exe 运行库。");
    status->setWordWrap(true);
    status->setStyleSheet(QString("font-size:12px;color:%1;").arg(darkMode?"#93a1c4":"#5c6a88"));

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
        // Scoped #packCard selector prevents background/border leaking onto child QPushButton!
        auto* card=new QWidget;
        card->setObjectName("packCard");
        card->setStyleSheet(darkMode
            ?"#packCard{background:#1b2240;border:1px solid #2f3961;border-radius:12px;}"
            :"#packCard{background:#ffffff;border:1px solid #dfe4f4;border-radius:12px;}");
        auto* hl=new QHBoxLayout(card);
        hl->setContentsMargins(14,11,14,11);
        hl->setSpacing(12);
        const QString fullDst=appDir+"/"+pk.destRel;
        const bool installed=pk.isCudaWheel?QFileInfo::exists(appDir+"/cuda/cublas64_12.dll"):QFileInfo::exists(fullDst);
        auto* info=new QLabel(QString("<div style='font-size:13.5px;font-weight:700;color:%4;'>%1 <span style='font-weight:400;font-size:12px;color:%5;'>· ~%2 MB</span></div><div style='color:%5;font-size:11.5px;margin-top:2px;'>%3</div>")
            .arg(pk.title).arg(pk.approxMb).arg(pk.desc,darkMode?"#edf1ff":"#192847",darkMode?"#93a1c4":"#64748b"));
        info->setTextFormat(Qt::RichText);
        auto* btn=new QPushButton(installed?"✓ 已安装 · 重下":"下载");
        btn->setObjectName(installed?"installedBtn":"dlBtn");
        btn->setMinimumWidth(104);
        btn->setCursor(Qt::PointingHandCursor);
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
            req.setRawHeader("User-Agent","YiBan/3.0.0");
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
                btn->setText("✓ 已安装 · 重下");
                btn->setObjectName("installedBtn");
                btn->style()->unpolish(btn);btn->style()->polish(btn);
                setBusy(false);
                status->setText(pk.title+" 安装完成并校验通过。");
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
void Panel::openSettings(int initialTab){
    RoundedDialog dlg(this,darkMode,"译伴 · 引擎、热键与加速设置");
    dlg.setStyleSheet(dialogStyleSheet());
    dlg.resize(620,560);
    auto* lay=new QVBoxLayout(&dlg);
    lay->setContentsMargins(18,14,18,16);
    lay->setSpacing(12);
    lay->addLayout(dlg.makeHeader("引擎与偏好设置","3.0.0"));

    // Segmented 3-tab bar keeping the dialog crisp and compact (~440px instead of 643px).
    auto* tabShell=new QWidget;
    tabShell->setObjectName("dlgTabShell");
    tabShell->setStyleSheet(darkMode
        ?"#dlgTabShell{background:#1b2240;border:1px solid #2e3761;border-radius:10px;}"
        :"#dlgTabShell{background:#ebeef7;border:1px solid #dfe4f3;border-radius:10px;}");
    auto* tabRow=new QHBoxLayout(tabShell);
    tabRow->setContentsMargins(4,4,4,4);
    tabRow->setSpacing(4);
    auto* stack=new QStackedWidget;
    QPushButton* tabBtns[4]{};
    const char* tabNames[4]={"引擎与模型","同步与预设","全局快捷键","API 与插件"};
    auto setTab=[&](int idx){
        stack->setCurrentIndex(idx);
        for(int i=0;i<4;++i){
            const bool on=(i==idx);
            tabBtns[i]->setStyleSheet(on
                ?(darkMode?"QPushButton{background:#2d3461;color:#e5e1ff;border:1px solid #495291;border-radius:7px;padding:6px;font-weight:700;}"
                          :"QPushButton{background:white;color:#594df1;border:1px solid #dcd9f8;border-radius:7px;padding:6px;font-weight:700;}")
                :(darkMode?"QPushButton{background:transparent;color:#93a1c4;border:0;border-radius:7px;padding:6px;font-weight:500;}QPushButton:hover{color:#dce4ff;}"
                          :"QPushButton{background:transparent;color:#5c6a88;border:0;border-radius:7px;padding:6px;font-weight:500;}QPushButton:hover{color:#253352;}"));
        }
    };
    for(int i=0;i<4;++i){
        tabBtns[i]=new QPushButton(tabNames[i]);
        tabBtns[i]->setCursor(Qt::PointingHandCursor);
        connect(tabBtns[i],&QPushButton::clicked,&dlg,[&,i]{setTab(i);});
        tabRow->addWidget(tabBtns[i],1);
    }
    lay->addWidget(tabShell);

    // ---- Tab 0: 引擎与模型 ----
    auto* pgEngine=new QWidget;
    auto* ef=new QFormLayout(pgEngine);
    ef->setContentsMargins(4,6,4,4);
    ef->setSpacing(11);
    auto* modeBox=new StyledCombo(darkMode);
    modeBox->addItem("自动切换（有字幕网页/文件优先，无轨道按授权切声音）","auto");
    modeBox->addItem("仅网页字幕（需装插件，禁止采音）","web");
    modeBox->addItem("仅本地文件（仅绑定打开的视频，禁止系统录音）","file");
    modeBox->addItem("仅系统声音（只听设备实时语音，忽略网页/文件）","audio");
    const SyncConfig origSync=currentSyncConfig();
    modeBox->setCurrentIndex(std::max(0,modeBox->findData(SyncConfig::sourceModeKey(origSync.sourceMode))));
    ef->addRow("字幕来源",modeBox);

    auto* accelBox=new StyledCombo(darkMode);
    accelBox->addItem("自动（优先 NVIDIA GPU，不可用自动回退 CPU）","auto");
    accelBox->addItem("仅 CPU（兼容模式）","cpu");
    accelBox->setCurrentIndex(accelMode.load(std::memory_order_relaxed)==AccelMode::CpuOnly?1:0);
    ef->addRow("硬件加速",accelBox);

    const bool hasCuda=Engine::cudaReady();
    const bool llmReady=localLlm.isReady();
    const bool llmAvail=LocalLlmServer::available();
    const QString dotCol=hasCuda?(llmReady?"#10b981":"#f59e0b"):"#64748b";
    QString statusMsg=hasCuda?"NVIDIA GPU CUDA cuBLAS 就绪":"未检测到 CUDA 运行库，使用 CPU (INT8)";
    if(llmAvail) statusMsg+=llmReady?" · 本地大模型已就绪":(localLlm.isRunning()?" · 本地大模型加载中":" · 本地大模型未启动");
    auto* gpuCard=new QWidget;
    gpuCard->setObjectName("statusBanner");
    gpuCard->setStyleSheet(QString("#statusBanner{background:%1;border:1px solid %2;border-radius:9px;}")
        .arg(hasCuda?(darkMode?"#112c2b":"#ecfdf5"):(darkMode?"#1e2542":"#f1f5f9"),
             hasCuda?(darkMode?"#1e5652":"#bbf7d0"):(darkMode?"#323c66":"#e2e8f0")));
    auto* glay=new QHBoxLayout(gpuCard);
    glay->setContentsMargins(10,7,10,7);
    auto* dotLbl=new QLabel("●");
    dotLbl->setStyleSheet(QString("color:%1;font-size:11px;border:0;background:transparent;").arg(dotCol));
    auto* gpuInfo=new QLabel(statusMsg);
    gpuInfo->setWordWrap(true);
    gpuInfo->setStyleSheet(QString("font-size:12px;font-weight:600;color:%1;border:0;background:transparent;")
        .arg(hasCuda?(darkMode?"#6ee7b7":"#047857"):(darkMode?"#cbd5f2":"#475569")));
    glay->addWidget(dotLbl);
    glay->addWidget(gpuInfo,1);
    ef->addRow("运行状态",gpuCard);

    auto* transBox=new StyledCombo(darkMode);
    transBox->addItem(llmAvail?"本地大模型 Qwen2.5（地道口语，100% 离线，推荐）":"本地大模型（未检测到 llm 目录）","local_llm");
    transBox->addItem("本地轻量 Argos（低内存，100% 离线）","argos");
    transBox->addItem("自定义 OpenAI 兼容 API（可选）","custom");
    const auto curTk=translatorKind.load(std::memory_order_relaxed);
    transBox->setCurrentIndex(curTk==TranslatorKind::CustomApi?2:(curTk==TranslatorKind::LocalArgos?1:0));
    ef->addRow("译文引擎",transBox);

    auto* llmRow=new QHBoxLayout;
    llmRow->setSpacing(8);
    auto* llmModelBox=new StyledCombo(darkMode);
    const QStringList models=LocalLlmServer::availableModels();
    if(models.isEmpty()){
        llmModelBox->addItem("未检测到 .gguf 模型",QString());
        llmModelBox->setEnabled(false);
    }else{
        for(const auto& m:models){
            const QString pretty=formatModelDisplay(m);
            const QFileInfo fi(LocalLlmServer::findModel(m));
            const QString labelText=fi.exists()?QString("%1  (%2 GB)").arg(pretty).arg(fi.size()/1073741824.0,0,'f',1):pretty;
            llmModelBox->addItem(labelText,m);
        }
        int idx=llmModelBox->findData(preferredLlmModel);
        if(idx>=0) llmModelBox->setCurrentIndex(idx);
    }
    auto* dlInline=new QPushButton("下载组件");dlInline->setObjectName("sec");
    dlInline->setCursor(Qt::PointingHandCursor);
    connect(dlInline,&QPushButton::clicked,&dlg,[this]{openDownloader();});
    llmRow->addWidget(llmModelBox,1);
    llmRow->addWidget(dlInline);
    ef->addRow("模型档位",llmRow);

    auto* llmTextCheck=new QCheckBox("文本翻译与网页框选 OCR 也使用本地大模型润色（更自然，稍慢）");
    llmTextCheck->setChecked(llmForText.load(std::memory_order_relaxed));
    ef->addRow(QString(),llmTextCheck);

    const int prevIdleWidth=std::clamp(styles[0].idleWidth,80,220);
    auto* islandRow=new QHBoxLayout;
    islandRow->setSpacing(10);
    auto* islandSlider=new QSlider(Qt::Horizontal);
    islandSlider->setRange(80,220);
    islandSlider->setValue(prevIdleWidth);
    islandSlider->setCursor(Qt::PointingHandCursor);
    islandSlider->setToolTip("调整字幕灵动岛未展开时的静息宽度（80–220 px）");
    islandSlider->setStyleSheet(QString(
        "QSlider{border:0;background:transparent;height:20px;}"
        "QSlider::groove:horizontal{height:4px;border-radius:2px;background:%1;}"
        "QSlider::sub-page:horizontal{height:4px;border-radius:2px;background:#6c63ff;}"
        "QSlider::handle:horizontal{width:14px;height:14px;margin:-5px 0;border-radius:7px;background:#ffffff;border:1.5px solid #6c63ff;}")
        .arg(darkMode?"#333f6b":"#d8dff2"));
    auto* islandVal=new QLabel(QString("%1 px").arg(prevIdleWidth));
    islandVal->setFixedWidth(48);
    islandVal->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
    islandVal->setStyleSheet(QString("font-size:12px;font-weight:600;color:%1;").arg(darkMode?"#c9d3f2":"#334155"));
    connect(islandSlider,&QSlider::valueChanged,&dlg,[this,islandVal](int v){
        islandVal->setText(QString("%1 px").arg(v));
        styles[0].idleWidth=v;
        if(floating) floating->syncIdleWidth();
    });
    islandRow->addWidget(islandSlider,1);
    islandRow->addWidget(islandVal,0);
    ef->addRow("灵动岛宽度",islandRow);
    stack->addWidget(pgEngine);

    // ---- Tab 1: 同步与预设 (all 16 SyncConfig controls, scrollable, with unit/range/step/reset) ----
    SyncConfig draftSync=origSync;
    auto* syncScroll=new QScrollArea;
    syncScroll->setWidgetResizable(true);
    syncScroll->setFrameShape(QFrame::NoFrame);
    syncScroll->setStyleSheet("QScrollArea{background:transparent;border:0;}");
    auto* pgSync=new QWidget;
    pgSync->setStyleSheet("background:transparent;");
    auto* sv=new QVBoxLayout(pgSync);
    sv->setContentsMargins(4,4,8,6);
    sv->setSpacing(9);

    auto* presetRow=new QHBoxLayout;
    auto* pLbl=new QLabel("速度预设");
    pLbl->setStyleSheet("font-weight:700;font-size:12.5px;");
    auto* dlgPreset=new StyledCombo(darkMode);
    dlgPreset->addItem("跟读优先（快 · 320 ms · 1次确认 · 关精修）","follow");
    dlgPreset->addItem("均衡（快 · 384 ms · 2次确认 · 开精修）","balanced");
    dlgPreset->addItem("稳定优先（精 · 448 ms · 3次确认 · 开精修）","stable");
    dlgPreset->addItem("自定义","custom");
    auto* resetPageBtn=new QPushButton("恢复本页默认");resetPageBtn->setObjectName("sec");
    presetRow->addWidget(pLbl);presetRow->addWidget(dlgPreset,1);presetRow->addWidget(resetPageBtn);
    sv->addLayout(presetRow);

    auto* finalWarn=new QWidget;
    finalWarn->setStyleSheet(darkMode?"background:#352714;border:1px solid #6b4c1d;border-radius:8px;"
                                     :"background:#fffbeb;border:1px solid #fde68a;border-radius:8px;");
    auto* fwl=new QHBoxLayout(finalWarn);fwl->setContentsMargins(10,6,10,6);
    auto* fwTxt=new QLabel("仅定稿已开启：需要等句末，实时首译指标不适用。");
    fwTxt->setWordWrap(true);
    fwTxt->setStyleSheet(QString("font-size:11.5px;border:0;background:transparent;color:%1;").arg(darkMode?"#fcd34d":"#92400e"));
    auto* restoreDraftBtn=new QPushButton("恢复暂译");restoreDraftBtn->setObjectName("sec");
    fwl->addWidget(fwTxt,1);fwl->addWidget(restoreDraftBtn);
    sv->addWidget(finalWarn);

    auto makeSection=[&](const QString& title){
        auto* grp=new QGroupBox(title);
        grp->setStyleSheet(QString("QGroupBox{font-weight:700;font-size:12px;color:%1;border:1px solid %2;border-radius:9px;margin-top:8px;padding:10px 8px 6px;}QGroupBox::title{subcontrol-origin:margin;left:10px;padding:0 4px;}")
            .arg(darkMode?"#c5cff2":"#334155",darkMode?"#2f3961":"#dfe4f4"));
        auto* fl=new QFormLayout(grp);fl->setSpacing(7);
        sv->addWidget(grp);
        return fl;
    };
    auto makeSpinSlider=[&](QFormLayout* fl,const QString& label,int minV,int maxV,int step,int defV,const QString& suffix,int* target,std::function<void()> onChange={}){
        auto* w=new QWidget;
        auto* h=new QHBoxLayout(w);h->setContentsMargins(0,0,0,0);h->setSpacing(6);
        auto* sl=new QSlider(Qt::Horizontal);
        sl->setRange(minV,maxV);sl->setSingleStep(step);sl->setPageStep(step);
        auto* sp=new QSpinBox;
        sp->setRange(minV,maxV);sp->setSingleStep(step);sp->setSuffix(suffix);sp->setMinimumWidth(86);
        auto* rst=new QPushButton("重置");rst->setObjectName("resetBtn");rst->setFixedWidth(52);
        int init=SyncConfig::snapInt(*target,minV,maxV,step);
        sl->setValue(init);sp->setValue(init);
        connect(sl,&QSlider::valueChanged,&dlg,[sp,minV,maxV,step,target,onChange](int v){
            int sn=SyncConfig::snapInt(v,minV,maxV,step);
            if(sp->value()!=sn){sp->blockSignals(true);sp->setValue(sn);sp->blockSignals(false);}
            *target=sn;
            if(onChange) onChange();
        });
        connect(sp,qOverload<int>(&QSpinBox::valueChanged),&dlg,[sl,minV,maxV,step,target,onChange](int v){
            int sn=SyncConfig::snapInt(v,minV,maxV,step);
            if(sl->value()!=sn){sl->blockSignals(true);sl->setValue(sn);sl->blockSignals(false);}
            *target=sn;
            if(onChange) onChange();
        });
        connect(rst,&QPushButton::clicked,&dlg,[sp,defV]{sp->setValue(defV);});
        h->addWidget(sl,1);h->addWidget(sp);h->addWidget(rst);
        fl->addRow(label,w);
        return sp;
    };

    auto* fSrc=makeSection("来源与接管");
    auto* chkFallback=new QCheckBox("桌面主动启动自动模式且无轨道时，允许系统声音接管");
    chkFallback->setChecked(draftSync.allowAudioFallback);
    fSrc->addRow(chkFallback);

    auto* fRec=makeSection("录播预译");
    auto* spTrackAhead=makeSpinSlider(fRec,"有字幕提前翻译",5,120,5,45," 秒",&draftSync.trackAheadSec);
    auto* spAudioAhead=makeSpinSlider(fRec,"无字幕提前识别",5,60,5,20," 秒",&draftSync.audioAheadSec);
    auto* spStartupWait=makeSpinSlider(fRec,"文件开场最多等待",0,10,1,3," 秒",&draftSync.startupWaitSec);

    auto* fLive=makeSection("实时语音（下个语音段生效）");
    auto* chkPrecise=new QCheckBox("精细识别（small.en，更准但更慢；关为 base.en）");
    chkPrecise->setChecked(draftSync.precise);
    fLive->addRow(chkPrecise);
    QSpinBox *spDraftMs=nullptr, *spConf=nullptr;
    auto* chkRefine=new QCheckBox("空闲时精修本地定稿（单在途 ≤ 2400 ms，忙时自动跳过）");
    chkRefine->setChecked(draftSync.refine);
    auto syncDlgPresetDisplay=[&]{
        SpeedPreset p=draftSync.preset();
        dlgPreset->blockSignals(true);
        dlgPreset->setCurrentIndex(p==SpeedPreset::FollowFirst?0:(p==SpeedPreset::Balanced?1:(p==SpeedPreset::StableFirst?2:3)));
        dlgPreset->blockSignals(false);
    };
    spDraftMs=makeSpinSlider(fLive,"暂译更新间隔",256,768,64,384," ms",&draftSync.draftIntervalMs,syncDlgPresetDisplay);
    spConf=makeSpinSlider(fLive,"关键内容确认次数",1,3,1,2," 次",&draftSync.confirmations,syncDlgPresetDisplay);
    fLive->addRow(chkRefine);

    auto* fBuf=makeSection("同步观看（仅可控实时音画生效）");
    auto* bufModeBox=new StyledCombo(darkMode);
    bufModeBox->addItem("关闭（实际延迟 0 ms）","off");
    bufModeBox->addItem("固定缓冲（按下方目标延迟）","fixed");
    bufModeBox->addItem("自适应缓冲（初始值，按 P95+200 ms 微调）","adaptive");
    bufModeBox->setCurrentIndex(std::max(0,bufModeBox->findData(SyncConfig::bufferModeKey(draftSync.bufferMode))));
    fBuf->addRow("音画缓冲方式",bufModeBox);
    auto* spBufferMs=makeSpinSlider(fBuf,"音画缓冲时长",500,5000,250,2000," ms",&draftSync.bufferMs);
    auto* chkMeeting=new QCheckBox("本次会议模式（会话开关，强制零缓冲零起播等待，不写入偏好）");
    chkMeeting->setChecked(draftSync.meetingMode);
    fBuf->addRow(chkMeeting);
    auto syncBufEnabled=[&]{
        const bool canBuf=(bufModeBox->currentData().toString()!="off") && !chkMeeting->isChecked();
        spBufferMs->setEnabled(canBuf);
        spBufferMs->setToolTip(chkMeeting->isChecked()?"本次会议模式已强制缓冲为 0":(bufModeBox->currentData().toString()=="off"?"缓冲方式为关闭，实际为 0":"仅对可控实时音画生效"));
    };
    connect(bufModeBox,&QComboBox::currentIndexChanged,&dlg,syncBufEnabled);
    connect(chkMeeting,&QCheckBox::toggled,&dlg,syncBufEnabled);
    syncBufEnabled();

    auto* fDisp=makeSection("字幕显示（立即生效）");
    auto* spOffset=makeSpinSlider(fDisp,"字幕时间偏移",-2000,2000,50,0," ms",&draftSync.offsetMs);
    spOffset->setToolTip("负数提前，正数延后；仅对有呈现时间轴的内容生效");
    auto* chkFinalOnly=new QCheckBox("仅显示定稿（跳过实时暂译，需等句末）");
    chkFinalOnly->setChecked(draftSync.finalOnly);
    auto* chkTwoLine=new QCheckBox("双行保留上句");
    chkTwoLine->setChecked(draftSync.twoLine);
    auto* spPrevHold=makeSpinSlider(fDisp,"上句最多保留",0,5000,250,2000," ms",&draftSync.previousHoldMs);
    auto* chkBilingual=new QCheckBox("显示中英双语（关则主行仅中文；次行始终仅中文）");
    chkBilingual->setChecked(draftSync.bilingual);
    fDisp->addRow(chkFinalOnly);
    fDisp->addRow(chkTwoLine);
    fDisp->addRow(chkBilingual);
    finalWarn->setVisible(chkFinalOnly->isChecked());
    connect(chkFinalOnly,&QCheckBox::toggled,&dlg,[finalWarn](bool on){finalWarn->setVisible(on);});
    connect(restoreDraftBtn,&QPushButton::clicked,&dlg,[chkFinalOnly]{chkFinalOnly->setChecked(false);});

    connect(chkFallback,&QCheckBox::toggled,&dlg,[&](bool on){draftSync.allowAudioFallback=on;});
    connect(chkPrecise,&QCheckBox::toggled,&dlg,[&](bool on){draftSync.precise=on;syncDlgPresetDisplay();});
    connect(chkRefine,&QCheckBox::toggled,&dlg,[&](bool on){draftSync.refine=on;syncDlgPresetDisplay();});
    connect(dlgPreset,&QComboBox::currentIndexChanged,&dlg,[&]{
        const QString k=dlgPreset->currentData().toString();
        if(k=="custom") return;
        if(k=="follow") draftSync.applyPreset(SpeedPreset::FollowFirst);
        else if(k=="balanced") draftSync.applyPreset(SpeedPreset::Balanced);
        else if(k=="stable") draftSync.applyPreset(SpeedPreset::StableFirst);
        chkPrecise->blockSignals(true);chkPrecise->setChecked(draftSync.precise);chkPrecise->blockSignals(false);
        chkRefine->blockSignals(true);chkRefine->setChecked(draftSync.refine);chkRefine->blockSignals(false);
        spDraftMs->setValue(draftSync.draftIntervalMs);
        spConf->setValue(draftSync.confirmations);
    });
    connect(resetPageBtn,&QPushButton::clicked,&dlg,[&]{
        SyncConfig def;
        draftSync=def;
        draftSync.meetingMode=chkMeeting->isChecked();
        chkFallback->setChecked(def.allowAudioFallback);
        spTrackAhead->setValue(def.trackAheadSec);
        spAudioAhead->setValue(def.audioAheadSec);
        spStartupWait->setValue(def.startupWaitSec);
        chkPrecise->setChecked(def.precise);
        spDraftMs->setValue(def.draftIntervalMs);
        spConf->setValue(def.confirmations);
        chkRefine->setChecked(def.refine);
        bufModeBox->setCurrentIndex(bufModeBox->findData(SyncConfig::bufferModeKey(def.bufferMode)));
        spBufferMs->setValue(def.bufferMs);
        spOffset->setValue(def.offsetMs);
        chkFinalOnly->setChecked(def.finalOnly);
        chkTwoLine->setChecked(def.twoLine);
        spPrevHold->setValue(def.previousHoldMs);
        chkBilingual->setChecked(def.bilingual);
        syncDlgPresetDisplay();
        syncBufEnabled();
    });
    syncDlgPresetDisplay();
    sv->addStretch();
    syncScroll->setWidget(pgSync);
    stack->addWidget(syncScroll);

    // ---- Tab 1: 全局快捷键 (2×2 compact grid) ----
    auto* pgKeys=new QWidget;
    auto* kv=new QVBoxLayout(pgKeys);
    kv->setContentsMargins(4,10,4,4);
    kv->setSpacing(12);
    auto* kgrid=new QGridLayout;
    kgrid->setHorizontalSpacing(14);
    kgrid->setVerticalSpacing(12);
    QKeySequenceEdit* hkEdits[4]{};
    const char* hkLabels[4]={"视频翻译","框选区域","暂停 / 继续","停止并返回"};
    const char* hkDef[4]={"Ctrl+F8","Ctrl+F9","Ctrl+F10","Ctrl+F11"};
    for(int k=0;k<4;++k){
        auto* cell=new QVBoxLayout;
        cell->setSpacing(4);
        auto* lbl=new QLabel(hkLabels[k]);
        lbl->setStyleSheet(QString("font-size:12px;font-weight:600;color:%1;").arg(darkMode?"#a8b6d9":"#4d5c7d"));
        hkEdits[k]=new QKeySequenceEdit(QKeySequence::fromString(hotkeySeqs[k],QKeySequence::PortableText));
        hkEdits[k]->setClearButtonEnabled(true);
        cell->addWidget(lbl);
        cell->addWidget(hkEdits[k]);
        kgrid->addLayout(cell,k/2,k%2);
    }
    kv->addLayout(kgrid);
    auto* kfoot=new QHBoxLayout;
    auto* ktip=new QLabel("点击输入框直接按下新组合键即可修改（冲突会在托盘提示）。");
    ktip->setWordWrap(true);
    ktip->setStyleSheet(QString("font-size:11.5px;color:%1;").arg(darkMode?"#8e9cbe":"#6f7d9b"));
    auto* resetKeys=new QPushButton("恢复默认");resetKeys->setObjectName("sec");
    resetKeys->setCursor(Qt::PointingHandCursor);
    connect(resetKeys,&QPushButton::clicked,&dlg,[&]{
        for(int k=0;k<4;++k) hkEdits[k]->setKeySequence(QKeySequence::fromString(hkDef[k],QKeySequence::PortableText));
    });
    kfoot->addWidget(ktip,1);
    kfoot->addWidget(resetKeys);
    kv->addLayout(kfoot);
    kv->addStretch();
    stack->addWidget(pgKeys);

    // ---- Tab 2: API 与浏览器插件 ----
    auto* pgApi=new QWidget;
    auto* av=new QVBoxLayout(pgApi);
    av->setContentsMargins(4,6,4,4);
    av->setSpacing(11);
    auto* af=new QFormLayout;
    af->setSpacing(9);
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
    af->addRow("API 地址",urlEdit);
    af->addRow("API Key",keyEdit);
    af->addRow("模型名",modelEdit);
    av->addLayout(af);
    auto* apiHint=new QLabel("提示：如需启用自定义 API，请在「引擎与模型」页将译文引擎切换为自定义 API。");
    apiHint->setWordWrap(true);
    apiHint->setStyleSheet(QString("font-size:11.5px;color:%1;").arg(darkMode?"#8e9cbe":"#6f7d9b"));
    av->addWidget(apiHint);

    const bool bridgeOn=bridge.listening();
    const bool cueOn=webCueActive.load(std::memory_order_relaxed);
    const QString extStatus=bridgeOn
        ?QString("本地服务已监听 127.0.0.1:%1%2").arg(bridge.port()).arg(cueOn?" · 已收到网页字幕":" · 等待插件连接")
        :QString("本地服务端口 18432 未启动（可能被占用）");
    auto* extCard=new QWidget;
    extCard->setObjectName("extCard");
    extCard->setStyleSheet(darkMode
        ?"#extCard{background:#1b2240;border:1px solid #2f3a66;border-radius:10px;}"
        :"#extCard{background:#eef2ff;border:1px solid #d8dff8;border-radius:10px;}");
    auto* el=new QHBoxLayout(extCard);
    el->setContentsMargins(12,10,12,10);
    auto* edot=new QLabel("●");
    edot->setStyleSheet(QString("color:%1;font-size:11px;border:0;background:transparent;").arg(bridgeOn?(cueOn?"#10b981":"#3b82f6"):"#ef4444"));
    auto* extBox=new QLabel(QString("<b>浏览器 0 延迟插件</b>（YouTube / B站 / TED / Coursera / VTT）<br/>%1<br/><span style='color:%2;'>安装：扩展页 → 开发者模式 → 加载已解压的扩展程序 →「浏览器插件」目录</span>")
        .arg(extStatus,darkMode?"#93a1c4":"#5c6a88"));
    extBox->setTextFormat(Qt::RichText);
    extBox->setWordWrap(true);
    extBox->setStyleSheet("font-size:11.5px;border:0;background:transparent;");
    el->addWidget(edot,0,Qt::AlignTop);
    el->addWidget(extBox,1);
    av->addWidget(extCard);
    av->addStretch();
    stack->addWidget(pgApi);

    lay->addWidget(stack,1);
    setTab(std::clamp(initialTab,0,3));

    auto syncOnlineFields=[&]{
        bool on=transBox->currentData().toString()=="custom";
        urlEdit->setEnabled(on);keyEdit->setEnabled(on);modelEdit->setEnabled(on);
        apiHint->setVisible(!on);
        llmModelBox->setEnabled(transBox->currentData().toString()=="local_llm" && !models.isEmpty());
    };
    syncOnlineFields();
    connect(transBox,&QComboBox::currentIndexChanged,&dlg,syncOnlineFields);

    auto* row=new QHBoxLayout;
    auto* openExt=new QPushButton("打开插件目录");openExt->setObjectName("sec");
    openExt->setCursor(Qt::PointingHandCursor);
    connect(openExt,&QPushButton::clicked,&dlg,[]{
        const QString base=QCoreApplication::applicationDirPath();
        QString dir=base+"/浏览器插件";
        if(!QDir(dir).exists()) dir=base+"/../extension";
        if(!QDir(dir).exists()) dir=QDir::current().absoluteFilePath("extension");
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    auto* cancel=new QPushButton("取消");cancel->setObjectName("sec");
    auto* ok=new QPushButton("保存设置");
    row->addWidget(openExt);row->addStretch();row->addWidget(cancel);row->addWidget(ok);
    lay->addLayout(row);
    connect(cancel,&QPushButton::clicked,&dlg,&QDialog::reject);
    connect(ok,&QPushButton::clicked,&dlg,&QDialog::accept);
    if(dlg.exec()==QDialog::Accepted){
        const QString m=modeBox->currentData().toString();
        draftSync.sourceMode=SyncConfig::parseSourceMode(m);
        draftSync.allowAudioFallback=chkFallback->isChecked();
        draftSync.trackAheadSec=spTrackAhead->value();
        draftSync.audioAheadSec=spAudioAhead->value();
        draftSync.startupWaitSec=spStartupWait->value();
        draftSync.precise=chkPrecise->isChecked();
        draftSync.draftIntervalMs=spDraftMs->value();
        draftSync.confirmations=spConf->value();
        draftSync.refine=chkRefine->isChecked();
        draftSync.bufferMode=SyncConfig::parseBufferMode(bufModeBox->currentData().toString());
        draftSync.bufferMs=spBufferMs->value();
        draftSync.offsetMs=spOffset->value();
        draftSync.finalOnly=chkFinalOnly->isChecked();
        draftSync.twoLine=chkTwoLine->isChecked();
        draftSync.previousHoldMs=spPrevHold->value();
        draftSync.bilingual=chkBilingual->isChecked();
        draftSync.meetingMode=chkMeeting->isChecked();

        const auto newAm=accelBox->currentData().toString()=="cpu"?AccelMode::CpuOnly:AccelMode::Auto;
        const QString tk=transBox->currentData().toString();
        auto newTk=tk=="custom"?TranslatorKind::CustomApi:(tk=="argos"?TranslatorKind::LocalArgos:TranslatorKind::LocalLlm);
        if(newTk==TranslatorKind::LocalLlm && !LocalLlmServer::available())
            newTk=TranslatorKind::LocalArgos;
        const QString newModel=llmModelBox->currentData().toString();
        const bool modelChanged=(newModel!=preferredLlmModel);
        preferredLlmModel=newModel;
        llmForText.store(llmTextCheck->isChecked(),std::memory_order_relaxed);
        styles[0].idleWidth=std::clamp(islandSlider->value(),80,220);
        if(floating) floating->syncIdleWidth();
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
        syncLocalLlm(modelChanged);
        jobs.push(jobs.current(),Jobs::Control,[a=newAm](auto& ctx){ctx.engine.setAccel(a);});
        applySyncConfig(draftSync,true);
        if(hint) hint->setText("已保存同步、引擎、热键与加速设置");
    }else{
        styles[0].idleWidth=prevIdleWidth;
        if(floating) floating->syncIdleWidth();
    }
}

} // namespace yiban
