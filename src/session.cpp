#include "dialog_chrome.h"
#include <QApplication>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QClipboard>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QKeySequenceEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressBar>
#include <QRegularExpression>
#include <QSlider>
#include <QStackedWidget>
#include <QStorageInfo>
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
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QScrollArea>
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
static QString uiCheckPng(bool dark) {
    const QString path = QDir::tempPath().replace('\\','/') + (dark ? "/yiban_ui_check_v1.png" : "/yiban_ui_check_v1.png");
    if (!QFileInfo::exists(path)) {
        QImage img(32, 32, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(Qt::white, 4.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPolygonF poly;
        poly << QPointF(7.0, 17.0) << QPointF(13.0, 23.0) << QPointF(25.0, 9.5);
        p.drawPolyline(poly);
        p.end();
        img.save(path, "PNG");
    }
    return path;
}
static QString uiSpinArrowPng(bool up, bool dark) {
    const QString path = QDir::tempPath().replace('\\','/') + QString("/yiban_ui_spin_%1_%2_v1.png").arg(up ? "up" : "dn", dark ? "dk" : "lt");
    if (!QFileInfo::exists(path)) {
        QImage img(20, 12, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QColor col(dark ? "#c5d0f2" : "#4c5a7a");
        p.setPen(QPen(col, 2.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPolygonF poly;
        if (up) poly << QPointF(4.0, 8.5) << QPointF(10.0, 3.0) << QPointF(16.0, 8.5);
        else poly << QPointF(4.0, 3.5) << QPointF(10.0, 9.0) << QPointF(16.0, 3.5);
        p.drawPolyline(poly);
        p.end();
        img.save(path, "PNG");
    }
    return path;
}
QString Panel::dialogStyleSheet() const {
    const QString checkRule = QString("image:url(%1);").arg(uiCheckPng(darkMode));
    const QString upSvg = uiSpinArrowPng(true, darkMode);
    const QString downSvg = uiSpinArrowPng(false, darkMode);
    if(darkMode){
        return QString(
               "QDialog{background:transparent;color:#e6ecff;}"
               "QLabel{background:transparent;border:0;color:#dce4ff;}"
               "QComboBox,QLineEdit,QKeySequenceEdit,QPlainTextEdit,QSpinBox{background:#1b2240;color:#eef2ff;border:1px solid #303963;border-radius:8px;padding:5px 9px;font-size:13px;}"
               "QSpinBox{padding-right:22px;}"
               "QSpinBox::up-button,QSpinBox::down-button{subcontrol-origin:border;width:20px;border:0;background:transparent;border-radius:4px;}"
               "QSpinBox::up-button:hover,QSpinBox::down-button:hover{background:#2d3761;}"
               "QSpinBox::up-arrow{image:url(%2);width:10px;height:6px;}"
               "QSpinBox::down-arrow{image:url(%3);width:10px;height:6px;}"
               "QSlider{border:0;background:transparent;height:20px;}"
               "QSlider::groove:horizontal{height:4px;border-radius:2px;background:#333f6b;border:0;}"
               "QSlider::sub-page:horizontal{height:4px;border-radius:2px;background:#746bff;border:0;}"
               "QSlider::handle:horizontal{width:14px;height:14px;margin:-5px 0;border-radius:7px;background:#ffffff;border:2px solid #746bff;}"
               "QComboBox{padding-right:28px;}"
               "QComboBox:hover,QLineEdit:hover,QKeySequenceEdit:hover,QSpinBox:hover{border-color:#445187;}"
               "QComboBox:focus,QLineEdit:focus,QPlainTextEdit:focus,QKeySequenceEdit:focus,QSpinBox:focus{border-color:#8077ff;}"
               "QComboBox:disabled,QLineEdit:disabled,QSpinBox:disabled{background:#151b32;color:#5f6d91;border-color:#242c4c;}"
               "QComboBox::drop-down{border:none;width:26px;background:transparent;}"
               "QComboBox::down-arrow{width:0;height:0;}"
               "QComboBox QAbstractItemView{selection-background-color:#5f55ea;selection-color:white;background:#1c223f;color:#e6ecff;border:1px solid #343f6e;outline:0;}"
               "QCheckBox{font-size:12.5px;color:#d6def7;spacing:8px;background:transparent;}"
               "QCheckBox::indicator{width:16px;height:16px;border-radius:5px;border:1.5px solid #495787;background:#1b2240;}"
               "QCheckBox::indicator:hover{border-color:#8880ff;}"
               "QCheckBox::indicator:checked{background:#6558f5;border-color:#7d72ff;%1}"
               "QPushButton{background:#6558f5;color:white;border:0;border-radius:8px;padding:7px 14px;font-size:12.5px;font-weight:600;}"
               "QPushButton:hover{background:#7367fa;}"
               "QPushButton:disabled{background:#242b4d;color:#627094;}"
               "QPushButton#sec,QPushButton#cancel{background:#252d50;color:#d0daf5;border:1px solid #323c69;}"
               "QPushButton#sec:hover,QPushButton#cancel:hover{background:#2e3761;}"
               "QPushButton#resetBtn{background:#252d50;color:#d0daf5;border:1px solid #323c69;border-radius:7px;padding:4px 6px;font-size:11.5px;font-weight:600;}"
               "QPushButton#resetBtn:hover{background:#2e3761;}"
               "QPushButton#installedBtn{background:#122e2b;color:#6ee7b7;border:1px solid #205751;}"
               "QPushButton#installedBtn:hover{background:#173b37;}"
               "QProgressBar{border:1px solid #303963;border-radius:7px;background:#181f3a;color:#eef2ff;text-align:center;height:18px;font-size:11px;}"
               "QProgressBar::chunk{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #6558f5,stop:1 #14b8a6);border-radius:6px;}").arg(checkRule,upSvg,downSvg);
    }
    return QString(
           "QDialog{background:transparent;color:#1d2a49;}"
           "QLabel{background:transparent;border:0;color:#1d2a49;}"
           "QComboBox,QLineEdit,QKeySequenceEdit,QPlainTextEdit,QSpinBox{background:white;color:#1d2a49;border:1px solid #d7ddf0;border-radius:8px;padding:5px 9px;font-size:13px;}"
           "QSpinBox{padding-right:22px;}"
           "QSpinBox::up-button,QSpinBox::down-button{subcontrol-origin:border;width:20px;border:0;background:transparent;border-radius:4px;}"
           "QSpinBox::up-button:hover,QSpinBox::down-button:hover{background:#eceffa;}"
           "QSpinBox::up-arrow{image:url(%2);width:10px;height:6px;}"
           "QSpinBox::down-arrow{image:url(%3);width:10px;height:6px;}"
           "QSlider{border:0;background:transparent;height:20px;}"
           "QSlider::groove:horizontal{height:4px;border-radius:2px;background:#d8dff2;border:0;}"
           "QSlider::sub-page:horizontal{height:4px;border-radius:2px;background:#594df1;border:0;}"
           "QSlider::handle:horizontal{width:14px;height:14px;margin:-5px 0;border-radius:7px;background:#ffffff;border:2px solid #594df1;}"
           "QComboBox{padding-right:28px;}"
           "QComboBox:hover,QLineEdit:hover,QKeySequenceEdit:hover,QSpinBox:hover{border-color:#bec8e8;}"
           "QComboBox:focus,QLineEdit:focus,QPlainTextEdit:focus,QKeySequenceEdit:focus,QSpinBox:focus{border-color:#6f64f2;}"
           "QComboBox:disabled,QLineEdit:disabled,QSpinBox:disabled{background:#eef1f9;color:#93a0bd;border-color:#e2e7f4;}"
           "QComboBox::drop-down{border:none;width:26px;background:transparent;}"
           "QComboBox::down-arrow{width:0;height:0;}"
           "QComboBox QAbstractItemView{selection-background-color:#5a51e1;selection-color:white;background:white;color:#243054;border:1px solid #d5dcf2;outline:0;}"
           "QCheckBox{font-size:12.5px;color:#2a3759;spacing:8px;background:transparent;}"
           "QCheckBox::indicator{width:16px;height:16px;border-radius:5px;border:1.5px solid #c3cce6;background:white;}"
           "QCheckBox::indicator:hover{border-color:#6a5ef0;}"
           "QCheckBox::indicator:checked{background:#594df1;border-color:#594df1;%1}"
           "QPushButton{background:#594df1;color:white;border:0;border-radius:8px;padding:7px 14px;font-size:12.5px;font-weight:600;}"
           "QPushButton:hover{background:#4c41dc;}"
           "QPushButton:disabled{background:#e7ebf7;color:#9aa7c4;}"
           "QPushButton#sec,QPushButton#cancel{background:#e9ecf8;color:#39486b;border:1px solid #dbe0f2;}"
           "QPushButton#sec:hover,QPushButton#cancel:hover{background:#dfe4f4;}"
           "QPushButton#resetBtn{background:#e9ecf8;color:#39486b;border:1px solid #dbe0f2;border-radius:7px;padding:4px 6px;font-size:11.5px;font-weight:600;}"
           "QPushButton#resetBtn:hover{background:#dfe4f4;}"
           "QPushButton#installedBtn{background:#ecfdf5;color:#047857;border:1px solid #a7f3d0;}"
           "QPushButton#installedBtn:hover{background:#d1fae5;}"
           "QProgressBar{border:1px solid #d5dcf2;border-radius:7px;background:white;color:#1d2a49;text-align:center;height:18px;font-size:11px;}"
           "QProgressBar::chunk{background:qlineargradient(x1:0,y1:0,x2:1,y2:0,stop:0 #594df1,stop:1 #14b8a6);border-radius:6px;}").arg(checkRule,upSvg,downSvg);
}
void Panel::openOpacityPopup(){
    if(!opacityBtn) return;
    auto* pop=new QWidget(nullptr,Qt::Popup|Qt::FramelessWindowHint);
    pop->setObjectName("opacityPop");
    pop->setAttribute(Qt::WA_DeleteOnClose);
    pop->setFixedSize(222,68);
    // Scoped #opacityPop selector prevents border/background leaking onto QSlider!
    pop->setStyleSheet(darkMode
        ?"#opacityPop{background:#1b2240;border:1px solid #394473;border-radius:12px;}"
        :"#opacityPop{background:#ffffff;border:1px solid #d6dcef;border-radius:12px;}");
    auto* lay=new QVBoxLayout(pop);
    lay->setContentsMargins(13,9,13,9);
    lay->setSpacing(5);
    auto* top=new QHBoxLayout;
    auto* ttl=new QLabel("字幕背景不透明度");
    ttl->setStyleSheet(QString("border:0;background:transparent;font-size:11.5px;font-weight:600;color:%1;").arg(darkMode?"#dce4ff":"#192847"));
    auto* val=new QLabel(QString("%1%").arg(styles[0].opacity));
    val->setStyleSheet(QString("border:0;background:transparent;font-size:12px;font-weight:700;color:%1;").arg(darkMode?"#a8a0ff":"#594df1"));
    top->addWidget(ttl);top->addStretch();top->addWidget(val);
    auto* slider=new QSlider(Qt::Horizontal);
    slider->setRange(45,100);
    slider->setValue(styles[0].opacity);
    slider->setStyleSheet(QString("QSlider{border:0;background:transparent;}QSlider::groove:horizontal{height:5px;border-radius:3px;background:%1;border:0;}QSlider::sub-page:horizontal{background:%2;border-radius:3px;border:0;}QSlider::handle:horizontal{width:14px;height:14px;margin:-5px 0;border-radius:7px;background:white;border:2px solid %2;}")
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
    if(device){device->setStyleSheet(cCss);polishCombo(device,darkMode);}
    if(speed){speed->setStyleSheet(cCss);polishCombo(speed,darkMode);}
    if(period){period->setStyleSheet(cCss);polishCombo(period,darkMode);}
    if(sourceBox){sourceBox->setStyleSheet(cCss);polishCombo(sourceBox,darkMode);}
    if(presetBox){presetBox->setStyleSheet(cCss);polishCombo(presetBox,darkMode);}
    // Apply unified rounded QMenu, QToolTip, and slim QScrollBar globally (tray menu, edit menus, tooltips, lists).
    qApp->setStyleSheet(globalPopupStyle(darkMode));
    menu.setWindowFlags(menu.windowFlags()|Qt::FramelessWindowHint|Qt::NoDropShadowWindowHint);
    menu.setAttribute(Qt::WA_TranslucentBackground);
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
            txt=prefix+"待机按需";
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
    const auto cfg=currentSyncConfig();
    const bool wantLlm=(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm) && LocalLlmServer::available();
    const bool needNow=forceRestart || (live && cfg.refine) || (mode==Text && llmForText.load(std::memory_order_relaxed));
    if(wantLlm && needNow){
        localLlm.touchActivity();
        if(forceRestart || !localLlm.isRunning()) localLlm.start(18433);
    }else if(!wantLlm){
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
        [this](const WebCue& cue){ handleWebCue(cue); },
        [this](const QString& sourceId, uint64_t epoch){ handleWebClear(sourceId, epoch); },
        [this](QStringList lines, bool urgent, std::function<void(QStringList)> reply){
            // Separate urgent current-cue lane from 8-line background batch lane so current cues never queue behind slow batches.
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
            Jobs& targetLane = urgent ? bridgeFastJobs : bridgeJobs;
            const int token=targetLane.current();
            auto tcfg=activeTranslatorConfig();
            const bool isLocalLlm=(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm);
            // Urgent current-cue fast path uses local Argos directly when slow LLM is busy or unavailable.
            targetLane.push(token,Jobs::Control,[lines=std::move(lines),urgent,guard,tcfg,isLocalLlm,this](Jobs::Context& ctx){
                QStringList out;out.reserve(int(lines.size()));
                bool useLlm=!urgent && tcfg.enabled;
                if(useLlm && isLocalLlm){
                    localLlm.touchActivity();
                    if(!localLlm.isReady()){
                        if(!localLlm.isRunning() && LocalLlmServer::available()){
                            QMetaObject::invokeMethod(this,[this]{
                                if(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm && LocalLlmServer::available() && !localLlm.isRunning()){
                                    localLlm.touchActivity();
                                    localLlm.start(18433);
                                    refreshDevHint();
                                }
                            },Qt::QueuedConnection);
                        }
                        useLlm=false;
                    }
                }
                if(useLlm){
                    const auto terms=Engine::matchingTerms(lines.join(' '));
                    QStringList batchOut=translateOnlineBatch(tcfg,lines,true,18000,terms);
                    if(batchOut.size()==lines.size()){
                        out=std::move(batchOut);
                    }else{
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
        [this]()->BridgeHealth{
            const auto cfg=currentSyncConfig();
            BridgeHealth h;
            h.protocol=2;
            h.version="3.0.0";
            h.sourceMode=SyncConfig::sourceModeKey(cfg.sourceMode);
            h.settingsRev=cfg.settingsRev;
            h.trackAheadSec=cfg.trackAheadSec;
            h.offsetMs=cfg.offsetMs;
            return h;
        },
        [this](const WebPlayerState& st){ handleWebState(st); }
    );
    if(!bridge.start(18432)){
        if(hint) hint->setText("本机桥接端口 18432 已被占用，网页扩展暂无法连接（不影响声音/框选/文本翻译）");
    }
}

void Panel::applySyncConfig(const SyncConfig& next, bool persist){
    const SyncConfig prev=currentSyncConfig();
    SyncConfig clean=SyncConfig::normalized(next);
    clean.meetingMode=next.meetingMode;
    auto snap=syncStore.update(clean);
    styles[0].dual=snap->bilingual;
    styles[0].finalOnly=snap->finalOnly;
    styles[0].twoLine=snap->twoLine;
    styles[0].offsetMs=snap->offsetMs;
    styles[0].previousHoldMs=snap->previousHoldMs;
    styles[0].meetingMode=snap->meetingMode;
    skipDrafts.store(snap->finalOnly,std::memory_order_relaxed);
    const EngineMode mapped=snap->sourceMode==SourceMode::AudioOnly?EngineMode::AudioOnly:
        (snap->sourceMode==SourceMode::WebOnly?EngineMode::WebOnly:EngineMode::Auto);
    engineMode.store(mapped,std::memory_order_relaxed);
    subState.applyConfig(*snap);
    if(prev.sourceMode!=snap->sourceMode){
        // Invalidate old callbacks before switching source lock.
        jobs.cancel();
        refineLane.cancel();
        tokenGuard.reset();
        subState.advanceEpoch(true);
        if(snap->sourceMode==SourceMode::WebOnly && audioCaptureRunning.load()){
            capture=std::jthread();
            audioCaptureRunning.store(false);
        }
        if(snap->sourceMode==SourceMode::AudioOnly){
            webCueActive.store(false,std::memory_order_relaxed);
            webSourceId.clear();
            webVideoId.clear();
        }
        if(live && mode==Video && snap->sourceMode!=SourceMode::WebOnly && snap->sourceMode!=SourceMode::FileOnly && !audioCaptureRunning.load() && !paused){
            listen();
        }
    }
    if(prev.finalOnly!=snap->finalOnly){
        if(snap->finalOnly){
            tokenGuard.reset();
            if(floating && mode==Video) floating->applyDisplayState(subState.display());
        }
    }
    if(floating && mode==Video){
        floating->syncToggles();
        if(prev.twoLine!=snap->twoLine || prev.previousHoldMs!=snap->previousHoldMs || prev.bilingual!=snap->bilingual || prev.offsetMs!=snap->offsetMs){
            if(prev.offsetMs!=snap->offsetMs && localPlayer){
                subState.selectAtClock(localPlayer->positionMs(),localPlayer->isPlaying(),steadyMonoMs(),true);
            }
            floating->applyDisplayState(subState.display());
        }
    }
    updateControls();
    if(persist && device && speed && period){
        save();
    }
    refreshEffectiveStatus();
}

void Panel::refreshEffectiveStatus(){
    if(!effectiveLbl) return;
    const auto cfg=currentSyncConfig();
    QString sel=cfg.sourceMode==SourceMode::WebOnly?"仅网页":
        (cfg.sourceMode==SourceMode::FileOnly?"仅文件":
        (cfg.sourceMode==SourceMode::AudioOnly?"仅声音":"自动"));
    QString eff;
    if(cfg.sourceMode==SourceMode::WebOnly){
        eff=webHasHealthyTrack?QString("网页整轨 · 已备 %1 秒").arg(int(std::lround(webPreparedSec)))
            :(webCueActive.load()?"网页实时字幕":"等待网页轨道（不采音）");
    }else if(cfg.sourceMode==SourceMode::FileOnly){
        eff="等待打开本地视频（不采音）";
    }else if(cfg.sourceMode==SourceMode::AudioOnly){
        eff=audioCaptureRunning.load()?"WASAPI 实时语音":"实时语音待机";
    }else if(webCueActive.load() && webHasHealthyTrack){
        eff=QString("网页整轨 · 已备 %1 秒").arg(int(std::lround(webPreparedSec)));
    }else if(webCueActive.load()){
        eff="网页字幕（DOM/实时）";
    }else if(audioCaptureRunning.load()){
        eff="WASAPI 实时语音";
    }else if(launchedByExtension.load() && !extAudioAuthorized.load()){
        eff="等待轨道（可授权切换实时语音）";
    }else{
        eff="待机";
    }
    QString tail=QString(" · %1").arg(SyncConfig::presetLabel(cfg.preset()));
    if(cfg.finalOnly) tail+=" · 仅定稿(无实时首译)";
    if(cfg.meetingMode) tail+=" · 会议0缓冲";
    else if(cfg.effectiveBufferMs()>0) tail+=" · 外部源不可缓冲(实为0)";
    const bool needAuth=launchedByExtension.load() && !extAudioAuthorized.load() && cfg.sourceMode==SourceMode::Auto;
    if(authFallbackBtn) authFallbackBtn->setVisible(needAuth);
    effectiveLbl->setFixedWidth(needAuth?264:328);
    effectiveLbl->setText(QString("选择:%1 → 实际:%2%3").arg(sel,eff,tail));
    effectiveLbl->setToolTip(effectiveLbl->text());
}

void Panel::applyHistoryOp(const IngestResult& res, const QString& kind){
    if(res.historyOp==HistoryOp::None || res.historyZh.trimmed().isEmpty()) return;
    auto& bucket=(kind=="video")?videoHistory:((kind=="web")?webHistory:textHistory);
    const size_t limit=(kind=="video")?500:120;
    if(res.historyOp==HistoryOp::Update){
        for(auto& item:bucket){
            if(item.unitId!=0 && item.unitId==res.historyUnitId && item.historyRev==res.historyEventRev){
                item.zh=res.historyZh;
                if(!res.historyEn.isEmpty()) item.en=res.historyEn;
                if(log) renderHistory();
                return;
            }
        }
    }
    // Check duplicate unitId to guarantee strictly one history record per unit.
    if(res.historyUnitId!=0){
        for(auto& item:bucket){
            if(item.unitId==res.historyUnitId){
                item.zh=res.historyZh;
                if(!res.historyEn.isEmpty()) item.en=res.historyEn;
                if(log) renderHistory();
                return;
            }
        }
    }
    const qint64 ts=res.historyStartMs>0?res.historyStartMs:(sessionClock.isValid()?sessionClock.elapsed():0);
    const qint64 endTs=res.historyEndMs.value_or(0);
    bucket.insert(bucket.begin(),{res.historyEn,res.historyZh,kind,ts,endTs,res.historyUnitId,res.historyEventRev});
    if(bucket.size()>limit) bucket.pop_back();
    if(log) renderHistory();
}

void Panel::handleWebState(const WebPlayerState& st){
    if(closing) return;
    const auto cfg=currentSyncConfig();
    if(cfg.sourceMode==SourceMode::AudioOnly || cfg.sourceMode==SourceMode::FileOnly) return;
    if(st.sourceId.isEmpty()) return;
    // Cross-tab isolation: background hidden tabs or other tabs cannot steal an active playing target.
    if(!webSourceId.isEmpty() && st.sourceId!=webSourceId){
        if(webPlaying && (st.pageHidden || !st.playing || st.ended)) return;
        // Only switch target if old source ended, paused, or went stale (> 2 s without heartbeat).
        const qint64 age=QDateTime::currentMSecsSinceEpoch()-webStateAtMs;
        if(webPlaying && age<2000 && !st.seek) return;
        // Explicit target change resets epoch.
        webSourceId=st.sourceId;
        webVideoId=st.videoId;
        webLastEpoch=st.epoch;
        webLastSeq=0;
        subState.bindSource(st.sourceId,st.videoId,true);
    }else if(webSourceId.isEmpty()){
        webSourceId=st.sourceId;
        webVideoId=st.videoId;
        webLastEpoch=st.epoch;
        webLastSeq=0;
        subState.bindSource(st.sourceId,st.videoId,true);
    }
    if(st.videoId!=webVideoId || st.seek || st.epoch>webLastEpoch){
        webVideoId=st.videoId;
        webLastEpoch=st.epoch;
        webLastSeq=0;
        subState.bindSource(webSourceId,webVideoId,true);
        if(floating && mode==Video && !paused) floating->applyDisplayState(subState.display());
    }
    webStateAtMs=QDateTime::currentMSecsSinceEpoch();
    webMissedTicks.store(0);
    webPlaying=st.playing && !st.paused && !st.ended;
    webHasHealthyTrack=st.hasTrack && st.trackHealthy;
    webTrackMode=st.trackMode;
    webPreparedSec=st.preparedSec;
    webRate=st.rate;
    subState.setPlaybackRate(st.rate);
    subState.setPaused(paused || st.paused || st.buffering, steadyMonoMs());
    if(st.ended){
        SubtitleEvent clr;
        clr.sessionId=subState.currentSessionId();
        clr.sourceId=webSourceId;
        clr.mediaId=webVideoId;
        clr.epoch=subState.currentEpoch();
        clr.stage=SubtitleStage::Clear;
        subState.ingest(clr,steadyMonoMs());
        if(floating && mode==Video) floating->applyDisplayState(subState.display());
    }
    // Hysteresis recovery: after 2 consecutive healthy playing heartbeats, stop unneeded audio fallback cleanly.
    if(cfg.sourceMode==SourceMode::Auto && webHasHealthyTrack && webPlaying){
        if(webHealthyRecoveryTicks.fetch_add(1)+1>=2 && audioCaptureRunning.load()){
            capture=std::jthread();
            audioCaptureRunning.store(false);
            perfLog.record({steadyMonoMs(),subState.currentSessionId(),subState.currentEpoch(),0,0,"source","recovered_to_web",0,0});
        }
    }else if(!webHasHealthyTrack){
        webHealthyRecoveryTicks.store(0);
    }
    refreshEffectiveStatus();
}

void Panel::handleWebCue(const WebCue& cue){
    if(closing) return;
    const auto cfg=currentSyncConfig();
    if(cfg.sourceMode==SourceMode::AudioOnly || cfg.sourceMode==SourceMode::FileOnly) return;
    // If desktop did NOT start the session, this is extension-launched (must ask before falling back to WASAPI!).
    if(!live && mode==Video){
        launchedByExtension.store(true);
    }
    const QString srcId=cue.sourceId.isEmpty()?QString("legacy-web"):cue.sourceId;
    if(!webSourceId.isEmpty() && srcId!=webSourceId){
        const qint64 age=QDateTime::currentMSecsSinceEpoch()-webStateAtMs;
        if(webPlaying && age<2000) return; // Ignore competing background tab.
    }
    if(webSourceId!=srcId || webVideoId!=cue.videoId || (cue.protocol>=2 && cue.epoch>webLastEpoch)){
        webSourceId=srcId;
        webVideoId=cue.videoId;
        if(cue.protocol>=2) webLastEpoch=cue.epoch;
        webLastSeq=0;
        subState.bindSource(srcId,cue.videoId,true);
    }
    if(cue.protocol>=2 && cue.epoch>0 && cue.epoch<webLastEpoch){
        perfLog.noteLateReject();
        return; // Drop stale epoch from previous video/seek.
    }
    if(cue.protocol>=2 && cue.seq>0 && cue.seq<=webLastSeq){
        perfLog.noteLateReject();
        return;
    }
    if(cue.protocol>=2 && cue.seq>0) webLastSeq=cue.seq;

    webCueActive.store(true,std::memory_order_relaxed);
    webCueAtMs.store(QDateTime::currentMSecsSinceEpoch(),std::memory_order_relaxed);
    webPlaying=cue.playing;
    if(cue.source.contains("track") || cue.source.contains("asr")) webHasHealthyTrack=true;
    webTrackMode=cue.source;

    if(mode==Video){
        if(!live){
            live=true;paused=false;
            if(!sessionClock.isValid()) sessionClock.start();
            hide();
            if(!floating){
                floating=new Float(false,styles[Video],{
                    [this]{pause();},[this]{stop();},[this]{selectArea();},[this]{showHistory();},[this]{save();updateControls();},
                    [this]{openGlossary();},
                    [this]{previous=QImage();snapshot();},
                    [this](int off){auto c=currentSyncConfig();c.offsetMs=off;applySyncConfig(c,true);},
                    [this](bool mtg){auto c=currentSyncConfig();c.meetingMode=mtg;applySyncConfig(c,false);}
                });
                floating->place(QRect());
            }
        }
        if(floating && !paused){
            // Browser is the single timeline selector for web cues (no double offset on desktop!).
            const uint64_t uid=nextUnitId.fetch_add(1);
            SubtitleEvent ev;
            ev.sessionId=subState.currentSessionId();
            ev.sourceId=srcId;
            ev.mediaId=cue.videoId;
            ev.epoch=subState.currentEpoch();
            ev.unitId=uid;
            ev.revision=cue.revision>0?cue.revision:1;
            ev.stage=SubtitleStage::Final;
            ev.sourceKind=(cue.source=="web-dom")?SubtitleSourceKind::WebDom:SubtitleSourceKind::WebTrack;
            ev.clockKind=SubtitleClockKind::DomOrder;
            ev.startMs=cue.startMs>=0?cue.startMs:qint64(cue.timeSec*1000.0);
            if(cue.endMs>ev.startMs) ev.endMs=cue.endMs;
            ev.readyMonoMs=steadyMonoMs();
            ev.sourceText=cue.en;
            ev.translatedText=cue.zh;
            ev.historyRevision=subState.currentHistoryRevision();
            ev.settingsRev=cfg.settingsRev;

            const auto res=subState.ingest(ev,ev.readyMonoMs);
            if(res.accepted){
                floating->contentSynced(cue.en,cue.zh,cue.prevZh,cue.protocol>=2?"● 同频v2":"● 同频");
                if(!cue.en.isEmpty() && cue.en!=lastWebCueEn){
                    lastWebCueEn=cue.en;
                    applyHistoryOp(res,"video");
                }
            }
        }
    }
    refreshEffectiveStatus();
}

void Panel::handleWebClear(const QString& sourceId, uint64_t epoch){
    // Source-scoped clear: a clear from a background tab or stale epoch MUST NOT wipe the active video!
    if(!sourceId.isEmpty() && !webSourceId.isEmpty() && sourceId!=webSourceId){
        perfLog.noteLateReject();
        return;
    }
    if(epoch>0 && webLastEpoch>0 && epoch<webLastEpoch){
        perfLog.noteLateReject();
        return;
    }
    webCueActive.store(false,std::memory_order_relaxed);
    webCueAtMs.store(0,std::memory_order_relaxed);
    webHasHealthyTrack=false;
    lastWebCueEn.clear();
    if(floating && mode==Video && !audioCaptureRunning.load()){
        SubtitleEvent clr;
        clr.sessionId=subState.currentSessionId();
        clr.sourceId=webSourceId;
        clr.mediaId=webVideoId;
        clr.epoch=subState.currentEpoch();
        clr.stage=SubtitleStage::Clear;
        subState.ingest(clr,steadyMonoMs());
        floating->applyDisplayState(subState.display());
    }
    refreshEffectiveStatus();
}

void Panel::onSyncTick(){
    const qint64 now=steadyMonoMs();
    if(subState.expirePrevious(now) && floating && mode==Video){
        floating->applyDisplayState(subState.display());
    }
    if(!live || paused || mode!=Video) return;
    const auto cfg=currentSyncConfig();
    if(cfg.sourceMode==SourceMode::WebOnly || cfg.sourceMode==SourceMode::FileOnly || cfg.sourceMode==SourceMode::AudioOnly){
        return;
    }
    // Heartbeat health check for Auto mode (3 missed 500 ms heartbeats = 1.5 s while previously playing).
    if(webStateAtMs>0){
        const qint64 age=QDateTime::currentMSecsSinceEpoch()-webStateAtMs;
        if(age>900 && webPlaying){
            const int missed=webMissedTicks.fetch_add(1)+1;
            if(missed>=3 && !audioCaptureRunning.load()){
                webCueActive.store(false,std::memory_order_relaxed);
                webHasHealthyTrack=false;
                // Only auto-start WASAPI if desktop started Auto session with allowAudioFallback OR extension got explicit authorization.
                if(cfg.allowAudioFallback && (!launchedByExtension.load() || extAudioAuthorized.load())){
                    perfLog.record({now,subState.currentSessionId(),subState.currentEpoch(),0,0,"source","audio_fallback_after_heartbeat_loss",0,0});
                    listen();
                }else if(floating){
                    floating->state("网页失轨 · 可授权切换实时语音");
                }
                refreshEffectiveStatus();
            }
        }
    }
}

void Panel::translateLocalCuesAround(qint64 mediaMs, double rate){
    if(localTranslating || localCues.empty()) return;
    const auto cfg=currentSyncConfig();
    const qint64 queryMs=mediaMs-cfg.offsetMs;
    const qint64 aheadMs=qint64(cfg.trackAheadSec*1000.0*std::max(1.0,rate));
    QStringList batch;
    std::vector<size_t> idxs;
    for(size_t i=0;i<localCues.size() && batch.size()<8;++i){
        if(!localCues[i].zh.isEmpty()) continue;
        if(localCues[i].endMs<queryMs) continue;
        if(localCues[i].startMs>queryMs+aheadMs) break;
        batch<<localCues[i].en;
        idxs.push_back(i);
    }
    if(batch.isEmpty()) return;
    localTranslating=true;
    const uint64_t ep=subState.currentEpoch();
    const int token=bridgeJobs.current();
    bridgeJobs.push(token,Jobs::Control,[this,ep,batch,idxs](Jobs::Context& ctx){
        QStringList zhOut;
        zhOut.reserve(batch.size());
        for(const auto& line:batch) zhOut<<ctx.engine.sentence(line,false,true);
        QMetaObject::invokeMethod(this,[this,ep,idxs,zhOut]{
            localTranslating=false;
            if(ep!=subState.currentEpoch()) return;
            for(size_t k=0;k<idxs.size() && k<size_t(zhOut.size());++k){
                const size_t ci=idxs[k];
                if(ci<localCues.size()){
                    localCues[ci].zh=zhOut[int(k)];
                    SubtitleEvent ev;
                    ev.sessionId=subState.currentSessionId();
                    ev.sourceId="local-file";
                    ev.mediaId=localPlayer?localPlayer->currentVideoPath():QString();
                    ev.epoch=ep;
                    ev.unitId=localCues[ci].unitId;
                    ev.revision=1;
                    ev.stage=SubtitleStage::Final;
                    ev.sourceKind=SubtitleSourceKind::LocalTrack;
                    ev.clockKind=SubtitleClockKind::MediaPts;
                    ev.startMs=localCues[ci].startMs;
                    ev.endMs=localCues[ci].endMs;
                    ev.readyMonoMs=steadyMonoMs();
                    ev.sourceText=localCues[ci].en;
                    ev.translatedText=localCues[ci].zh;
                    ev.historyRevision=subState.currentHistoryRevision();
                    ev.settingsRev=currentSyncConfig().settingsRev;
                    subState.ingest(ev,ev.readyMonoMs);
                }
            }
            if(localPlayer){
                localPlayer->notifyFirstReady();
                if(subState.selectAtClock(localPlayer->positionMs(),localPlayer->isPlaying(),steadyMonoMs(),true) && floating){
                    floating->applyDisplayState(subState.display());
                }
            }
        },Qt::QueuedConnection);
    });
}

void Panel::openLocalVideo(QString path){
    if(path.isEmpty()){
        path=QFileDialog::getOpenFileName(this,"打开本地视频",QString(),"视频文件 (*.mp4 *.m4v *.mov *.wmv *.avi);;所有文件 (*.*)");
    }
    if(path.isEmpty()) return;
    if(!localPlayer){
        localPlayer=new LocalMediaWindow({
            [this](qint64 mediaMs, bool playing, double rate, const QString& subPath, double /*prep*/, bool /*deg*/, const QString& err){
                if(!err.isEmpty()){
                    if(floating) floating->state(err);
                    return;
                }
                if(localPlayer && localPlayer->isEnded()){
                    SubtitleEvent clr;
                    clr.sessionId=subState.currentSessionId();clr.sourceId="local-file";
                    clr.mediaId=localPlayer->currentVideoPath();clr.epoch=subState.currentEpoch();
                    clr.stage=SubtitleStage::Clear;
                    subState.ingest(clr,steadyMonoMs());
                    if(floating) floating->applyDisplayState(subState.display());
                    return;
                }
                subState.setPlaybackRate(rate);
                if(!subPath.isEmpty() && !localCues.empty()){
                    translateLocalCuesAround(mediaMs,rate);
                    const double prep=computePreparedSeconds(localCues,mediaMs-currentSyncConfig().offsetMs,rate);
                    if(localPlayer) localPlayer->setPreparedDisplay(prep,false,QFileInfo(subPath).fileName());
                    if(subState.selectAtClock(mediaMs,playing,steadyMonoMs()) && floating){
                        floating->applyDisplayState(subState.display());
                    }
                }else if(predecoder){
                    const auto cfg=currentSyncConfig();
                    predecoder->updatePlayhead(mediaMs,rate,cfg.audioAheadSec);
                    const auto st=predecoder->status();
                    if(localPlayer) localPlayer->setPreparedDisplay(st.preparedSec,st.degraded,st.error.isEmpty()?"音频预解码":st.error);
                }
            },
            [this](qint64 seekMs){
                subState.advanceEpoch(true);
                tokenGuard.reset();
                if(floating) floating->applyDisplayState(subState.display());
                if(!localCues.empty()){
                    const uint64_t ep=subState.currentEpoch();
                    for(const auto& c:localCues){
                        if(c.zh.isEmpty()) continue;
                        SubtitleEvent ev;
                        ev.sessionId=subState.currentSessionId();ev.sourceId="local-file";
                        ev.mediaId=localPlayer?localPlayer->currentVideoPath():QString();
                        ev.epoch=ep;ev.unitId=c.unitId;ev.revision=1;ev.stage=SubtitleStage::Final;
                        ev.sourceKind=SubtitleSourceKind::LocalTrack;ev.clockKind=SubtitleClockKind::MediaPts;
                        ev.startMs=c.startMs;ev.endMs=c.endMs;ev.readyMonoMs=steadyMonoMs();
                        ev.sourceText=c.en;ev.translatedText=c.zh;
                        ev.historyRevision=subState.currentHistoryRevision();ev.settingsRev=currentSyncConfig().settingsRev;
                        subState.ingest(ev,ev.readyMonoMs);
                    }
                }else if(predecoder){
                    predecoder->seek(seekMs);
                }
            },
            [this](const QString& subPath){
                localCues.clear();
                subState.advanceEpoch(true);
                if(predecoder) predecoder->stop();
                if(!subPath.isEmpty()){
                    QString err;
                    localCues=loadSubtitleFile(subPath,&err);
                    if(localCues.empty() && !err.isEmpty() && floating) floating->state(err);
                    else if(localPlayer) translateLocalCuesAround(localPlayer->positionMs(),localPlayer->playbackRate());
                }else if(localPlayer){
                    const auto cfg=currentSyncConfig();
                    predecoder=std::make_unique<MediaPredecoder>([this,subPath_unused=QString()](uint64_t ep, Clip clip){
                        if(localPlayer) submitLocalPredecode(ep,localPlayer->currentVideoPath(),std::move(clip));
                    });
                    predecoder->start(localPlayer->currentVideoPath(),localPlayer->positionMs(),cfg.precise,cfg.draftIntervalMs,cfg.audioAheadSec);
                }
            },
            [this]{
                if(predecoder) predecoder->stop();
                localCues.clear();
                refreshEffectiveStatus();
            }
        }, nullptr);
    }
    const auto cfg=currentSyncConfig();
    if(!live){
        live=true;paused=false;
        if(!sessionClock.isValid()) sessionClock.start();
        if(!floating){
            floating=new Float(false,styles[Video],{
                [this]{pause();},[this]{stop();},[this]{selectArea();},[this]{showHistory();},[this]{save();updateControls();},
                [this]{openGlossary();},
                [this]{previous=QImage();snapshot();},
                [this](int off){auto c=currentSyncConfig();c.offsetMs=off;applySyncConfig(c,true);},
                [this](bool mtg){auto c=currentSyncConfig();c.meetingMode=mtg;applySyncConfig(c,false);}
            });
            floating->place(QRect());
        }
    }
    // Pause WASAPI when entering dedicated local file playback.
    if(audioCaptureRunning.load()){capture=std::jthread();audioCaptureRunning.store(false);}
    subState.bindSource("local-file",path,true);
    localCues.clear();
    if(localPlayer->openFile(path,QString(),cfg.effectiveStartupWaitSec())){
        const QString subPath=localPlayer->currentSubtitlePath();
        if(!subPath.isEmpty()){
            QString err;
            localCues=loadSubtitleFile(subPath,&err);
            translateLocalCuesAround(0,1.0);
        }else{
            predecoder=std::make_unique<MediaPredecoder>([this,path](uint64_t ep, Clip clip){
                submitLocalPredecode(ep,path,std::move(clip));
            });
            predecoder->start(path,0,cfg.precise,cfg.draftIntervalMs,cfg.audioAheadSec);
        }
        localPlayer->show();
        localPlayer->raise();
        if(cfg.effectiveStartupWaitSec()==0) localPlayer->play();
        refreshEffectiveStatus();
    }
}

void Panel::openControlledLive(){
    auto liveSeg=std::make_shared<std::unique_ptr<Segmenter>>();
    if(!liveWindow){
        liveWindow=new ControlledLiveWindow({
            [this,liveSeg](int64_t ptsMs, std::vector<float> pcm){
                if(!*liveSeg){
                    const auto cfg=currentSyncConfig();
                    *liveSeg=std::make_unique<Segmenter>(cfg.precise,[this,ptsBase=ptsMs](Clip clip){
                        if(!clip.isBegin && clip.pcm.size()>0){
                            const qint64 arrivedAt=steadyMonoMs();
                            const auto cfg2=currentSyncConfig();
                            const int tok=jobs.current();
                            jobs.push(tok,clip.final?Jobs::Final:Jobs::Draft,[this,ptsBase,arrivedAt,clip=std::move(clip)](Jobs::Context& ctx){
                                ctx.engine.setAccel(accelMode.load(std::memory_order_relaxed));
                                ctx.engine.prepareSpeech(currentSyncConfig().precise);
                                const auto en=ctx.engine.recognize(clip.pcm,clip.final);
                                if(en.isEmpty()) return;
                                const auto zh=ctx.engine.sentence(en,!clip.final,true);
                                const qint64 readyAt=steadyMonoMs();
                                const int lat=int(std::max<qint64>(0,readyAt-arrivedAt));
                                deliver(jobs.current(),[this,ptsBase,clipStart=clip.startSample,clipEnd=clip.endSample,seg=clip.segment,rev=clip.revision,done=clip.final,en,zh,lat,readyAt]{
                                    if(liveWindow) liveWindow->recordTranslationLatency(lat);
                                    SubtitleEvent ev;
                                    ev.sessionId=subState.currentSessionId();ev.sourceId="controlled-live";ev.mediaId="ylv1";
                                    ev.epoch=subState.currentEpoch();ev.unitId=seg;ev.revision=rev;
                                    ev.stage=done?SubtitleStage::Final:SubtitleStage::Draft;
                                    ev.sourceKind=SubtitleSourceKind::ControlledLive;ev.clockKind=SubtitleClockKind::MediaPts;
                                    ev.startMs=ptsBase+(clipStart*1000/16000);
                                    ev.endMs=ptsBase+(clipEnd*1000/16000)+1200;
                                    ev.readyMonoMs=readyAt;ev.sourceText=en;ev.translatedText=zh;
                                    ev.historyRevision=subState.currentHistoryRevision();ev.settingsRev=currentSyncConfig().settingsRev;
                                    subState.ingest(ev,readyAt);
                                });
                            },clip.segment);
                        }
                    },cfg.draftIntervalMs);
                }
                for(float s:pcm) (*liveSeg)->push(s);
            },
            [this](qint64 presentMediaMs, const LiveSyncMetrics& m){
                (void)m;
                if(presentMediaMs>=0 && subState.selectAtClock(presentMediaMs,true,steadyMonoMs()) && liveWindow){
                    const auto& d=subState.display();
                    liveWindow->setOverlaySubtitle(d.primaryZh,d.primaryEn,int(d.primaryStartMs));
                }
            },
            [this]{ refreshEffectiveStatus(); }
        }, nullptr);
    }
    const auto cfg=currentSyncConfig();
    subState.bindSource("controlled-live","ylv1",true);
    *liveSeg=nullptr;
    if(liveWindow->startListening(18435,cfg,1.0)){
        liveWindow->show();
        liveWindow->raise();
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
    RoundedDialog dlg(this,darkMode,"译伴 · 自定义词表");
    dlg.setStyleSheet(dialogStyleSheet());
    dlg.resize(500,375);
    auto* lay=new QVBoxLayout(&dlg);
    lay->setContentsMargins(18,14,18,16);
    lay->setSpacing(10);
    auto* countBadge=new QLabel("0 条规则");
    countBadge->setStyleSheet(QString("background:%1;color:%2;border:1px solid %3;border-radius:10px;padding:2px 9px;font-size:11px;font-weight:700;")
        .arg(darkMode?"#292652":"#eeecff",darkMode?"#b8b0ff":"#594df1",darkMode?"#463f8c":"#dad6fc"));
    auto* hdr=dlg.makeHeader("自定义词表","保存后立即生效");
    hdr->insertWidget(2,countBadge);
    lay->addLayout(hdr);

    auto* tip=new QLabel("每行一条「英文=中文」（# 开头为注释）。保存后同时注入离线 Argos 与本地大模型 Qwen2.5。");
    tip->setWordWrap(true);
    tip->setStyleSheet(QString("font-size:12px;color:%1;").arg(darkMode?"#9fb0d6":"#5c6a88"));
    auto* edit=new QPlainTextEdit(existing);
    edit->setStyleSheet(edit->styleSheet()+"QPlainTextEdit{font-family:Consolas,'Microsoft YaHei UI';font-size:13px;}");
    if(!prefillEn.isEmpty()){
        auto c=edit->textCursor();c.movePosition(QTextCursor::End);edit->setTextCursor(c);
    }
    auto updateCount=[&]{
        int n=0;
        for(const auto& ln:edit->toPlainText().split('\n')){
            const auto t=ln.trimmed();
            if(!t.isEmpty() && !t.startsWith('#') && t.indexOf('=')>0) ++n;
        }
        countBadge->setText(QString("%1 条规则").arg(n));
    };
    updateCount();
    connect(edit,&QPlainTextEdit::textChanged,&dlg,updateCount);

    auto* row=new QHBoxLayout;
    auto* addEx=new QPushButton("+ 插入示例");addEx->setObjectName("sec");
    connect(addEx,&QPushButton::clicked,&dlg,[&]{
        QString cur=edit->toPlainText();
        if(!cur.isEmpty() && !cur.endsWith('\n')) cur+='\n';
        cur+="Dragon capsule=龙飞船\n";
        edit->setPlainText(cur);
        auto c=edit->textCursor();c.movePosition(QTextCursor::End);edit->setTextCursor(c);
    });
    row->addWidget(addEx);
    row->addStretch();
    auto* cancel=new QPushButton("取消");cancel->setObjectName("cancel");
    auto* saveBtn=new QPushButton("保存词表");
    row->addWidget(cancel);row->addWidget(saveBtn);
    lay->addWidget(tip);lay->addWidget(edit,1);lay->addLayout(row);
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
    if(records){
        if(auto* hs=records->findChild<QStackedWidget*>("historyStack"))
            hs->setCurrentIndex(displayedHistory.empty()?0:1);
    }
}
void Panel::exportHistory(){
    std::vector<HistoryItem> list;
    if(historyFilter=="video") list=videoHistory;
    else if(historyFilter=="web") list=webHistory;
    else if(historyFilter=="text") list=textHistory;
    else { list=videoHistory; list.insert(list.end(),webHistory.begin(),webHistory.end()); list.insert(list.end(),textHistory.begin(),textHistory.end()); }
    if(list.empty()){showNotice(records,darkMode,"导出提示","当前分类没有可导出的记录。",false);return;}
    QString path=QFileDialog::getSaveFileName(records,"导出译伴记录",
        historyFilter=="video"?"译伴字幕.srt":"译伴记录.md",
        "SubRip 字幕 (*.srt);;Markdown (*.md);;纯文本 (*.txt)");
    if(path.isEmpty()) return;
    QFile f(path);
    if(!f.open(QIODevice::WriteOnly|QIODevice::Text|QIODevice::Truncate)){
        showNotice(records,darkMode,"无法写入文件","无法写入所选路径，请检查目录权限后重试。",true);return;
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
        clear->setStyleSheet(darkMode
            ?"QPushButton{background:#2d1f2b;color:#fca5a5;font-size:12px;border:1px solid #4c2a3a;border-radius:8px;padding:5px 10px;font-weight:600;}QPushButton:hover{background:#3f2434;}"
            :"QPushButton{background:#fef2f2;color:#b91c1c;font-size:12px;border:1px solid #fecaca;border-radius:8px;padding:5px 10px;font-weight:600;}QPushButton:hover{background:#fee2e2;}");
        undoBtn=new QPushButton("撤销");
        undoBtn->setVisible(false);
        header->addWidget(exp);header->addWidget(copy);header->addWidget(clear);header->addWidget(undoBtn);

        searchBox=new QLineEdit(records);
        searchBox->setPlaceholderText("搜索英文原文或中文译文…");
        searchBox->setClearButtonEnabled(true);
        searchBox->addAction(icon("search",darkMode?"#8e9cbe":"#7a88a8"),QLineEdit::LeadingPosition);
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
            subState.markHistoryCleared();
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
        ibHint->setStyleSheet(QString("font-size:11.5px;color:%1;").arg(darkMode?"#8e9cbe":"#6c7a98"));
        auto* cOne=new QPushButton("复制选中");
        auto* gOne=new QPushButton("+加入词表");
        auto* dOne=new QPushButton("删除该条");
        dOne->setStyleSheet(darkMode
            ?"QPushButton{background:#2d1f2b;color:#fca5a5;font-size:12px;border:1px solid #4c2a3a;border-radius:7px;padding:4px 9px;font-weight:600;}QPushButton:hover{background:#3f2434;}"
            :"QPushButton{background:#fee2e2;color:#b91c1c;font-size:12px;border:0;border-radius:7px;padding:4px 9px;font-weight:600;}QPushButton:hover{background:#fecaca;}");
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
            if(targetItem.unitId!=0) subState.markHistoryUnitDeleted(targetItem.unitId);
            renderHistory();
        });

        auto* titleDivider=new QFrame;
        titleDivider->setFixedHeight(1);
        titleDivider->setStyleSheet(QString("background:%1;border:0;").arg(darkMode?"#262e52":"#e5e9f5"));
        column->addLayout(titleRow);
        column->addWidget(titleDivider);
        column->addLayout(header);
        column->addWidget(searchBox);
        column->addWidget(itemBar);
        auto* hStack=new QStackedWidget(records);
        hStack->setObjectName("historyStack");
        auto* emptyBox=new QWidget;
        emptyBox->setObjectName("historyEmpty");
        emptyBox->setStyleSheet(darkMode
            ?"#historyEmpty{background:#161c36;border:1px solid #2b3459;border-radius:12px;}"
            :"#historyEmpty{background:white;border:1px solid #e1e5f4;border-radius:12px;}");
        auto* el=new QVBoxLayout(emptyBox);
        el->addStretch();
        auto* eIcon=new QLabel;
        eIcon->setAlignment(Qt::AlignCenter);
        eIcon->setPixmap(icon("history",darkMode?"#465480":"#c5cde3").pixmap(QSize(46,46)));
        eIcon->setStyleSheet("border:0;background:transparent;");
        auto* eTitle=new QLabel("暂无翻译记录");
        eTitle->setAlignment(Qt::AlignCenter);
        eTitle->setStyleSheet(QString("font-size:15px;font-weight:700;color:%1;border:0;background:transparent;margin-top:8px;").arg(darkMode?"#c5d0ee":"#4c5a7a"));
        auto* eSub=new QLabel("开始视频翻译、网页框选或输入文本后，句对会自动汇总到这里。\n支持按分类筛选、关键词搜索、一键导出 .srt / .md。");
        eSub->setAlignment(Qt::AlignCenter);
        eSub->setStyleSheet(QString("font-size:12px;color:%1;border:0;background:transparent;margin-top:2px;").arg(darkMode?"#7d8bb0":"#8592b0"));
        el->addWidget(eIcon);
        el->addWidget(eTitle);
        el->addWidget(eSub);
        el->addStretch();
        hStack->addWidget(emptyBox);
        log=new QTextBrowser(records);
        log->setOpenLinks(false);
        hStack->addWidget(log);
        column->addWidget(hStack,1);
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
        showNotice(this,darkMode,"译伴 · 无法继续",message.left(600),true);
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
        if(wantLlm && isLocal && LocalLlmServer::available() && !localLlm.isRunning()){
            QMetaObject::invokeMethod(this,[this]{
                if(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm && LocalLlmServer::available() && !localLlm.isRunning()){
                    localLlm.touchActivity();
                    localLlm.start(18433);
                    refreshDevHint();
                }
            },Qt::QueuedConnection);
        }
        if(wantLlm && ocfg.enabled && (!isLocal || localLlm.isReady())){
            if(isLocal) localLlm.touchActivity();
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
void Panel::submitLocalPredecode(uint64_t preEpoch, const QString& mediaPath, Clip clip){
    if(clip.isBegin || clip.isCancel || clip.pcm.empty()) return;
    const auto cfg=currentSyncConfig();
    if(!clip.final && (skipDrafts.load(std::memory_order_relaxed) || cfg.finalOnly)) return;
    const int tok=jobs.current();
    const uint64_t sid=subState.currentSessionId();
    const uint64_t ep=subState.currentEpoch();
    const qint64 startMs=(clip.startSample>=0)?(clip.startSample*1000/16000):0;
    const qint64 endMs=(clip.endSample>clip.startSample)?(clip.endSample*1000/16000)+1200:(startMs+2500);
    jobs.push(tok,clip.final?Jobs::Final:Jobs::Draft,[this,tok,preEpoch,mediaPath,sid,ep,startMs,endMs,cfg,clip=std::move(clip)](Jobs::Context& ctx){
        if(predecoder && preEpoch!=predecoder->currentEpoch()) return;
        ctx.engine.setAccel(accelMode.load(std::memory_order_relaxed));
        ctx.engine.prepareSpeech(cfg.precise);
        const auto en=ctx.engine.recognize(clip.pcm,clip.final,ctx.lastFinalEn.right(80));
        if(en.isEmpty() || jobs.current()!=tok) return;
        QString clean=clip.final?Engine::mergeOverlap(ctx.lastFinalEn,en):en;
        if(clip.final) ctx.lastFinalEn=en;
        const QString zh=ctx.engine.sentence(clean,!clip.final,true);
        deliver(tok,[this,preEpoch,mediaPath,sid,ep,startMs,endMs,clean,zh,seg=clip.segment,rev=clip.revision,done=clip.final,sRev=cfg.settingsRev]{
            if(predecoder && preEpoch!=predecoder->currentEpoch()) return;
            SubtitleEvent ev;
            ev.sessionId=sid;ev.sourceId="local-file";ev.mediaId=mediaPath;
            ev.epoch=ep;ev.unitId=seg;ev.revision=rev;
            ev.stage=done?SubtitleStage::Final:SubtitleStage::Draft;
            ev.sourceKind=SubtitleSourceKind::LocalPredecode;ev.clockKind=SubtitleClockKind::MediaPts;
            ev.startMs=startMs;ev.endMs=endMs;ev.readyMonoMs=steadyMonoMs();
            ev.sourceText=clean;ev.translatedText=zh;
            ev.historyRevision=subState.currentHistoryRevision();ev.settingsRev=sRev;
            const auto r=subState.ingest(ev,ev.readyMonoMs);
            if(localPlayer){
                localPlayer->notifyFirstReady();
                if(subState.selectAtClock(localPlayer->positionMs(),localPlayer->isPlaying(),steadyMonoMs(),true) && floating){
                    floating->applyDisplayState(subState.display());
                }
            }
            if(done) applyHistoryOp(r,"video");
        });
    },clip.segment);
}

void Panel::submit(int token,bool best,Clip clip){
    const auto cfg=currentSyncConfig();
    if(cfg.sourceMode==SourceMode::WebOnly || cfg.sourceMode==SourceMode::FileOnly) return;
    if(cfg.sourceMode==SourceMode::Auto && webCueActive.load(std::memory_order_relaxed)){
        const qint64 age=QDateTime::currentMSecsSinceEpoch()-webCueAtMs.load(std::memory_order_relaxed);
        if(age<3500) return;
        webCueActive.store(false,std::memory_order_relaxed);
    }
    const uint64_t sid=subState.currentSessionId();
    const uint64_t ep=subState.currentEpoch();
    const uint64_t hRev=subState.currentHistoryRevision();
    const qint64 startMs=(clip.startSample>=0)?(clip.startSample*1000/16000):0;

    // Clear waiting state immediately when a brief noise segment was dropped by VAD before Whisper.
    if(clip.isCancel){
        deliver(token,[this,sid,ep,seg=clip.segment,rev=clip.revision,startMs,sRev=cfg.settingsRev]{
            SubtitleEvent ev;
            ev.sessionId=sid;ev.sourceId="audio";ev.mediaId="wasapi";ev.epoch=ep;
            ev.unitId=seg;ev.revision=rev;ev.stage=SubtitleStage::Clear;
            ev.sourceKind=SubtitleSourceKind::Audio;ev.clockKind=SubtitleClockKind::MonotonicSample;
            ev.startMs=startMs;ev.readyMonoMs=steadyMonoMs();ev.historyRevision=subState.currentHistoryRevision();ev.settingsRev=sRev;
            auto res=subState.ingest(ev,ev.readyMonoMs);
            if(res.displayChanged && floating && mode==Video) floating->applyDisplayState(subState.display());
        });
        return;
    }

    // Immediate onset notification rolls previous sentence to row 2 before Whisper completes.
    if(clip.isBegin){
        perfLog.record({steadyMonoMs(),sid,ep,clip.segment,clip.revision,"begin","vad_onset",jobs.stats().queueDepth,0});
        deliver(token,[this,sid,ep,seg=clip.segment,rev=clip.revision,startMs,sRev=cfg.settingsRev]{
            SubtitleEvent ev;
            ev.sessionId=sid;ev.sourceId="audio";ev.mediaId="wasapi";ev.epoch=ep;
            ev.unitId=seg;ev.revision=rev;ev.stage=SubtitleStage::Begin;
            ev.sourceKind=SubtitleSourceKind::Audio;ev.clockKind=SubtitleClockKind::MonotonicSample;
            ev.startMs=startMs;ev.readyMonoMs=steadyMonoMs();ev.historyRevision=subState.currentHistoryRevision();ev.settingsRev=sRev;
            auto res=subState.ingest(ev,ev.readyMonoMs);
            if(res.displayChanged && floating && mode==Video) floating->applyDisplayState(subState.display());
        });
        return;
    }

    // Skip Whisper + translation for drafts when final-only mode is active.
    if(!clip.final && (skipDrafts.load(std::memory_order_relaxed) || cfg.finalOnly)) return;

    auto kind=clip.final?Jobs::Final:Jobs::Draft;
    auto accel=accelMode.load(std::memory_order_relaxed);
    auto ocfg=activeTranslatorConfig();
    const bool isLocalLlm=(translatorKind.load(std::memory_order_relaxed)==TranslatorKind::LocalLlm);
    const bool usePrecise=cfg.precise;
    const int reqConfirm=cfg.confirmations;
    const bool wantRefine=cfg.refine && clip.final && ocfg.enabled && (!isLocalLlm || localLlm.isReady());
    if(wantRefine && isLocalLlm) localLlm.touchActivity();

    jobs.push(token,kind,[this,token,usePrecise,reqConfirm,wantRefine,accel,ocfg,isLocalLlm,sid,ep,hRev,startMs,sRev=cfg.settingsRev,clip=std::move(clip)](Jobs::Context& ctx){
        ctx.engine.setAccel(accel);
        ctx.engine.prepareSpeech(usePrecise);
        QString whisperHint=ctx.lastFinalEn.right(80);
        if(whisperHint.isEmpty()){
            const auto gWords=Engine::glossaryPromptWords(10);
            if(!gWords.isEmpty()) whisperHint=gWords.join(", ");
        }
        auto en=ctx.engine.recognize(clip.pcm,clip.final,whisperHint);
        if(jobs.current()!=token)return;
        if(en.isEmpty()){
            if(clip.final){
                deliver(token,[this,sid,ep,segment=clip.segment,rev=clip.revision,startMs,sRev]{
                    SubtitleEvent ev;
                    ev.sessionId=sid;ev.sourceId="audio";ev.mediaId="wasapi";ev.epoch=ep;
                    ev.unitId=segment;ev.revision=rev;ev.stage=SubtitleStage::Clear;
                    ev.sourceKind=SubtitleSourceKind::Audio;ev.clockKind=SubtitleClockKind::MonotonicSample;
                    ev.startMs=startMs;ev.readyMonoMs=steadyMonoMs();ev.historyRevision=subState.currentHistoryRevision();ev.settingsRev=sRev;
                    const auto r=subState.ingest(ev,ev.readyMonoMs);
                    if(r.displayChanged && floating && mode==Video) floating->applyDisplayState(subState.display());
                });
            }
            return;
        }
        QString prevEnForLlm,prevZhForLlm;
        if(clip.final){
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
        // Main fast path ALWAYS uses local Argos immediately (never stalls 2400 ms waiting on LLM!).
        QString zh=ctx.engine.sentence(en,!clip.final,true);
        if(clip.final) ctx.lastFinalZh=zh;
        const QString dev=ctx.engine.activeDevice();
        const int rToken=refineLane.current();
        const bool overloaded=jobs.isOverloaded();
        perfLog.record({steadyMonoMs(),sid,ep,clip.segment,clip.revision,clip.final?"final":"draft",
                        dev.startsWith("GPU")?"GPU":"CPU",jobs.stats().queueDepth,int(jobs.stats().lastQueueWaitMs)});

        deliver(token,[this,en,zh,dev,done=clip.final,segment=clip.segment,rev=clip.revision,
                       sid,ep,hRev,startMs,sRev,reqConfirm,wantRefine,overloaded,rToken,ocfg,isLocalLlm,prevEnForLlm,prevZhForLlm]{
            QString shownEn=en, shownZh=zh;
            if(!done){
                tokenGuard.filterDraft(segment,reqConfirm,en,zh,shownEn,shownZh);
                if(shownZh.trimmed().isEmpty()) return; // Hold unconfirmed sensitive token flip.
            }else{
                tokenGuard.clearUnit(segment);
            }
            SubtitleEvent ev;
            ev.sessionId=sid;ev.sourceId="audio";ev.mediaId="wasapi";ev.epoch=ep;
            ev.unitId=segment;ev.revision=rev;ev.stage=done?SubtitleStage::Final:SubtitleStage::Draft;
            ev.sourceKind=SubtitleSourceKind::Audio;ev.clockKind=SubtitleClockKind::MonotonicSample;
            ev.startMs=startMs;ev.readyMonoMs=steadyMonoMs();ev.sourceText=shownEn;ev.translatedText=shownZh;
            ev.historyRevision=hRev;ev.settingsRev=sRev;

            const auto res=subState.ingest(ev,ev.readyMonoMs);
            if(!res.accepted){perfLog.noteLateReject();return;}
            if(res.displayChanged && floating && mode==Video){
                floating->applyDisplayState(subState.display());
                if(done) floating->state(dev.startsWith("GPU")?"GPU 实时同传":"CPU 实时同传");
            }
            if(done) applyHistoryOp(res,"video");

            // Optional single-inflight background refinement (2400 ms hard timeout, skipped on overload).
            if(done && wantRefine && !overloaded && !refineLane.circuitOpen()){
                refineLane.submit(rToken,segment,
                    [this,ocfg,isLocalLlm,en,prevEnForLlm,prevZhForLlm]()->QString{
                        PromptContext pc{prevEnForLlm,prevZhForLlm,Engine::matchingTerms(en)};
                        QString refined=translateOnline(ocfg,en,true,2400,pc);
                        if(refined.isEmpty() && isLocalLlm) localLlm.markFailed();
                        return refined;
                    },
                    [this,sid,ep,segment,rev,hRev,sRev,en,startMs](QString refinedZh){
                        deliver(jobs.current(),[this,sid,ep,segment,rev,hRev,sRev,en,refinedZh,startMs]{
                            SubtitleEvent revEv;
                            revEv.sessionId=sid;revEv.sourceId="audio";revEv.mediaId="wasapi";revEv.epoch=ep;
                            revEv.unitId=segment;revEv.revision=rev+1000;revEv.stage=SubtitleStage::Refined;
                            revEv.sourceKind=SubtitleSourceKind::Audio;revEv.clockKind=SubtitleClockKind::MonotonicSample;
                            revEv.startMs=startMs;revEv.readyMonoMs=steadyMonoMs();
                            revEv.sourceText=en;revEv.translatedText=refinedZh;
                            revEv.historyRevision=hRev;revEv.settingsRev=sRev;
                            const auto r=subState.ingest(revEv,revEv.readyMonoMs);
                            if(!r.accepted){perfLog.noteLateReject();return;}
                            if(r.displayChanged && floating && mode==Video) floating->applyDisplayState(subState.display());
                            applyHistoryOp(r,"video");
                        });
                    });
            }
        });
    },clip.segment);
}
void Panel::listen(){
    const auto cfg=currentSyncConfig();
    if(cfg.sourceMode==SourceMode::WebOnly || cfg.sourceMode==SourceMode::FileOnly) return;
    int token=jobs.current();
    bool best=cfg.precise;
    int draftMs=cfg.draftIntervalMs;
    auto id=device->currentData().toString();
    auto accel=accelMode.load(std::memory_order_relaxed);
    subState.bindSource("audio","wasapi",true);
    audioCaptureRunning.store(true);
    refreshEffectiveStatus();
    jobs.push(token,Jobs::Control,[best,accel](auto& ctx){ctx.engine.setAccel(accel);ctx.engine.prepareSpeech(best);});
    capture=std::jthread([this,token,best,draftMs,id](std::stop_token stop){
        try {
            loopback(stop,id,best,{
                [this,token,best](Clip clip){submit(token,best,std::move(clip));},
                [this,token](float peak){deliver(token,[this,peak]{if(floating)floating->level(peak);});},
                [this,token](QString){deliver(token,[this]{if(floating)floating->state("等待英文声音");});}
            },draftMs);
        } catch(const std::exception& e){
            audioCaptureRunning.store(false);
            fail(token,"无法读取播放设备，请确认耳机或扬声器可用。\n"+QString::fromUtf8(e.what()));
        }
    });
}
void Panel::start(){
    if(previewAudioOn) stopAudioPreview();
    live=true;paused=false;
    launchedByExtension.store(false);
    extAudioAuthorized.store(false);
    subState.resetSession(sessionSeq.fetch_add(1)+1);
    tokenGuard.reset();
    refineLane.resetCircuit();
    if(!sessionClock.isValid()) sessionClock.start();
    hide();
    floating=new Float(mode==Web,styles[mode],{
        [this]{pause();},[this]{stop();},[this]{selectArea();},[this]{showHistory();},[this]{save();updateControls();},
        [this]{openGlossary();},
        [this]{previous=QImage();if(floating)floating->setScanning(true);snapshot();},
        [this](int off){auto c=currentSyncConfig();c.offsetMs=off;applySyncConfig(c,true);},
        [this](bool mtg){auto c=currentSyncConfig();c.meetingMode=mtg;applySyncConfig(c,false);}
    });
    floating->place(mode==Web?region:QRect());
    if(mode==Video){
        const auto cfg=currentSyncConfig();
        if(cfg.refine) syncLocalLlm();
        if(cfg.sourceMode==SourceMode::WebOnly) floating->state("等待网页字幕（不采音）…");
        else if(cfg.sourceMode==SourceMode::FileOnly) floating->state("请选择本地视频文件…");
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
    refineLane.cancel();
    subState.setPaused(paused,steadyMonoMs());
    floating->setPaused(paused);
    if(paused){
        ticker.stop();capture=std::jthread();audioCaptureRunning.store(false);
        previous=QImage();
    }else if(mode==Web){
        ticker.start(period->currentData().toInt());
        snapshot();
    }else{
        const auto cfg=currentSyncConfig();
        if(cfg.sourceMode!=SourceMode::WebOnly && cfg.sourceMode!=SourceMode::FileOnly) listen();
    }
    refreshEffectiveStatus();
}
void Panel::stop(bool restore){
    if(!live && !selectingPending && pads.empty() && restore){restoreWindow();return;}
    live=false; paused=false;selectingPending=false;targetWindow=nullptr;
    webCueActive.store(false,std::memory_order_relaxed);
    webCueAtMs.store(0,std::memory_order_relaxed);
    webSourceId.clear();webVideoId.clear();webLastEpoch=0;webLastSeq=0;webHasHealthyTrack=false;webPlaying=false;
    webMissedTicks.store(0);webHealthyRecoveryTicks.store(0);webStateAtMs=0;
    launchedByExtension.store(false);extAudioAuthorized.store(false);
    audioCaptureRunning.store(false);
    lastWebCueEn.clear();
    // Session-only meeting mode clears on session exit without altering saved buffer preference.
    auto cur=currentSyncConfig();
    if(cur.meetingMode){cur.meetingMode=false;syncStore.update(cur);styles[0].meetingMode=false;}
    typing.stop();ticker.stop();
    jobs.cancel();
    refineLane.cancel();
    tokenGuard.reset();
    subState.resetSession(sessionSeq.fetch_add(1)+1);
    if(predecoder) predecoder->stop();
    if(liveWindow){liveWindow->stop();liveWindow->hide();}
    if(localPlayer){localPlayer->pause();localPlayer->hide();}
    localCues.clear();
    localTranslating=false;
    capture=std::jthread();
    removePads();
    if(outline){outline->hide();outline->deleteLater();outline=nullptr;}
    display=nullptr;region=QRect();previous=QImage();lastHistoryPage.clear();
    if(floating){floating->hide();floating->deleteLater();floating=nullptr;}
    refreshEffectiveStatus();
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
