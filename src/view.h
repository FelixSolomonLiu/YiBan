#pragma once
#include "engine.h"
#include "subtitle_state.h"
#include <QWidget>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTextBrowser>
#include <QTimer>
#include <QElapsedTimer>
#include <QPropertyAnimation>
#include <QGraphicsOpacityEffect>
#include <QVariantAnimation>
#include <deque>
#include <functional>

namespace yiban {
using Action=std::function<void()>;
QIcon icon(QString name,QString color="#697595");
QLabel* label(QWidget* owner,QRect rect,QString text,int px=14,QString color="#202c49",bool bold=false,Qt::Alignment align=Qt::AlignLeft|Qt::AlignVCenter);
QPushButton* button(QWidget* owner,QRect rect,QString text,QString symbol,QString tip,Action run,bool dark=false);
QString documentHtml(const Pairs& list,bool bilingual,int px,bool dark=false);
QString copyText(const Pairs& list,bool bilingual=false);
void boundedMove(QWidget* w,QPoint pos);
QString globalPopupStyle(bool dark);
void polishCombo(QComboBox* combo,bool dark);

class Selection:public QWidget {
    QPoint start,end;
    bool held=false;
    std::function<void(QRect)> selected;
    Action abort;
public:
    Selection(QScreen*,std::function<void(QRect)> accept,Action cancel);
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void closeEvent(QCloseEvent*) override;
};

struct Style {
    bool dual=true;
    int px=26;
    int opacity=82;
    bool finalOnly=false;
    bool twoLine=true;
    bool clickThrough=false;
    int idleWidth=135;
    bool hasSavedPos=false;
    QPoint savedPos{};
    int offsetMs=0;
    int previousHoldMs=2000;
    bool meetingMode=false;
};
struct Controls {
    Action pause, stop, select, history, save;
    Action addTerm={}, reload={};
    std::function<void(int)> offsetChanged={};
    std::function<void(bool)> meetingChanged={};
};
class SiriWave:public QWidget {
    QTimer frameTimer,holdTick;
    QElapsedTimer pressTimer;
    float targetAmp=0.0f, currentAmp=0.06f, phase=0.0f, holdProg=0.0f;
    bool paused=false, hovered=false, active=false, pressing=false, longTriggered=false;
    Action clicked,longPressed;
    std::function<void(float)> onHold;
public:
    explicit SiriWave(QWidget* parent=nullptr, Action onClick={}, Action onLongPress={});
    void setLevel(float peak);
    void setPaused(bool value);
    void setActive(bool value);
    void setClickHandler(Action onClick) { clicked=std::move(onClick); }
    void setLongPressHandler(Action onLong) { longPressed=std::move(onLong); }
    void setHoldProgressHandler(std::function<void(float)> cb) { onHold=std::move(cb); }
    bool isPressing() const { return pressing; }
    float holdProgress() const { return holdProg; }
protected:
    void paintEvent(QPaintEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
};

class RescueChip:public QWidget {
    Action restore;
public:
    explicit RescueChip(Action onRestore);
    void placeNear(const QRect& anchor);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
};

class RegionOutline:public QWidget {
    QString badge;
    QRect activeArea;
    int dragCorner=-1;
    QPoint dragOrigin;
    QRect startRect;
    std::function<void(QRect)> resized;
    int hitCorner(const QPoint& pos) const;
public:
    RegionOutline();
    void showArea(QRect area, QString labelText={});
    void setOnResize(std::function<void(QRect)> cb) { resized=std::move(cb); }
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
};

class Float:public QWidget {
    bool web,paused=false,hasText=false,provisional=false,syncedWeb=false;
    QString syncBadgeText;
    bool protectedCapture=false;
    bool scanning=false;
    quint64 latestSegment=0;
    bool segmentFinal=false;
    bool resetScroll=false;

    struct QueuedCaption {
        Pairs lines;
        bool done=false;
        quint64 segment=0;
    };
    Style& style;
    Controls controls;
    Pairs pairs;
    Pair previousFinal;
    bool hasPrevious=false;
    std::deque<QueuedCaption> pendingFinals;
    QueuedCaption pendingDraft;
    bool hasPendingDraft=false;
    QString lastDraftEn;
    quint64 lastDraftSeg=0;
    QElapsedTimer sinceShown,sinceDraft;
    int holdTargetMs=0;
    QWidget* bar;
    QGraphicsOpacityEffect* barOpacity=nullptr;
    QPropertyAnimation* barFade=nullptr;
    QVariantAnimation* rollAnim=nullptr;
    QVariantAnimation* scanAnim=nullptr;
    float rollT=1.f, scanT=0.f;
    int animPrevW=0, animTargetW=0;
    QTimer hideBar,clearAfter,holdTimer,progressTimer,collapseTimer;
    QVariantAnimation* expandAnim=nullptr;
    float expandT=0.f, holdProg=0.f;
    bool barExpanded=false;
    SiriWave* siri=nullptr;
    RescueChip* rescue=nullptr;
    QLabel *status=nullptr,*meter=nullptr,*sizeBadge=nullptr,*opacityVal=nullptr,*offsetVal=nullptr;
    QWidget *morePop=nullptr,*islandSep=nullptr;
    QSlider* opacitySlider=nullptr;
    QPushButton *pauseButton=nullptr,*dual=nullptr,*finalBtn=nullptr,*twoLineBtn=nullptr,*throughBtn=nullptr,*meetingBtn=nullptr,*moreBtn=nullptr;
    QPushButton *offsetMinusBtn=nullptr,*offsetPlusBtn=nullptr;
    bool waitingPrimary=false;
    QTimer prevHoldTimer;
    QTextBrowser* browser=nullptr;
    QString hint;
    QRect back,prevBack;
    QStringList zhLines,enLines,prevZhLines,prevEnLines;
    void applyCaption(Pairs lines,bool done,quint64 segment,bool promoteCurrent);
    void advanceQueue();
    int minHoldMs(const Pairs& lines) const;
    void showBarSmooth(bool show);
    void expandBar(bool open,bool instant=false);
    void layoutIsland(float t);
    void toggleMorePop();
    void closeMorePop();
    void positionMorePop();
    void arrange();
    void refresh();
    void fontDelta(int delta);
public:
    bool excluded() const {return protectedCapture;}
    void syncIdleWidth();
    Float(bool reader,Style& settings,Controls callbacks);
    ~Float() override;
    void place(QRect area);
    void state(QString msg);
    void level(float peak);
    void setScanning(bool active);
    void content(Pairs lines,bool done,bool newPage=false,quint64 segment=0);
    void contentSynced(QString en,QString zh,QString prevZh={},QString badge="● 同频");
    void applyDisplayState(const DisplayState& ds);
    void setPaused(bool value);
    void setClickThrough(bool enabled);
    void syncToggles();
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void enterEvent(QEnterEvent*) override;
    void leaveEvent(QEvent*) override;
    void closeEvent(QCloseEvent*) override;
private:
    bool dragging=false;
};
}
